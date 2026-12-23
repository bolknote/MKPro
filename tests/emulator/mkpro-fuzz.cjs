#!/usr/bin/env node
'use strict';

// Generate small, valid MK-Pro programs. The reference evaluator works on
// the generated tree, independently of both the MK-Pro parser and optimizer.
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { execFile } = require('node:child_process');
const { promisify, parseArgs } = require('node:util');
const { MK61 } = require('./mk61.cjs');

const exec = promisify(execFile);
const root = path.resolve(__dirname, '../..');
const defaultCompiler = process.env.MKPRO_NATIVE ||
  ['build/release/native', 'build/native', 'native/build']
    .map(dir => path.join(root, dir, process.platform === 'win32' ? 'mkpro-native.exe' : 'mkpro-native'))
    .find(file => fs.existsSync(file));
const modes = { normal: [], noSearch: ['--disable-candidate-search'] };
const binary = {
  '+': (a, b) => a + b, '-': (a, b) => a - b, '*': (a, b) => a * b,
  '%': (a, b) => a % b, div: (a, b) => Math.trunc(a / b),
  '==': (a, b) => +(a === b), '!=': (a, b) => +(a !== b),
  '>': (a, b) => +(a > b), '<': (a, b) => +(a < b),
  '>=': (a, b) => +(a >= b), '<=': (a, b) => +(a <= b),
  min: Math.min, max: Math.max, sum: (a, b) => a + b,
  first: (a, b) => a, last: (a, b) => b, pair: (a, b) => a * 10 + b,
};
const helpers = {
  tick: 'fn tick() {\n    n++\n    return n\n  }',
  first: 'fn first(x, y) { return x }',
  last: 'fn last(x, y) { return y }',
  pair: 'fn pair(x, y) { return x * 10 + y }',
};

// Start a fresh xorshift32 stream per index. Replaying a case never
// depends on how many draws previous cases used or on worker scheduling.
function generate(seed, index) {
  let bits = (seed ^ Math.imul(index + 1, 0x9e3779b9)) || 1;
  function next(n) {
    bits ^= bits << 13;
    bits ^= bits >>> 17;
    bits ^= bits << 5;
    return (bits >>> 0) % n;
  }
  const pick = items => items[next(items.length)];
  const value = () => pick([-4, -1, 0, 1, 2, 3, 5, 9]);
  const a = value(), b = value(), n = next(6);
  const form = pick(['halt', 'pause', 'assign', 'update', 'if', 'loop']);
  if (form === 'loop') {
    return { form, n, start: next(6), end: next(6), step: pick([1, 2, -1, -2]),
      skip: next(6), stop: next(6) };
  }

  // At most four operators. Divisors are positive literal integers.
  // No floating-point powers or approximate equalities in the oracle.
  const comparisons = ['==', '!=', '<', '>', '<=', '>='];
  function tree(size) {
    if (!size) return pick(['a', 'b', 'n', 'tick()', value()]);
    const op = pick(['+', '-', '*', '%', 'div', 'min', 'max', 'sum', 'abs', '!',
      '&&', '||', 'first', 'last', 'pair', pick(comparisons), pick(comparisons)]);
    if (op === '!' || op === 'abs') return [op, tree(size - 1)];
    if (op === '%' || op === 'div') return [op, tree(size - 1), 2 + next(8)];
    const left = next(size);
    return [op, tree(left), tree(size - left - 1)];
  }
  const expr = form === 'if' ? [pick(comparisons), tree(1 + next(2)), tree(next(2))]
                             : tree(1 + next(4));
  return { form, a, b, n, expr };
}

function render(expr) {
  if (!Array.isArray(expr)) return String(expr);
  const [op, l, r] = expr;
  const left = render(l);
  if (op === '!') return `(!${left})`;
  if (op === 'abs') return `abs(${left})`;
  const right = render(r);
  if (op === 'div') return `int(${left} / ${right})`;
  if (/^[a-z]+$/.test(op)) return `${op}(${left}, ${right})`;
  return `(${left} ${op} ${right})`;
}

function evaluate(expr, state) {
  if (typeof expr === 'number') return expr;
  if (expr === 'tick()') return ++state.n;
  if (typeof expr === 'string') return state[expr];
  const [op, left, right] = expr;
  const x = evaluate(left, state);
  if (op === '!') return +!x;
  if (op === 'abs') return Math.abs(x);
  if (op === '&&') return +(!!x && !!evaluate(right, state));
  if (op === '||') return +(!!x || !!evaluate(right, state));
  const result = binary[op](x, evaluate(right, state));
  if (!Number.isSafeInteger(result) || Math.abs(result) > 99999999)
    throw new Error('Generated value outside the integer oracle');
  return result;
}

function program(test) {
  const { form, n } = test;
  if (form === 'loop') {
    const { start, end, step, skip, stop } = test;
    let i = start, total = n;
    for (; step > 0 ? i <= end : i >= end; i += step) {
      if (i === skip) continue;
      if (i === stop) break;
      total += i;
    }
    return { expected: [total, i], source: `program Fuzz {
  state {
    n: packed = ${n}
    i: packed
  }
  for i in ${start}..${end} step ${step} {
    if i == ${skip} { continue }
    if i == ${stop} { break }
    n += i
  }
  pause(n)
  halt(i)
}
` };
  }

  const state = { a: test.a, b: test.b, n };
  const expression = render(test.expr);
  const used = new Set([test.expr].flat(Infinity));
  if (form !== 'halt' || used.has('tick()')) used.add('n');
  if (form === 'update') used.add('a');
  const fields = Object.entries(state).filter(([name]) => used.has(name));
  const declarations = fields.map(([name, value]) => `${name}: packed = ${value}`);
  if (form === 'assign' || form === 'if') declarations.push('result: packed');
  const functions = Object.entries(helpers).filter(([name]) =>
    used.has(name === 'tick' ? 'tick()' : name));
  const actions = {
    halt: `halt(${expression})`,
    pause: `pause(${expression})`,
    assign: `result = ${expression}\n  pause(result)`,
    update: `a += ${expression}\n  pause(a)`,
    if: `if ${expression} { result = 1 }\n  else { result = 0 }\n  pause(result)`,
  };
  const block = declarations.length ? ['  state {', ...declarations.map(s => '    ' + s), '  }'] : [];
  const source = ['program Fuzz {', ...block,
    ...functions.map(([, body]) => '  ' + body), '  ' + actions[form],
    ...(form === 'halt' ? [] : ['  halt(n)']), '}', ''].join('\n');

  const value = evaluate(test.expr, state);
  const output = form === 'if' ? +!!value : form === 'update' ? test.a + value : value;
  return { source, expected: form === 'halt' ? [output] : [output, state.n], ticks: state.n - n };
}

function execute(compiled, count) {
  const calc = new MK61({ angleMode: 'grad' });
  function load(steps) {
    const loaded = calc.loadProgram(steps.map(s => s.opcode));
    if (loaded.diagnostics.length) throw new Error(loaded.diagnostics.join('\n'));
    calc.press('В/О');
  }
  function resume() {
    calc.press('С/П');
    if (!calc.runUntilStable({ maxFrames: 2000, stableFrames: 6 }).stopped)
      throw new Error('Frame limit reached');
    return calc.displayText();
  }
  if (compiled.setupProgram) {
    load(compiled.setupProgram.steps);
    resume();
  } else {
    for (const p of compiled.preloads) calc.setRegister(p.register, p.value);
  }
  load(compiled.steps);
  return Array.from({ length: count }, resume);
}

function compare(compiled, expected, limit) {
  const codes = compiled.steps.map(s => s.hex).join(' ');
  const listing = {
    cells: compiled.steps.length, codes, preloads: compiled.preloads,
    setup: compiled.setupProgram?.steps.map(s => s.hex).join(' '),
  };
  // A rejected over-budget program is allowed. A successful compilation
  // must fit, even when the ROM loader could silently truncate the tail.
  if (listing.cells > limit) return { status: 'overrun', limit, ...listing };
  try {
    const actual = execute(compiled, expected.length);
    const wrong = actual.findIndex((s, i) =>
      s !== expected[i] + ',' && !(s === '-0,' && expected[i] === 0));
    if (wrong >= 0) return { status: 'mismatch', screen: wrong + 1, actual, ...listing };
    return { status: 'pass', actual, ...listing };
  } catch (error) {
    return { status: 'execution', message: error.message, ...listing };
  }
}

async function check({ compiler, budget }, file, flags, expected) {
  let compiled;
  try {
    const args = ['compile', file, '--strict', '--out', 'json', ...flags];
    if (budget !== undefined) args.push('--budget', String(budget));
    const { stdout } = await exec(compiler, args, { timeout: 15000, maxBuffer: 8 * 1024 * 1024 });
    compiled = JSON.parse(stdout);
  } catch (error) {
    if (error.code === 'ENOENT' || error.code === 'EACCES') throw error;
    const message = (error.stderr || error.message).trim();
    const status = error.killed ? 'timeout' : error.signal ? 'crash'
      : message.includes('BUDGET_EXCEEDED') ? 'budget' : 'compile';
    return { status, message };
  }
  return compare(compiled, expected, budget ?? 105);
}

async function trial(options, file, test) {
  const report = { test, ...program(test) };
  fs.writeFileSync(file, report.source);
  for (const [mode, flags] of Object.entries(modes))
    report[mode] = await check(options, file, flags, report.expected);
  return report;
}

// Removing an operator strictly decreases tree size. A divisor is already
// a literal, so descending into operands never creates division by zero.
function* reductions(expr) {
  if (!Array.isArray(expr)) return;
  yield 0;
  yield 1;
  for (let i = 1; i < expr.length; i++) {
    yield expr[i];
    for (const smaller of reductions(expr[i])) {
      const copy = expr.slice();
      copy[i] = smaller;
      yield copy;
    }
  }
}

function sameFailure(original, candidate) {
  // Simplifying a short circuit can accidentally enable a skipped tick().
  // Keep the intended call count even in halt-only programs without a second screen.
  if (original.ticks !== candidate.ticks) return false;
  return Object.keys(modes).every(mode => {
    const a = original[mode], b = candidate[mode];
    if (a.status !== b.status) return false;
    if (a.status === 'mismatch')
      return a.screen === b.screen && a.actual[1] === b.actual[1];
    if (a.status === 'compile')
      return a.message.split('\n')[0] === b.message.split('\n')[0];
    return true;
  });
}

async function shrink(options, file, original) {
  let best = original;
  const seen = new Set();
  for (;;) {
    let changed = false;
    for (const expr of reductions(best.test.expr)) {
      const key = render(expr);
      if (seen.has(key)) continue;
      seen.add(key);
      const candidate = await trial(options, file, { ...best.test, expr });
      if (sameFailure(original, candidate)) {
        best = candidate;
        changed = true;
        break;
      }
    }
    if (!changed) return best;
  }
}

async function run(options) {
  const { seed, start, count, compiler, budget, jobs, out } = options;
  if (!compiler) throw new Error('Build mkpro-native or specify --compiler PATH');
  const summary = { seed, start, count, budget, normal: {}, noSearch: {}, failures: 0 };
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'mkpro-fuzz-'));
  let folder, next = start;
  async function worker() {
    while (next < start + count) {
      const index = next++;
      const file = path.join(temp, `case-${index}.mkpro`);
      const report = await trial(options, file, generate(seed, index));
      let failed = false;
      for (const mode of Object.keys(modes)) {
        const { status } = report[mode];
        summary[mode][status] = (summary[mode][status] || 0) + 1;
        if (status !== 'pass' && status !== 'budget') failed = true;
      }
      if (!failed) {
        fs.unlinkSync(file);
        continue;
      }
      if (!folder) {
        fs.mkdirSync(out, { recursive: true });
        folder = fs.mkdtempSync(path.join(out, `seed-${seed}-`));
        console.error('Reproducers saved in', folder);
      }
      const base = path.join(folder, `case-${index}`);
      fs.writeFileSync(base + '.mkpro', report.source);
      const record = { seed, index, budget, ...report };
      if (options.shrink && report.test.expr &&
          Object.keys(modes).some(mode => ['mismatch', 'compile', 'overrun'].includes(report[mode].status))) {
        const reduced = await shrink(options, file, report);
        if (reduced !== report) {
          record.reduced = reduced;
          fs.writeFileSync(base + '.reduced.mkpro', reduced.source);
        }
      }
      fs.writeFileSync(base + '.json', JSON.stringify(record, null, 2) + '\n');
      fs.unlinkSync(file);
      summary.failures++;
      console.error(`Case ${index}  ${report.normal.status} / ${report.noSearch.status}`);
    }
  }
  try {
    const workers = Array.from({ length: Math.min(count, jobs) }, async () => {
      try {
        await worker();
      } catch (error) {
        next = start + count;
        throw error;
      }
    });
    const results = await Promise.allSettled(workers);
    const failure = results.find(item => item.status === 'rejected');
    if (failure) throw failure.reason;
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
  if (folder) fs.writeFileSync(path.join(folder, 'summary.json'), JSON.stringify(summary, null, 2) + '\n');
  console.log(JSON.stringify(summary));
  if (summary.failures || !summary.normal.pass || !summary.noSearch.pass) process.exitCode = 1;
}

function options(argv) {
  const { values } = parseArgs({ args: argv, options: {
    compiler: { type: 'string', default: defaultCompiler },
    budget: { type: 'string' },
    shrink: { type: 'boolean' }, help: { type: 'boolean', short: 'h' },
    seed: { type: 'string', default: '61' }, count: { type: 'string', default: '100' },
    start: { type: 'string', default: '0' }, jobs: { type: 'string', default: '3' },
    out: { type: 'string', default: path.join(root, 'build/language-fuzz') },
  } });
  if (values.help) {
    console.log(`Usage: node tests/emulator/mkpro-fuzz.cjs [options]
  --compiler PATH       mkpro-native executable (or MKPRO_NATIVE)
  --seed N              unsigned 32-bit seed (61)
  --start N             first zero-based case index (0)
  --count N             number of programs (100)
  --jobs N              concurrent compiler processes, 1..16 (3)
  --budget N            request and verify a cell limit, 1..105 (MK-61 default 105)
  --out DIR             parent of the failure directory (build/language-fuzz)
  --shrink              try smaller expressions on failure`);
    return null;
  }
  const limits = { seed: 0xffffffff, start: 0xffffffff, count: 0xffffffff, jobs: 16, budget: 105 };
  for (const [key, max] of Object.entries(limits)) {
    if (values[key] === undefined) continue;
    const value = Number(values[key]);
    if (!Number.isInteger(value) || value < (['seed', 'start'].includes(key) ? 0 : 1) || value > max)
      throw new Error(`Invalid --${key}`);
    values[key] = value;
  }
  if (values.start + values.count > 0x100000000) throw new Error('Case index overflow');
  return values;
}

async function main() {
  const config = options(process.argv.slice(2));
  if (config) await run(config);
}

if (require.main === module) {
  main().catch(error => {
    console.error(error.message);
    process.exitCode = 2;
  });
}
module.exports = { generate, program, execute, reductions, sameFailure, compare };
