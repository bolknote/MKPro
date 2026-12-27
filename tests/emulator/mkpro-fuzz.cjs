#!/usr/bin/env node
'use strict';

// Generate small, valid MK-Pro programs. The reference evaluator works on
// the generated tree, independently of both the MK-Pro parser and optimizer.
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { execFile } = require('node:child_process');
const { promisify, parseArgs } = require('node:util');
const { once } = require('node:events');
const { Worker, parentPort, workerData } = require('node:worker_threads');
const { MK61, parseProgramText } = require('./mk61.cjs');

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
  '^': (a, b) => a ** b, '**': (a, b) => a ** b,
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
function generate(seed, index, expanded = false) {
  // Neighbouring variants share inputs. Each can be replayed independently
  // of the other, including after duplicate filtering.
  const slot = expanded ? index % 20 : -1;
  const paired = expanded && slot < 6;
  const drawIndex = paired ? index - slot % 2 : index;
  let bits = (seed ^ Math.imul(drawIndex + 1, 0x9e3779b9)) || 1;
  function next(n) {
    bits ^= bits << 13;
    bits ^= bits >>> 17;
    bits ^= bits << 5;
    return (bits >>> 0) % n;
  }
  const pick = items => items[next(items.length)];
  const value = () => pick([-4, -1, 0, 1, 2, 3, 5, 9]);
  const a = value(), b = value(), n = next(6);
  if (expanded) {
    if (slot < 2) {
      const call = 'tick()';
      const label = pick([call, ['!', 'n'], ['||', 'n', call], ['&&', 'n', call],
        ['||', ['!', 'n'], call], ['+', ['&&', 'n', call], 1], ['==', call, 'n']]);
      return { form: 'match', asIf: slot === 1, n: pick([a, n, -0.5, 0.5]), label,
        selector: pick(['n', call, ['+', 'n', 1]]), extra: pick([null, 3, call]), a, b };
    }
    if (slot < 4) {
      const bounded = pick(['flag', 'counter 0..1']);
      return { form: 'typed', type: slot === 3 ? 'packed' : bounded,
        n: next(2), delta: pick([0.25, 0.5, 0.75, 1, 1.5, 2, -0.5]),
        op: pick(['==', '!=']), target: next(2), a, b };
    }
    if (slot < 6)
      return { form: 'bank', list: slot === 5, slots: [a, b, value()], index: 1 + next(3) };
    if (slot === 6)
      return { form: 'while', n: a, limit: 1 + next(8), step: 1 + next(5),
        skip: next(8), stop: next(8), sentinel: b };
    if (slot === 7)
      return { form: 'board', mark: next(7), probe: next(7), scale: 1 + next(9), n };
    if (slot === 8)
      return { form: 'read', inputs: [next(10), next(10)], scale: 1 + next(9), n: next(100) };
    if (slot === 9) {
      const [x, y, width, height] = pick([[1, 1, 3, 3], [1, 1, 7, 4], [0, 0, 3, 4],
        [0, 0, 10, 10], [1, 1, 9, 9], [1, 0, 9, 7]]);
      const cell = () => x + next(width) + 10 * (y + next(height));
      const mark = cell();
      return { form: 'grid', x, y, width, height, mark, probe: next(2) ? mark : cell(), n };
    }
    if (slot === 10)
      return { form: 'prompt', inputs: [next(10), next(10)], prompt: 10 + next(90),
        nested: !!next(2), scale: 1 + next(9) };
    if (slot === 19 || slot === 11)
      return { form: slot === 19 ? 'boundary' : 'interaction', variant: next(20), x: 1 + next(9), y: 1 + next(9),
        k: 10 + next(89), digit: next(10) };
    if (slot === 18) {
      switch (next(7)) {
        case 0: return { form: 'residue', width: 2 + next(98), amount: 1 + next(9), up: !!next(2) };
        case 1: return { form: 'relation', places: next(8), gap: pick([4, 5, 5, 6, 15, 25]),
          reverse: !!next(2), op: pick(['>', '<=', '==', '!=', '<', '>=']) };
        case 2: return { form: 'readBranch', op: pick(['>', '<=', '<', '>=', '==', '!=']),
          limit: 1 + next(8), input: next(10), second: !!next(2), marker: 2 + next(90),
          offset: next(3) };
        case 3: return { form: 'macroDraw', base: 11 + next(88), digit: next(10),
          macro: pick(['digit_at', 'digit_set', 'eq_any', 'near_any']) };
        case 4: return { form: 'bankInit', values: [next(90), next(90), next(90)],
          index: 1 + next(3), draw: !!next(2) };
        case 5: return { form: 'stops', value: 1 + next(99), offset: 1 + next(9) };
        default: return { form: 'assigned', value: next(10), k: 10 + next(90),
          sum: !!next(2), draw: !!next(2) };
      }
    }
    if (slot === 16 || slot === 17) {
      switch (next(7)) {
        case 0: return { form: 'rollover', high: 1 + next(99), up: !!next(2), amount: 1 + next(9) };
        case 1: return { form: 'case', inputs: [1 + next(9), next(10)],
          variant: pick(['subtract', 'digit', 'set', 'near']), k: 10 + next(990) };
        case 2: return { form: 'alignment', places: next(8), gap: 1 + next(29), reverse: !!next(2) };
        case 3: return { form: 'preload', digits: 10000001 + next(89999999),
          zeros: next(5), negative: !!next(2) };
        case 4: return { form: 'initializer', base: 10 + next(990), offset: 1 + next(9),
          draw: !!next(2), observe: !!next(2) };
        case 5: return { form: 'square', formula: pick(['v ^ 2', 'v ** 2', 'v * v', 'pow(v, 2)']),
          a: 1 + next(99), b: 1 + next(99) };
        default: return { form: 'offsets', a: next(10), k: 10 + next(89), m: 10 + next(89) };
      }
    }
    if ((slot === 12 || slot === 15) && (bits & 1))
      return { form: 'preservation', variant: next(20), x: 1 + next(9), y: 1 + next(9),
        k: 10 + next(89), digit: next(10) };
    if ((slot === 12 || slot === 15) && next(3) !== 0)
      return { form: 'composition', variant: next(20), x: 1 + next(9), y: 1 + next(9),
        k: 10 + next(89), digit: next(10) };
    const family = next(20);
    if (family < 2)
      return { form: family ? 'group' : 'array', slots: [value(), value(), value()],
        n: next(2), op: pick(['=', '+=', '-=', '*=']), factor: 1 + next(9),
        indexCall: !!next(2), readCall: !!next(2) };
    if (family === 2)
      return { form: 'nested', n, rows: 1 + next(4), columns: 1 + next(4),
        skip: next(5), stop: next(5), outerSkip: next(5), weight: 1 + next(9) };
    if (family === 3) {
      // Exact quarters, small integral powers and nonzero variable divisors.
      // Keep every intermediate within eight significant decimal digits.
      const base = (next(33) - 16) / 4;
      const divisor = (next(9) + 1) * pick([-1, 1]);
      const power = [pick(['^', '**']), 'a', 2 + next(2)];
      const expr = pick([power, ['%', power, 'b'], ['div', power, 'b'],
        ['+', ['%', 'a', 'b'], 'tick()'], ['*', ['%', 'a', 'b'], 'n']]);
      return { form: pick(['pause', 'assign', 'update']), n, a: base, b: divisor, expr };
    }
    if (family === 4) {
      // Exercise shared function entries, including a skipped final argument.
      const fn = pick(['first', 'last', 'pair']);
      const join = () => pick(['&&', '||']);
      return { form: pick(['pause', 'assign', 'update']), a, b, n,
        expr: [fn, [fn, pick(['a', 'b', 'n']), [join(), 'n', 'a']],
          [join(), pick(['a', 'b', 'n']), 'tick()']] };
    }
    if (family === 5)
      return { form: 'precision', a: 1 + next(99), exponent: 11 + next(7),
        grouped: !!next(2), literal: !!next(2) };
    if (family === 6)
      return { form: 'shadow', name: pick(['sign', 'frac']), replacement: next(10),
        lower: next(20), position: next(3), direction: pick([-1, 1]) };
    if (family === 7)
      return { form: 'popcount', digits: 1 + next(7), inclusive: !!next(2),
        payload: Array.from({ length: 7 }, () => next(10)).join('') };
    if (family === 8)
      return { form: 'grouping', a: 1 + next(99), exponent: 11 + next(7), add: !!next(2) };
    if (family === 9 || family === 10) {
      const cancellation = { a: 1 + next(99), exponent: 11 + next(7), subtract: !!next(2) };
      return family === 9 ? { form: 'constant', ...cancellation, divisor: 2 + next(8),
        quotient: next(5) === 0 }
        : { form: 'bound', ...cancellation, step: 1 + next(4), end: 2 + next(8), marker: next(2) };
    }
    if (family === 11) {
      const bound = pick([10, 100, 10 + next(490)]);
      const tiny = (1 + next(9)) + 'E-' + (13 + next(5));
      const [yes, no] = pick([['1', '0'], ['0', '1'], [tiny, '0'], ['0', tiny],
        [tiny, '1'], ['1', tiny]]);
      return { form: 'threshold', bound, op: pick(['>=', '<']), yes, no,
        score: pick([0, bound - 1, bound, bound + 1, 999]) };
    }
    if (family === 12)
      return { form: 'preview', n: next(100), delta: 1 + next(9) };
    if (family === 13)
      return { form: 'return', op: pick(['<', '<=', '==', '!=', '>=', '>', '%']),
        operand: next(81) - 40, rhs: 1 + next(9), offset: pick([0, 0, 1, 2]), twice: !!next(2) };
    if (family === 14) {
      const tiny = (1 + next(9)) + 'E-' + (13 + next(5));
      const large = pick(['-1E8', '1E8', '1E12', '-1E12']);
      const small = String(1 + next(9));
      const labels = pick([[tiny, small], [large, small], [large, tiny], [small, tiny],
        [small, '0', large], [large, small, tiny]]);
      return { form: 'dispatch', labels, selector: pick(['0', '0', ...labels]),
        marker: 1 + next(50) };
    }
    if (family === 15) {
      const value = pick([-1, 1]) * (pick([9999900, 99999900, 10000000]) + next(100));
      const width = pick([2, 3, 4, 4, 4, 5, 7, 8, 10, 25, 50, 100]);
      return { form: 'normalize', value, width, shared: !!next(2), mixed: width === 4 && !!next(2) };
    }
    if (family === 16 || family === 17)
      return { form: 'static', target: pick(['flag', 'counter', 'index', 'duplicate']),
        root: 2 + next(7), divisor: pick([3, 6, 7, 9]), named: !!next(2), marker: 1 + next(99),
        macro: family === 17 ? pick(['sum', 'digit_at', 'grid_norm']) : undefined };
    if (family === 18)
      return { form: 'operands', variant: pick(['cancel', 'offset', 'equal', 'subtract', 'update',
        'digit', 'set', 'near', 'inline']), k: 10 + next(990), inputs: [next(10), next(10)] };
  }
  const form = pick(['halt', 'pause', 'assign', 'update', 'if', 'loop']);
  if (form === 'loop') {
    return { form, n, start: next(6), end: next(6), step: pick([1, 2, -1, -2]),
      skip: next(6), stop: next(6) };
  }

  // Keep the original seed/index stream intact outside expanded mode.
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
  const expr = expanded ? tree(5 + next(2))
    : form === 'if' ? [pick(comparisons), tree(1 + next(2)), tree(next(2))]
                    : tree(1 + next(4));
  // Make the last side effect observable even when only the return value
  // of a pure outer function is used.
  const observe = expanded && form === 'halt' && expr.flat(Infinity).includes('tick()');
  return { form: observe ? 'pause' : form, a, b, n, expr };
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
  if (!Number.isSafeInteger(result * 64) ||
      String(Math.abs(result)).replace('.', '').replace(/^0+/, '').length > 8)
    throw new Error('Generated value outside the exact decimal oracle');
  return result;
}

function indexedProgram(test) {
  const { form, slots, n, op, factor, indexCall, readCall } = test;
  const group = form === 'group';
  const field = group ? '.value' : '';
  const declaration = group
    ? `group(1..3) {\n      value: packed = ${slots[0]}\n    }`
    : `packed[1..3] = [${slots.join(', ')}]`;
  const init = group ? `  slots[2].value = ${slots[1]}\n  slots[3].value = ${slots[2]}\n` : '';
  let counter = n;
  const target = indexCall ? ++counter : counter + 1;
  const index = readCall ? ++counter : counter + 1;
  const rhs = slots[index - 1] * factor + ++counter;
  const result = op === '=' ? rhs : binary[op[0]](slots[target - 1], rhs);
  const selector = call => call ? 'tick()' : 'n + 1';
  return { expected: [result, counter], ticks: counter - n, source: `program Fuzz {
  state {
    n: packed = ${n}
    slots: ${declaration}
  }
  ${helpers.tick}
${init}  slots[${selector(indexCall)}]${field} ${op} slots[${selector(readCall)}]${field}${factor === 1 ? '' : ' * ' + factor} + tick()
  pause(slots[${target}]${field})
  halt(n)
}
` };
}

function transfer(variable, target, action, indent = 4) {
  return target === null ? '' : ' '.repeat(indent) + `if ${variable} == ${target} { ${action} }\n`;
}

function nestedProgram({ n, rows, columns, skip, stop, outerSkip, weight }) {
  let total = n, i, j;
  for (i = 1; i <= rows; ++i) {
    if (i === outerSkip) continue;
    for (j = 1; j <= columns; ++j) {
      if (j === skip) continue;
      if (j === stop) break;
      total += i * weight + j;
    }
  }
  return { expected: [total, i], source: `program Fuzz {
  state {
    n: packed = ${n}
    i: packed
    j: packed
  }
  for i in 1..${rows} {
${transfer('i', outerSkip, 'continue')}    for j in 1..${columns} {
${transfer('j', skip, 'continue', 6)}${transfer('j', stop, 'break', 6)}      n += i * ${weight} + j
    }
  }
  pause(n)
  halt(i)
}
` };
}

function matchProgram({ n, a, b, selector, label, extra, asIf }) {
  const state = { n };
  const key = evaluate(selector, state);
  const labels = extra === null ? [label] : [label, extra];
  const hit = labels.some(item => evaluate(item, state) === key);
  const body = asIf
    ? `key = ${render(selector)}
  if ${labels.map(item => `key == ${render(item)}`).join(' || ')} { result = ${a} }
  else { result = ${b} }`
    : `match ${render(selector)} {
    ${labels.map(render).join(', ')} => result = ${a}
    otherwise => result = ${b}
  }`;
  return { expected: [hit ? a : b, state.n], ticks: state.n - n, source: `program Fuzz {
  state {
    n: packed = ${n}
    result: packed${asIf ? '\n    key: packed' : ''}
  }
  ${body.includes('tick()') ? helpers.tick + '\n  ' : ''}${body}
  pause(result)
  halt(n)
}
` };
}

function typedProgram({ n, type, delta, op, target, a, b }) {
  const hit = binary[op](n + delta, target);
  return { expected: [hit ? a : b], source: `program Fuzz {
  state {
    n: ${type} = ${n}
    x: packed
  }
  x = n + ${delta}
  if x ${op} ${target} { halt(${a}) }
  halt(${b})
}
` };
}

function bankProgram({ slots, list, index }) {
  const [a, b, c] = slots;
  const init = list ? `[${a}, ${a}, ${a}]` : a;
  return { expected: [slots[index - 1], ...slots], source: `program Fuzz {
  state {
    slots: packed[1..3] = ${init}
    i: packed = ${index}
  }
  slots[2] = ${b}
  slots[3] = ${c}
  pause(slots[i])
  pause(slots[1])
  pause(slots[2])
  halt(slots[3])
}
` };
}

function whileProgram({ n, limit, skip, stop, sentinel, step }) {
  let total = n, i = 0;
  while (i < limit && total !== sentinel) {
    ++i;
    if (i === skip) continue;
    if (i === stop) break;
    total += step;
  }
  return { expected: [total, i], source: `program Fuzz {
  state {
    n: packed = ${n}
    i: counter 0..8 = 0
  }
  while i < ${limit} && n != ${sentinel} {
    i++
${transfer('i', skip, 'continue')}${transfer('i', stop, 'break')}    n += ${step}
  }
  pause(n)
  halt(i)
}
` };
}

function boardProgram({ mark, probe, scale, n }) {
  return { expected: [n + (probe === mark ? scale : 0), 0], source: `program Fuzz {
  board field(0..6, 0..0)
  state {
    marks: cells(field) = 0
    mark: coord(field) = ${mark}
    probe: coord(field) = ${probe}
  }
  marks += mark
  pause(${n} + (probe in marks) * ${scale})
  marks -= mark
  halt(probe in marks)
}
` };
}

function gridProgram({ x, y, width, height, mark, probe, n }) {
  return { expected: [n + Number(mark === probe)], source: `program Fuzz {
  board field(${x}..${x + width - 1}, ${y}..${y + height - 1})
  state {
    marks: cells(field) = 0
    mark: coord(field) = ${mark}
    probe: coord(field) = ${probe}
  }
  marks += mark
  halt(${n} + (probe in marks))
}
` };
}

function promptProgram({ inputs, prompt, nested, scale }) {
  const [a, b] = inputs;
  return { inputs, expected: [a * scale + b], source: `program Fuzz {
  state {
    a: packed
    b: packed
  }
  fn ask() { pause(${prompt}) }
  ${nested ? 'fn again() { ask() }\n  again()' : 'ask()'}
  a = read()
  ask()
  b = read()
  halt(a * ${scale} + b)
}
` };
}

function readProgram({ inputs, n, scale }) {
  const [a, b] = inputs;
  return { inputs, expected: [a * scale + n, b - a], source: `program Fuzz {
  state {
    a: counter 0..9
    b: counter 0..9
  }
  a = read()
  b = read()
  pause(a * ${scale} + ${n})
  halt(b - a)
}
` };
}

// A two-digit addend is lost at this exponent on the eight-digit machine.
// Avoid using JavaScript floating-point cancellation as the oracle.
function precisionProgram({ a, exponent, literal, grouped }) {
  const big = literal ? '1E' + exponent : 'b';
  return { expected: [grouped ? a : 0], source: `program Fuzz {
  state {
    a: packed = ${a}
    b: packed = 1E${exponent}
  }
  halt(a + ${grouped ? '(' + big + ' - ' + big + ')' : big + ' - ' + big})
}
` };
}

function groupingProgram({ a, exponent, add }) {
  // Both spellings cancel b and c first, even through unary minus.
  return { expected: [a, a], source: `program Fuzz {
  state {
    a: packed = ${a}
    b: packed = 1E${exponent}
    c: packed = 1E${exponent}
  }
  pause(a ${add ? '+' : '-'} (b - c))
  halt(a ${add ? '-' : '+'} -(b - c))
}
` };
}

function constantProgram({ a, exponent, subtract, quotient, divisor, step, end, marker }) {
  // The MK-61 loses the small addend before cancellation. In the variant
  // with a repeating quotient the product is 0.99999998 before truncation.
  const formula = quotient ? 'int(1 / 7 * 7)' :
    `${a} ${subtract ? '-' : '+'} 1E${exponent} ${subtract ? '+' : '-'} 1E${exponent}`;
  const prefix = `program Fuzz {
  const K = ${formula}
`;
  if (divisor !== undefined)
    return { expected: [0, divisor, 0, 1], source: prefix + `  state {
    a: packed = ${divisor}
    bank: packed[0..1] = [${divisor}, ${divisor + 1}]
  }
  pause(K)
  pause(bank[K])
  pause(K / a)
  halt(a ^ K)
}
` };
  const loop = stride => prefix + `  const STRIDE = K + ${step}
  state {
    i: packed
    n: packed = 0
  }
  for i in 1..${end} step ${stride} { n++ }
  match ${marker} {
    0..K => halt(n + 10)
    otherwise => halt(n)
  }
}
`;
  return { expected: [Math.ceil(end / step) + (marker === 0 ? 10 : 0)], source: loop('STRIDE'),
    rejection: { source: loop('K'), message: 'The step of a for loop cannot be zero' } };
}

function thresholdProgram({ score, bound, op, yes, no }) {
  const at = value => ({ expected: [Number(binary[op](value, bound) ? yes : no)], source: `program Fuzz {
  state { score: counter 0..999 = ${value} }
  if score ${op} ${bound} { halt(${yes}) }
  else { halt(${no}) }
}
` });
  // An unconditional halt can give the right answer on one side by chance.
  return { ...at(score), opposite: at(score < bound ? bound : bound - 1) };
}

function previewProgram({ n, delta }) {
  const call = name => `program Fuzz {
  state { n: packed = ${n} }
  fn ${name}(x) { n += x }
  preview(n)
  ${name}(${delta})
  halt(n)
}
`;
  return { expected: [n + delta], source: call('preview_value'),
    rejection: { source: call('preview'), message: "Function name 'preview' is reserved" } };
}

function shadowProgram({ name, replacement, lower, position, direction }) {
  const start = lower + position;
  const end = Math.max(lower, Math.min(lower + 2, start + direction));
  return { expected: [10 * end + end - start], source: `program Fuzz {
  state {
    index: counter ${lower}..${lower + 2} = ${start}
    proposed: counter -1..24 = 0
    offset: counter -2..2 = 0
  }
  fn ${name}(x) { return ${replacement} }
  proposed = index ${direction > 0 ? '+' : '-'} 1
  if proposed > ${lower + 2} { proposed = ${lower + 2} }
  if proposed < ${lower} { proposed = ${lower} }
  offset = proposed - index
  halt(proposed * 10 + offset)
}
` };
}

function popcountProgram({ payload, digits, inclusive }) {
  const bits = [...payload.slice(0, digits)].reduce((sum, d) =>
    sum + (Number(d) & 7).toString(2).replaceAll('0', '').length, 0);
  return { expected: [bits], source: `program Fuzz {
  state {
    word: packed = 8.${payload}
    total: counter 0..21 = 0
    remaining: counter 0..7 = 0
    digit: counter 0..7 = 0
    half: counter 0..3 = 0
  }
  word = frac(bit_and(word, 7.${'7'.repeat(digits)}))
  total = 0
  remaining = ${digits}
  while remaining ${inclusive ? '>= 1' : '> 0'} {
    word *= 10
    digit = int(word)
    half = int(digit / 2)
    total += digit - half - int(half / 2)
    word = frac(word)
    remaining--
  }
  halt(total)
}
` };
}

function returnProgram({ op, operand, rhs, offset, twice }) {
  const expression = `x ${op} ${rhs}`;
  const expected = [binary[op](operand, rhs) + offset];
  if (twice) expected.unshift(binary[op](rhs, rhs) + offset);
  return { expected, source: `program Fuzz {
  fn f(x) { return ${offset ? '(' + expression + ') + ' + offset : expression} }
  ${twice ? 'pause(f(' + rhs + '))\n  ' : ''}halt(f(${operand}))
}
` };
}

function dispatchProgram({ labels, selector, marker }) {
  const branch = (value, i) => `    ${value} => halt(${marker + 1 + i})`;
  const source = (state, values) => `program Fuzz {
  ${state}
  match x {
${values.map(branch).join('\n')}
    otherwise => halt(${marker})
  }
}
`;
  const result = (values, x) => [marker + 1 + values.findIndex(value => Number(value) === Number(x))];
  // The compiler may fold the immutable selector. Exercise the runtime
  // dispatch too, including both orders of the adjacent decimal labels.
  const adjacent = ['0.99999999', '1'];
  if (marker % 2) adjacent.reverse();
  const live = [...labels.filter(value => !adjacent.includes(value)), ...adjacent];
  const keyboard = value => {
    // The leading zero would use one of the eight entry positions.
    if (value === '0.99999999') return '99999999E-8';
    return value.replace(/^-(\d+)/, '$1-');
  };
  return {
    source: source(`state { x: packed = ${selector} }`, labels), expected: result(labels, selector),
    opposite: {
      source: source('state { x: packed }\n  x = read()', live),
      inputs: ['99999998E-8'], expected: [marker],
      replay: live.map(value => ({ inputs: [keyboard(value)], expected: result(live, value) })),
    },
  };
}

function normalizeProgram({ value, width, shared, mixed }) {
  const remainder = value % width;
  const result = remainder > 0 ? remainder : remainder + width;
  if (mixed) {
    // Keep only the digits left in the eight-digit quotient after the
    // integer part. Use integer arithmetic even for the final correction.
    const digits = String(Math.trunc(Math.abs(value) / width)).length;
    const scale = 10 ** (8 - digits);
    const tail = Math.trunc(remainder * scale / width);
    const rounded = (tail > 0 ? tail : tail + scale) * width / scale;
    return { expected: shared ? [rounded, result, rounded, result] : [rounded, result],
      source: `program Fuzz {
  state { x: packed = ${value} }
  fn wrap(v) { return (frac(frac(int(v) / ${width}) - 1) + 1) * ${width} }
  pause(wrap(x))
  ${shared ? 'pause(grid_wrap(x, ' + width + '))\n  pause(wrap(x))\n  ' : ''}halt(grid_norm(x, ${width}))
}
` };
  }
  return { expected: shared ? [result, result] : [result], source: `program Fuzz {
  state { x: packed = ${value} }
  ${shared ? 'pause(grid_wrap(x, ' + width + '))\n  ' : ''}halt(grid_norm(x${width === 4 ? '' : ', ' + width}))
}
` };
}

function operandProgram({ variant, k, inputs: [a, b] }) {
  const index = 1 + b % 3;
  const place = 10 ** (index - 1);
  const digit = Math.trunc(k / place) % 10;
  const [body, inputs, value] = {
    cancel: [`x = ${k} - (${k} - read())`, [a], a],
    offset: [`x = ${k} + (${k} + read())`, [a], 2 * k + a],
    equal: [`x = ${k} == ${k} - read()`, [a], +(a === 0)],
    subtract: ['x = read() - read()', [a, b], a - b],
    update: ['x += read()', [a], k + a],
    digit: [`x = digit_set(${k}, read(), ${a})`, [index], k + (a - digit) * place],
    set: [`x = eq_any(read(), ${b}, 5)`, [a], (a - b) * (a - 5)],
    near: [`x = near_any(read(), 1, ${b}, 5)`, [a], 1 - Math.min(Math.abs(a - b), Math.abs(a - 5))],
    inline: ['fn f(v) { return -v }\n  x = f(read()) - f(read())', [a, b], b - a],
  }[variant];
  // The initial value reappears after the pause. It must not hide a write to x.
  return { inputs, expected: [value, k], source: `program Fuzz {
  state { x: packed = ${k} }
  ${body}
  pause(x)
  halt(${k})
}
` };
}

function staticProgram({ target, root, divisor, named, marker, macro }) {
  const square = `sqrt(${root * root})`;
  const fraction = `1 / ${divisor}`;
  const source = invalid => {
    const value = invalid ? root : 1;
    const formula = {
      sum: `sum(1, ${value - 1})`,
      grid_norm: `grid_norm(${value + 9}, 9)`,
      digit_at: `digit_at(${40 + value}, 1)`,
    }[macro] ?? (invalid ? (target === 'index' ? fraction : square) : 'sqrt(1)');
    const k = named ? 'K' : formula;
    const body = {
      flag: `state { f: flag = ${k} }\n  halt(f * ${marker})`,
      counter: `state { n: counter 0..1 = 0 }\n  n = ${k}\n  halt(n * ${marker})`,
      index: `state { a: packed[0..1] = [0, 1] }\n  a[${k}] = ${marker}\n  halt(a[1])`,
      duplicate: `match 1 {\n    ${k} => halt(${marker})\n    ${root} => halt(0)\n    otherwise => halt(9)\n  }`,
    }[target];
    return `program Fuzz {\n  ${named ? 'const K = ' + formula + '\n  ' : ''}${body}\n}\n`;
  };
  const message = { flag: "flag 'f' requires an integer", counter: "counter 'n' requires an integer",
    index: 'Index ', duplicate: 'Duplicate match value' }[target];
  return { source: source(false), expected: [marker], rejection: { source: source(true), message } };
}

function rolloverProgram({ up, high, amount }) {
  const limit = up ? high : 0;
  const comparison = `i ${up ? '>' : '<'} ${limit}`;
  // Cross a strictly positive lower bound or move more than one step
  // above the upper bound. Neither К max nor the unit clamp is safe here.
  const opposite = { expected: [high], source: `program Fuzz {
  state { i: counter 1..${high} = ${up ? high : 1} }
  ${up ? 'i += ' + (amount + 1) : 'i--'}
  halt(${up ? `min(max(i, 1), ${high})` : `max(i, ${high})`})
}
` };
  return { opposite, expected: [limit + (up ? amount : -amount), 1, limit, 1], source: `program Fuzz {
  state { i: counter 0..${high} = ${limit} }
  i ${up ? '+=' : '-='} ${amount}
  pause(i)
  pause(${comparison})
  pause(${up ? 'min' : 'max'}(i, ${limit}))
  if ${comparison} { halt(1) }
  halt(0)
}
` };
}

function alignmentProgram({ places, gap, reverse, op }) {
  // The operands differ in order by exactly one. Count ticks at the
  // larger operand's precision, rounding a half tick towards +infinity.
  const small = (100000000 - gap) + (places ? 'E-' + places : '');
  const large = 10 ** (8 - places);
  const ticks = Math.floor(((reverse ? -gap : gap) + 5) / 10);
  const value = Number(ticks + 'e' + (1 - places));
  const diff = (x, op) => reverse ? `${x} ${op} ${large}` : `${large} ${op} ${x}`;
  if (op) {
    const hit = binary[op](ticks, 0);
    return { expected: [hit, hit], source: `program Fuzz {
  state { x: packed = ${small} }
  pause(${diff('x', op)})
  if ${diff('x', op)} { halt(1) }
  halt(0)
}
` };
  }
  return { expected: [value, value, +(ticks === 0), +(ticks === 0)], source: `program Fuzz {
  state { x: packed = ${small} }
  pause(${diff('x', '-')})
  pause(${diff(small, '-')})
  pause(${diff('x', '==')})
  halt(${diff(small, '==')})
}
` };
}

function preloadProgram({ digits, zeros, negative }) {
  const literal = (negative ? '-' : '') + '0.' + '0'.repeat(zeros) + digits;
  const load = setup => ({ expected: [Number(literal)], source: `program Fuzz {
  ${setup ? 'state { expected_mode_only("grd") }\n  ' : ''}halt(${literal})
}
` });
  return { ...load(false), opposite: load(true) };
}

function initializerProgram({ base, offset, draw, observe }) {
  // A singleton draw makes the dependency dynamic without relying on a
  // particular RNG sequence. Some cases read the middle field only in setup.
  const total = base + offset;
  return { expected: observe ? [total, total % 10] : [total % 10], source: `program Fuzz {
  state {
    x: packed = ${draw ? `random(${base}..${base})` : base}
    y: packed = sum(x, ${offset})
    z: packed = digit_at(y, 1)
  }
  ${observe ? 'pause(y)\n  ' : ''}halt(z)
}
` };
}

function squareProgram({ formula, a, b }) {
  return { expected: [a * a, b * b], source: `program Fuzz {
  state {
    a: packed = ${a}
    b: packed = ${b}
  }
  fn f(v) { return ${formula} }
  pause(f(a))
  halt(f(b))
}
` };
}

// The inputs, expectations and draw counts are independent of compiler output.
// Fixed ROM sequences below start with a fresh machine, just like execute().
function sample(body, expected, opts = {}) {
  return {
    source: 'program Fuzz {\n' + body + '\n}\n',
    expected: Array.isArray(expected) ? expected : [expected], ...opts,
  };
}

// Observe the untouched array element, the prompt/response boundary, or the
// next draw as well as the final result of a compound expression.
function interactionProgram({variant, x, y, k, digit}) {
  const arr = `state {\n  a: packed[1..3] = [${x}, ${y}, ${k}]\n  i: packed = 1\n}\n`;
  const observe = '\npause(a[1])\nhalt(a[2])';
  const setup = (n, expression, expected) => sample(`state {
  x: packed = random(${n}..${n})
  y: packed = ${expression}
}\nhalt(y)`, expected, {setupDraws: 1});
  const board = 'board f(1..2, 1..2)\nstate { m: cells(f) = 0 }\nm += 11\n';
  const pair = (expression, evaluate, maxCells) => sample(`state {
  i: counter 1..9
  j: counter 1..9
}
i = read()
j = read()
halt(${expression})`, evaluate(x, y), {
    inputs: [x, y], maxCells, replay: [[1, 9], [3, 3], [4, 1]].map(([i, j]) =>
      ({inputs: [i, j], expected: [evaluate(i, j)]})),
  });
  switch (variant) {
    case 0:
      return sample(arr + 'a[i] += a[i+1]' + observe, [x + y, y]);
    case 1:
      return sample(arr + 'a[i+1] = a[i+1] - a[abs(i)]' + observe, [x, y - x]);
    case 2:
      return sample(arr + `halt(digit_set(a[i+2], 1, ${digit}))`, k - k % 10 + digit);
    case 3:
      return sample(`state { a: packed[1..3] = [1, random(${x}..${x}) > ${digit}, 2] }
halt(a[2])`, +(x > digit), {setupDraws: 1});
    case 4:
      return setup(digit, `${k} + 2 * (${x} + (!x))`, k + 2 * (x + !digit));
    case 5:
      return setup(digit, `${k} + 2 * (${x} + int(x))`, k + 2 * (x + digit));
    case 6:
      return sample(`state {
  x: packed = random(${k}..${k})
  i: packed = 2
  p: packed = ${digit}
  y: packed = ${x} - digit_add(x, i, p)
}\nhalt(y)`, x - (k + 10 * digit), {setupDraws: 1});
    case 7: {
      const power = 3 + digit % 2;
      return sample(`state { k: packed = ${power} }\nhalt(read() ^ k)`,
        (-x) ** power, {inputs: [x + '-']});
    }
    case 8:
      return sample(`const K = 0.99999999
state { x: packed }
x = read()
match x {
  K => halt(${x})
  otherwise => halt(${k})
}`, k, {inputs: [1], replay: [{inputs: ['99999999E-8'], expected: [x]}]});
    case 9:
      return sample(board + 'halt(neighbor_count(m, random(12..12)))', 1, {draws: 1});
    case 10:
      return sample(board + 'halt(line_count(m, 12))', 1);
    case 11:
      return sample(`state { x: packed = ${digit} }
fn ask() {
  if x { pause(${k}) } else { pause(${k + 1}) }
}
ask()
halt(read() > ${y})`, +(x > y), {inputs: [x], stops: 2});
    case 12: {
      const prompt = `fn f() { return read() + ${y} }\npause(${k})\n`;
      const used = sample('state { a: packed }\n' + prompt + 'a = read()\nhalt(f())', x + y,
        {inputs: [digit, x], stops: 3});
      return sample(prompt + 'halt(f())', x + y, {inputs: [x], stops: 2, opposite: used});
    }
    case 13: {
      const divisor = x + 1;
      const type = y % 3;
      const start = type === 0 ? 'loop {\n' :
        `state { n: ${type === 1 ? 'packed' : 'counter 1..9'} }\nloop {\n  n = random(1..9)\n`;
      const rem = `${type === 0 ? 'random(1..9)' : 'n'} % ${divisor}`;
      const expr = [rem, `(${rem}) == 0`, `(${rem}) != 0`, `1 + (${rem})`][digit % 4];
      const expected = [4, 6, 9, 1, 8, 9, 4, 6].map(n => {
        const r = n % divisor;
        return [r, +(r === 0), +(r !== 0), r + 1][digit % 4];
      });
      return sample(start + `  pause(${expr})\n}`, expected, {draws: 1});
    }
    case 14: {
      const expr = digit % 2 ? `digit_add(i, 2, ${x})` : 'grid_norm(i, 10)';
      return sample(`state { i: counter 0..9 }\ni = read()\nhalt(${y}, ${expr})`,
        100 * y + (digit % 2 ? x * 10 + digit : digit || 10), {inputs: [digit]});
    }
    case 15: {
      const tiny = places => '0.' + '0'.repeat(places - 1) + x;
      return sample(`halt(${tiny(k)})`, Number(x + 'e-' + k), {rejection: {
        source: `program Bad {\n  halt(${tiny(100 + digit)})\n}\n`,
        message: 'Number exponent is out of range'}});
    }
    case 16:
      return pair('max(i, j) - min(i, j)', (i, j) => Math.abs(i - j), 8);
    case 17:
      return pair('digit_set(digit_set(12, 1, i), 1, j)', (_, j) => 10 + j, 5);
    case 18:
      return pair('eq_any(i, 1, 2, 3) == 0', i => +(i <= 3), 12);
    case 19:
      return pair('i > j || i < j', (i, j) => +(i !== j), 9);
  }
  throw new Error('Unknown interaction case ' + variant);
}

function boundaryProgram({variant, x, y, k, digit}) {
  const raw = (takes, code) => `raw {
  takes ${takes}
  returns X -> result
  clobbers X, Y, Z, T, X1
  code {
    ${code}
  }
}`;
  const block = value => raw('X = ' + value, 'БП done\n    9\n    done:\n    0D\n    ' + value);
  const vars = 'state {\n i: counter 1..9\n j: counter 0..9\n}\ni = read()\nj = read()\n';
  const power = 1 + x % 6;
  const label = (10 ** 8 - 1 - digit % 5) + 'E' + (power - 8);
  switch (variant) {
    case 0:
      return sample('loop { pause(int(random(1..9))) }', [4, 6, 9, 1, 8, 9, 4], {draws: 1});
    case 1:
      return sample(`if read() + ${x} * read() > ${k} { halt(1) }\nhalt(0)`,
        +(y + x * digit > k), {inputs: [y, digit]});
    case 2:
      return sample(`state { a: counter[1..3] 0..${k - 1} = ${k - 1} }
a[${1 + x % 3}] += ${y}
halt(a[${1 + x % 3}] % ${k})`, (k - 1 + y) % k);
    case 3: {
      const n = 100 * x + 10 * y + digit;
      return sample(`halt(${k} - digit_set(read(), read(), read()))`,
        k - (n + (digit - y) * 10), {inputs: [n, 2, digit]});
    }
    case 4:
      return sample(`halt(${k} - (${y} == random(${x}..${x})))`, k - (y === x), {draws: 1});
    case 5:
      return sample(`state {\n a: packed = ${label}\n b: packed = 1E${power}\n}
pause(max(a,b))\nhalt(min(a,b))`, [10 ** power, Number(label)]);
    case 6:
      return sample(`state { x: packed = ${label} }
match x {
  ${10 ** power - 1}..${10 ** power} => halt(1)
  ${label} => halt(2)
  otherwise => halt(0)
}`, 2);
    case 7: {
      const q = `(${k} / ${x})`;
      const expr = [`!${q}`, `${q} && 0`, `${q} || 0`][digit % 3];
      return sample(`const A = ${expr}\nhalt(A)`, +(digit % 3 === 2));
    }
    case 8:
      return sample(`state {
  x: packed = random(${x}..${x})
  y: packed = ${k} - (x > ${digit} && x < ${y})
}\nhalt(y)`, k - (x > digit && x < y), {setupDraws: 1});
    case 9:
      return sample(`state { x: packed = (-${x}E-${k}) ^ 1 }\nhalt(x)`, Number('-' + x + 'e-' + k));
    case 10: {
      const n = (10000000 + k * 100 + x * 10 + y) * 10;
      return sample(`state {\n x: packed = ${n}.0\n y: packed = random(1..1)\n}\npause(x)\nhalt(y)`,
        [n, 1], {setupDraws: 1});
    }
    case 11:
      return sample(`halt(${x}E-${k})`, Number(x + 'e-' + k), {rejection: {
        source: `program Bad {\n state { x: packed = ${x}E-${100 + k} }\n halt(x)\n}\n`,
        message: 'Number exponent is out of range'}});
    case 12:
      return sample(`halt(${y}E${k})`, Number(y + 'e' + k));
    case 13:
      return sample(`state {\n a: packed[1..2] = [random(1..9), ${k}]\n b: packed = random(1..9)\n}
pause(a[1])\nhalt(b)`, [4, 6], {setupDraws: 2});
    case 14:
      return sample(`state {\n n: packed = ${k}\n result: packed\n}\n${raw('Y = n, X = n', '-')}\nhalt(result)`, 0);
    case 15:
      return sample(`state {\n n: packed = ${k}\n result: packed\n}
${raw(`T = ${x}, Z = ${y}, Y = ${digit}, X = n - ${x}`, '+\n    +\n    +')}\nhalt(result)`, k + y + digit);
    case 16:
      return sample(`state { result: packed }\n${block(x)}\npause(result)\n${block(digit)}\nhalt(result)`, [x, digit]);
    case 17:
      return sample(`state { result: packed }\n${raw('X = ' + k, 'F x^{2}')}\nhalt(result)`, k * k);
    case 18:
      return sample(vars + 'halt(digit_set(i, 1, j))', digit, {
        inputs: [x, digit], maxCells: 3, replay: [{ inputs: [9, 0], expected: [0] }],
      });
    case 19:
      return sample(vars + 'halt(max(i, j) + min(i, j))', x + digit, {
        inputs: [x, digit], maxCells: 6, replay: [{ inputs: [1, 0], expected: [1] }],
      });
  }
  throw new Error('Unknown boundary case ' + variant);
}

// Exercise interactions between the stack, procedure calls and board
// encodings. Each probe checks the visible result, independent of layout.
function compositionProgram({variant, x, y, k, digit}) {
  const pair = (expr, result, maxCells) => sample(`state {
  i: counter 1..9
  j: counter 1..9
}
i = read()
j = read()
halt(${expr})`, result(x, y), {inputs: [x, y], maxCells, stops: 3,
    replay: [[1, 9], [9, 1]].map(inputs => ({inputs, expected: [result(...inputs)]}))});
  const single = (expr, evaluate, maxCells) =>
    sample(`state { i: counter 1..9 }\ni = read()\nhalt(${expr})`, evaluate(x),
      {inputs: [x], maxCells, replay: [{inputs: [9], expected: [evaluate(9)]}]});
  switch (variant) {
    case 0:
      return sample(`state { b: packed = ${x} }
fn first(u, v) { return u }
pause(int(first(b, sum(${k}, (${digit} || b))) / ${y}))
halt(${y})`, [Math.trunc(x / y), y]);
    case 1:
      return sample(`state {
  a: packed[1..2] = [${x}, ${y}]
  i: packed = 1
}
fn touch() {
  a[2] = ${k}
  return ${digit}
}
a[i] = touch()
pause(a[1])
halt(a[2])`, [digit, k]);
    case 2:
      return sample(`state {
  n: packed
  a: packed
}
loop {
  n = read()
  a = n
  pause(${digit % 2 ? 'a > ' + y : 'a % ' + (y + 1)})
}`, digit % 2 ? +(x > y) : x % (y + 1), {inputs: [x]});
    case 3: {
      const high = digit % 2;
      const call = high ? `max(${k}, x)` : `min(x, ${k})`;
      return sample(`state { x: packed }\nx = read()\nhalt(${call} - x)`,
        high ? k - x : 0, {inputs: [x],
          replay: [{inputs: [k + y], expected: [high ? 0 : -y]}]});
    }
    case 4: {
      const power = 2 + digit % 3;
      return sample(`state { a: packed[1..2] = [${power}, ${k}] }\nhalt(read() ^ a[1])`,
        (-x) ** power, {inputs: [x + '-']});
    }
    case 5:
    case 6: {
      // The first cold ROM draw is in [1/3, 4/9). Dense indices
      // 3 (3x3) and 1 (2x2) are translated independently to yx.
      const size = variant === 5 ? 3 : 2;
      const a = (x - 1) % (11 - size), b = (y - 1) % (11 - size);
      const cell = 10 * b + a + (size === 3 ? 10 : 1);
      const board = `board f(${a}..${a + size - 1}, ${b}..${b + size - 1})\n`;
      // A pending summand must survive the decimal coordinate conversion.
      const opposite = size === 3 ? sample(board + 'halt(3 + random(f))', 3 + cell, {draws: 1}) :
        undefined;
      return sample(board + 'halt(random(f))', cell, {draws: 1, opposite});
    }
    case 7: {
      const last = 1 + x % 6;
      const range = `0..${last}`;
      return sample(`board f(${digit % 2 ? range + ', 0..0' : '0..0, ' + range})
state { m: cells(f) = 0 }
m += ${y % (last + 1)}
halt(line_count(m, ${digit % (last + 1)}))`, 1);
    }
    case 8: {
      const a = x - 1, b = y - 1, first = a + 10 * b;
      return sample(`board f(${a}..${a + 1}, ${b}..${b + 1})
state { m: cells(f) = 0 }
m += ${first}
m += ${first + 1}
halt(line_count(m, ${first}))`, 2);
    }
    case 9:
      return sample(`state { a: packed }
fn f() { return read() + ${digit} }
pause(${k})
a = f()
pause(${k + 1})
halt(10 * a + f())`, 10 * (x + digit) + y + digit, {inputs: [x, y]});
    case 10:
      return sample(`state { n: packed }
fn ask() {
  match n {
    1 => pause(${k})
    2 => pause(${k + 1})
    otherwise => pause(${k + 2})
  }
}
n = read()
ask()
halt(read() + ${y})`, x + y, {inputs: [digit % 3, x]});
    case 11:
      return sample(`fn f() { return !read() }\npause(${k})\nhalt(f())`,
        +!digit, {inputs: [digit], stops: 2, replay: [{inputs: [0], expected: [1]}]});
    case 12:
    case 13:
    case 14: {
      const d = x + 1;
      const [expr, evalRoll] = variant === 12 ? [`grid_norm(n, ${d})`, n => n % d || d] :
        variant === 14 ? [`int(n / ${d})`, n => Math.trunc(n / d)] :
          [['n % 2 != 1', n => +(n % 2 !== 1)], ['1 == n % 2', n => n % 2],
            [`abs(n % ${d})`, n => n % d]][digit % 3];
      const rolls = [4, 6, 9, 1, 8, 9, 4, 6, 4, 1, 6, 7];
      return sample(`state { n: ${y % 2 ? 'packed' : 'counter 1..9'} }
loop {
  n = random(1..9)
  pause(${expr})
}`, rolls.map(evalRoll), {draws: 1});
    }
    case 15:
      return pair(digit % 2 ? 'min(i, max(i, j))' : 'max(i, min(j, i))', i => i, 5);
    case 16:
      return pair('digit_set(10*i + j, 1, digit_at(10*i + j, 1))', (i, j) => 10 * i + j, 8);
    case 17:
      return single(`grid_norm(i + ${9 * y}, 9)`, i => i, 2);
    case 18:
      return single(`near_any(i, 1, ${y - 1}, ${y}, ${y + 1}) >= 0`,
        i => +(Math.abs(i - y) <= 2), 14);
    case 19: {
      const d = [2, 4, 5, 10][digit % 4];
      return single(`int(i / ${d}) * ${d} + i % ${d}`, i => i, 2);
    }
  }
}

// Observe the value still needed after the tested operation. Keep the
// expected arithmetic independent of the alternative source spelling.
function preservationProgram({variant, x, y, k, digit}) {
  const input = 'state { x: packed }\nx = read()\n';
  const bank = `state {\n  a: packed[1..2] = [${x}, ${y}]\n  i: packed = 1\n}\n`;
  const expression = (e, result, opts = {}) => sample(`halt(${e})`, result, opts);
  const setup = (e, result, draw = 0) =>
    sample(`state { n: packed = ${e} }\nhalt(n)`, result, {
      setupDraws: draw, opposite: expression(e, result, {draws: draw}),
    });
  const compact = (e, evalAt, maxCells, two = false) => {
    const body = two ? 'state {\n  i: counter 1..9\n  j: counter 1..9\n}\ni = read()\nj = read()'
      : 'state { i: counter 1..9 }\ni = read()';
    const data = (a, b) => ({inputs: two ? [a, b] : [a], expected: [evalAt(a, b)]});
    return sample(`${body}\nhalt(${e})`, evalAt(x, y), {
      inputs: data(x, y).inputs, maxCells, stops: two ? 3 : 2, replay: [data(1, 1), data(9, 2)],
    });
  };
  const bit = digit % 4;
  switch (variant) {
    case 0:
      return sample(input + `if x > 0 { x += ${k} }\nhalt(x)`, x + k,
        {inputs: [x], replay: [{inputs: [0], expected: [0]}]});
    case 1:
      return sample(input + `pause(${['!x', 'x == 0', 'x || 0'][digit % 3]})\nhalt(x)`,
        [+(digit % 3 === 2), x], {inputs: [x], replay: [{inputs: [0], expected: [+(digit % 3 !== 2), 0]}]});
    case 2:
      return sample(`state { x: packed }\nx = ${k}\nif x { pause(${digit}) }\nhalt(x)`, [digit, k]);
    case 3:
      return sample(bank + 'a[i] += a[i] + i\nhalt(a[1])', 2 * x + 1,
        {opposite: sample(bank + 'a[i] += a[1] + i\nhalt(a[1])', 2 * x + 1)});
    case 4: {
      const n = 2 + x % 3;
      const decl = digit % 3 === 1 ? `const N = ${n}\n` : '';
      const fn = digit % 3 === 2 ? 'fn power() { return a[1] }\n' : '';
      const exp = fn ? 'power()' : decl ? 'a[1]' : 'a[1 + 0]';
      return sample(`${decl}state { a: packed[1..2] = [${decl ? 'N' : n}, ${k}] }\n${fn}halt(read() ^ ${exp})`,
        (-y) ** n, {inputs: [`${y}-`], replay: [{inputs: ['2-'], expected: [(-2) ** n]}]});
    }
    case 5:
      return sample(input + `if x == 1 { pause(${k}) } else { pause(${k + 1}) }\nhalt(read() + ${y})`,
        x + y, {inputs: [1, x], replay: [{inputs: [2, digit], expected: [digit + y]}]});
    case 6:
      return expression(`int(${x} + 2 * random(${y}, ${y}.5))`, x + 2 * y, {draws: 1});
    case 7:
      return setup(`${k} - int(random(${x}, ${x + 1}))`, k - x, 1);
    case 8: {
      // The second pause exposes the actual roll, not just its parity.
      const rolls = [4, 6, 9, 1, 2, 3, 5, 6];
      const draw = digit % 2 ? 'a = random(1..9)\n  n = a' : 'n = random(1..9)';
      const parity = ['n % 2', 'n % 2 > 0', '0 < n % 2', 'n % 2 >= 1'][x % 4];
      return sample(`state {\n  n: packed\n  a: packed\n}\nloop {\n  ${draw}\n  pause(${parity})\n  pause(n)\n}`,
        rolls.flatMap(n => [n % 2, n]), {draws: 1});
    }
    case 9:
      return expression(`${x} < bit_mask(${k % 28})`, +(x <= 8));
    case 10:
      return expression(`${k} - bit_has(bit_mask(${x}), ${digit})`, k - +(x === digit));
    case 11:
      return setup(`${k} - bit_mask(${bit})`, (10 * (k - 8) - 2 ** bit) / 10);
    case 12:
      return setup(`bit_or(bit_mask(${bit}), bit_mask(${4 + y % 4}))`,
        (800 + 10 * 2 ** bit + 2 ** (y % 4)) / 100);
    case 13: {
      const count = digit % 2 ? 'neighbor_count' : 'line_count';
      const board = 'board f(0..1, 0..1)\nstate { m: cells(f) = 0 }\nm += 0\n';
      return sample(board + `halt(${k} - ${count}(m, 1))`, k - 1);
    }
    case 14:
      return sample(`state { x: counter 0..99 }\nfn next(t) { return t + ${y} }\nx = read()\nhalt(${x}, next(x))`,
        1000 * x + k + y, {inputs: [k], replay: [{inputs: [99], expected: [1000 * x + 99 + y]}]});
    case 15:
      return compact(digit % 2 ? 'min(i,j) == max(j,i)' : 'max(i,j) == min(i,j)',
        (i, j) => +(i === j), 12, true);
    case 16:
      return compact(`i ^ 2 + j ^ 2 - 2 * ${digit % 2 ? 'j * i' : 'i * j'}`,
        (i, j) => (i - j) ** 2, 8, true);
    case 17:
      return compact(`i % ${digit % 2 ? 4 : 8} % 2`, i => i % 2, 10);
    case 18:
      return compact(`digit_at(digit_set(${k}, 1, i), 1)`, i => i, 2);
    case 19: {
      const mid = 4 + x % 3;
      const labels = [mid - 2, mid - 1, mid, mid + 1, mid + 2];
      return compact(`eq_any(i, ${labels.join(', ')}) == 0`, i => +(Math.abs(i - mid) <= 2), 13);
    }
  }
}

function program(test) {
  if (test.form === 'preservation') return preservationProgram(test);
  if (test.form === 'composition') return compositionProgram(test);
  if (test.form === 'interaction') return interactionProgram(test);
  if (test.form === 'boundary') return boundaryProgram(test);
  const { form, n } = test;
  if (form === 'residue') {
    const { width, amount, up } = test;
    const start = up ? width - 1 : 1 - width;
    const residue = (start + (up ? amount : -amount)) % width;
    return { expected: [residue, residue], source: `program Fuzz {
  state { i: counter ${1 - width}..${width - 1} = ${start} }
  i ${up ? '+=' : '-='} ${amount}
  pause(i % ${width})
  i %= ${width}
  halt(i)
}
` };
  }
  if (form === 'readBranch') {
    const { op, input, limit, second, marker } = test;
    const offset = second ? 0 : test.offset || 0;
    const left = offset ? `read() + ${offset}` : 'read()';
    const condition = `${left} ${op} ${second ? 'read()' : limit}`;
    const hit = binary[op](input + offset, limit);
    const inputs = second ? [input, limit] : [input];
    // At the half tick the ROM rounds 10 - x up, but x - 10 to zero.
    // Replay both orders against the same code, including equality tests.
    const replay = value => second ? [
      { inputs: [10, 9.9999995], expected: [binary[op](1, 0) ? value : 0] },
      { inputs: [9.9999995, 10], expected: [binary[op](0, 0) ? value : 0] },
    ] : undefined;
    return { inputs, expected: [hit ? marker : 0], replay: replay(marker), source: `program Fuzz {
  if ${condition} { halt(${marker}) }
  halt(0)
}
`, opposite: { inputs, expected: [hit], replay: replay(1), source: `program Fuzz {
  halt(${condition})
}
` } };
  }
  if (form === 'macroDraw') {
    const { base, digit, macro } = test;
    const draw = `random(${base}..${base})`;
    const [formula, result] = {
      digit_at: [`digit_at(${draw}, 1)`, base % 10],
      digit_set: [`digit_set(${draw}, 1, ${digit})`, base - base % 10 + digit],
      eq_any: [`eq_any(${draw}, ${base - 1}, ${base + digit})`, 0 - digit],
      near_any: [`near_any(${draw}, 1, ${base + 2}, ${base + digit})`, 1 - Math.min(2, digit)],
    }[macro];
    return { expected: [result], setupDraws: 1, source: `program Fuzz {
  state { y: packed = ${formula} }
  halt(y)
}
` };
  }
  if (form === 'bankInit') {
    const { values, index, draw } = test;
    const items = values.map((v, i) => draw && i === index - 1 ? `random(${v}..${v})` : v);
    return { expected: [values[index - 1] + 1], source: `program Fuzz {
  state {
    a: packed[1..3] = [${items.join(', ')}]
    y: packed = a[${index}] + 1
  }
  halt(y)
}
` };
  }
  if (form === 'stops') {
    const { value, offset } = test;
    // A lone stop can return to address 00 through unused program cells.
    // Seeing the same value again would miss this lost continuation.
    const pair = expr => ({ expected: [value, value], stops: 2, source: `program Fuzz {
  pause(${expr})
  halt(${value})
}
` });
    return { ...pair(value), opposite: pair(`${value + offset} - ${offset}`) };
  }
  if (form === 'assigned') {
    const { value, k, sum, draw } = test;
    const rhs = draw ? `random(${value}..${value})` : value;
    return { expected: [value + (sum ? 2 * k : 0)], source: `program Fuzz {
  state { i: counter 0..9 = 0 }
  i = ${rhs}
  halt(${sum ? `sum(i, ${k}, ${k})` : `${k} - (${k} - i)`})
}
` };
  }
  if (form === 'rollover') return rolloverProgram(test);
  if (form === 'case') {
    const sample = operandProgram(test);
    return { ...sample, source: sample.source.replaceAll('read()', 'ReAd()')
      .replace(/digit_set|eq_any|near_any/g, name => name.toUpperCase()) };
  }
  if (form === 'alignment' || form === 'relation') return alignmentProgram(test);
  if (form === 'preload') return preloadProgram(test);
  if (form === 'initializer') return initializerProgram(test);
  if (form === 'square') return squareProgram(test);
  if (form === 'offsets') {
    const { a, k, m } = test;
    return { expected: [a + k + m], source: `program Fuzz {
  state { a: counter 0..9 = ${a} }
  halt(sum(a, ${k}, ${m}))
}
` };
  }
  if (form === 'return') return returnProgram(test);
  if (form === 'dispatch') return dispatchProgram(test);
  if (form === 'normalize') return normalizeProgram(test);
  if (form === 'static') return staticProgram(test);
  if (form === 'operands') return operandProgram(test);
  if (form === 'precision') return precisionProgram(test);
  if (form === 'grouping') return groupingProgram(test);
  if (form === 'constant' || form === 'bound') return constantProgram(test);
  if (form === 'threshold') return thresholdProgram(test);
  if (form === 'preview') return previewProgram(test);
  if (form === 'shadow') return shadowProgram(test);
  if (form === 'popcount') return popcountProgram(test);
  if (form === 'grid') return gridProgram(test);
  if (form === 'prompt') return promptProgram(test);
  if (form === 'match') return matchProgram(test);
  if (form === 'typed') return typedProgram(test);
  if (form === 'bank') return bankProgram(test);
  if (form === 'while') return whileProgram(test);
  if (form === 'board') return boardProgram(test);
  if (form === 'read') return readProgram(test);
  if (form === 'array' || form === 'group') return indexedProgram(test);
  if (form === 'nested') return nestedProgram(test);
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
${transfer('i', skip, 'continue')}${transfer('i', stop, 'break')}    n += i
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

function execute(compiled, count, inputs = []) {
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
  for (const digit of inputs) {
    resume();
    calc.inputNumber(digit, { clear: true });
  }
  return Array.from({ length: count }, resume);
}

function matchesDisplay(text, expected) {
  // The MK-61 switches to scientific notation below one. Reject error
  // displays and compare the exact decimal value without a tolerance.
  // With all eight digits occupied the negative exponent touches the mantissa.
  const match = /^(-?\d+,\d*)(?:\s*(-\d{2})|\s+(\d{2}))?$/.exec(text);
  return !!match && Number(match[1].replace(',', '.') + 'e' + (match[2] || match[3] || 0)) === expected;
}

function compare(compiled, expected, limit, inputs) {
  const codes = compiled.steps.map(s => s.hex).join(' ');
  const listing = {
    cells: compiled.steps.length, codes, preloads: compiled.preloads,
    setup: compiled.setupProgram?.steps.map(s => s.hex).join(' '),
  };
  // Never run a truncated program, even if the ROM loader would accept it.
  if (listing.cells > limit) return { status: 'overrun', limit, ...listing };
  // Every generated program has a terminal halt. Detect a deleted
  // continuation before spending 2000 ROM frames on each reduction.
  if (!compiled.steps.some(step => step.opcode === 0x50))
    return { status: 'execution', message: 'No stop instruction', ...listing };
  try {
    const actual = execute(compiled, expected.length, inputs);
    const wrong = actual.findIndex((s, i) => !matchesDisplay(s, expected[i]));
    if (wrong >= 0) return { status: 'mismatch', screen: wrong + 1, actual, ...listing };
    return { status: 'pass', actual, ...listing };
  } catch (error) {
    return { status: 'execution', message: error.message, ...listing };
  }
}

// Thresholds use short numeric entries, so their setup opcodes are printed
// in full. Replay only what a reader of the listing can put on the machine.
function setupFromListing(compiled, listing) {
  const setup = listing.split('# Main Listing')[0];
  if (compiled.setupProgram) {
    const codes = [...setup.matchAll(/^\s*\S+\s*\|\s*([0-9A-F]{2}(?: [0-9A-F]{2})*)\s*\|/gm)]
      .flatMap(row => row[1].split(' '));
    if (codes.join(' ') !== compiled.setupProgram.steps.map(step => step.hex).join(' '))
      throw new Error('Setup listing does not reproduce the installer');
    return compiled;
  }
  const block = setup.match(/Setup Block:\s*(`[^`]+`)/)?.[1] || '';
  const { assignments, diagnostics } = parseProgramText(block);
  if (diagnostics.length) throw new Error(diagnostics.join('\n'));
  for (const preload of compiled.preloads)
    if (!assignments.some(p => p.register.toLowerCase() === preload.register.toLowerCase()))
      throw new Error('Setup block is missing R' + preload.register);
  return { ...compiled, preloads: assignments };
}

async function check({ compiler, budget }, file, flags, report, expectedError) {
  let compiled;
  const compile = async format => {
    const args = ['compile', file, '--strict', '--out', format, ...flags];
    if (budget !== undefined) args.push('--budget', String(budget));
    const { stdout } = await exec(compiler, args, { timeout: 60000, maxBuffer: 8 * 1024 * 1024 });
    return stdout;
  };
  try {
    compiled = JSON.parse(await compile('json'));
    if (expectedError)
      return { status: 'compile', message: 'Expected rejection: ' + expectedError };
    if (report.test.form === 'threshold')
      compiled = setupFromListing(compiled, await compile('listing'));
  } catch (error) {
    if (error.code === 'ENOENT' || error.code === 'EACCES') throw error;
    const message = (error.stderr || error.message).trim();
    if (expectedError && !error.signal && !error.killed &&
        message.includes('error[parse-error]: ' + expectedError)) return null;
    const status = error.killed ? 'timeout' : error.signal ? 'crash'
      : message.includes('BUDGET_EXCEEDED') ? 'budget' : 'compile';
    return { status, message };
  }
  if (report.draws !== undefined) {
    const draws = compiled.steps.filter(s => s.opcode === 0x3b).length;
    if (draws !== report.draws)
      return { status: 'mismatch', message: `Expected ${report.draws} draws, got ${draws}` };
  }
  if (report.maxCells !== undefined && compiled.steps.length > report.maxCells)
    return { status: 'growth', cells: compiled.steps.length, previousCells: report.maxCells };
  if (report.setupDraws !== undefined) {
    const draws = compiled.setupProgram?.steps.filter(s => s.opcode === 0x3b).length ?? 0;
    if (draws !== report.setupDraws)
      return { status: 'mismatch', message: `Expected ${report.setupDraws} setup draws, got ${draws}` };
  }
  if (report.stops !== undefined) {
    const stops = compiled.steps.filter(s => s.opcode === 0x50).length;
    if (stops !== report.stops)
      return { status: 'mismatch', message: `Expected ${report.stops} stops, got ${stops}` };
  }
  for (const replay of report.replay ?? []) {
    const result = compare(compiled, replay.expected, budget ?? 105, replay.inputs);
    if (result.status !== 'pass') return { ...result, replay };
  }
  return compare(compiled, report.expected, budget ?? 105, report.inputs);
}

async function trial(options, file, test) {
  const report = { test, ...program(test) };
  fs.writeFileSync(file, report.source);
  for (const [mode, flags] of Object.entries(modes))
    report[mode] = await check(options, file, flags, report);
  const companion = report.rejection ?? report.opposite;
  if (companion) {
    fs.writeFileSync(file, companion.source);
    for (const [mode, flags] of Object.entries(modes)) {
      if (report[mode].status !== 'pass') continue;
      const result = await check(options, file, flags, { test, ...companion }, companion.message);
      if (result && result.status !== 'pass') report[mode] = { ...result, companion: true };
    }
  }
  return report;
}

// Divisors and exponents are nonzero literals or immutable variables.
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

// Reduce the shape first, then the data. Keep indices in range, steps
// nonzero, and each expression within the original exact arithmetic domain.
function* smallerTests(test) {
  if (test.form === 'boundary' || test.form === 'interaction' ||
      test.form === 'composition' || test.form === 'preservation') {
    for (const [field, value] of Object.entries({x: 1, y: 1, k: 10, digit: 0}))
      if (test[field] > value) yield {...test, [field]: value};
    return;
  }
  if (test.form === 'residue' && test.amount > 1) yield { ...test, amount: 1 };
  if (test.form === 'relation' && test.gap > 5) yield { ...test, gap: 5 };
  if (test.form === 'readBranch' && test.second) yield { ...test, second: false };
  if (test.form === 'readBranch' && test.offset) yield { ...test, offset: 0 };
  if ((test.form === 'bankInit' || test.form === 'assigned') && test.draw)
    yield { ...test, draw: false };
  if (test.form === 'rollover' && test.amount > 1) yield { ...test, amount: 1 };
  if (test.form === 'alignment' && test.gap > 1) yield { ...test, gap: 1 };
  if (test.form === 'preload' && test.zeros) yield { ...test, zeros: 0 };
  if (test.form === 'initializer' && test.observe) yield { ...test, observe: false };
  if (test.form === 'initializer' && test.draw) yield { ...test, draw: false };
  if (test.form === 'return') {
    if (test.twice) yield { ...test, twice: false };
    if (test.offset) yield { ...test, offset: 0 };
    if (Math.abs(test.operand) > 2) yield { ...test, operand: 2 };
    return;
  }
  if (test.form === 'dispatch') {
    if (test.labels.length > 2) yield { ...test, labels: test.labels.slice(0, 2) };
    if (test.selector !== '0') yield { ...test, selector: '0' };
    return;
  }
  if (test.form === 'normalize' && test.shared) yield { ...test, shared: false };
  if (test.form === 'normalize' && test.mixed) yield { ...test, mixed: false };
  if (test.form === 'static' && test.named) yield { ...test, named: false };
  if (test.expr) {
    for (const expr of reductions(test.expr)) yield { ...test, expr };
    return;
  }
  if (test.form === 'popcount') {
    if (test.digits > 1) yield { ...test, digits: 1 };
    for (let i = 0; i < test.payload.length; i++)
      if (test.payload[i] !== '0')
        yield { ...test, payload: [...test.payload].with(i, '0').join('') };
  }
  if (test.form === 'threshold') {
    if (test.score !== test.bound) yield { ...test, score: test.bound };
    if (test.bound !== 10) yield { ...test, bound: 10, score: 10 };
    for (const key of ['yes', 'no'])
      if (test[key].includes('E-') && test[key] !== '1E-13') yield { ...test, [key]: '1E-13' };
    return;
  }
  if (['constant', 'grouping', 'bound'].includes(test.form)) {
    if (!test.quotient && test.a > 1) yield { ...test, a: 1 };
    if (!test.quotient && test.exponent > 11) yield { ...test, exponent: 11 };
    if (test.divisor > 2) yield { ...test, divisor: 2 };
    if (test.step > 1) yield { ...test, step: 1 };
    if (test.end > 1) yield { ...test, end: 1 };
    return;
  }
  if (test.form === 'shadow')
    for (const key of ['lower', 'position', 'replacement'])
      if (test[key]) yield { ...test, [key]: 0 };
  for (const key of ['skip', 'stop', 'outerSkip', 'extra'])
    if (test[key] != null) yield { ...test, [key]: null };
  if (test.form === 'match') {
    for (const key of ['selector', 'label'])
      for (const expr of reductions(test[key])) yield { ...test, [key]: expr };
  }
  for (const key of ['indexCall', 'readCall', 'list'])
    if (test[key]) yield { ...test, [key]: false };
  if (test.slots && test.op && test.op !== '=') yield { ...test, op: '=' };
  for (const key of ['slots', 'inputs']) {
    if (!test[key]) continue;
    for (const [i, value] of test[key].entries())
      if (value) yield { ...test, [key]: test[key].with(i, 0) };
  }
  for (const key of ['factor', 'weight', 'rows', 'columns', 'scale', 'index', 'limit', 'step'])
    if (Math.abs(test[key]) > 1) yield { ...test, [key]: Math.sign(test[key]) };
  for (const key of ['start', 'end', 'sentinel', 'mark', 'probe', 'n', 'a', 'b', 'delta']) {
    const min = test.form === 'grid' && (key === 'mark' || key === 'probe') ? test.x + 10 * test.y : 0;
    if (test[key] && test[key] !== min) yield { ...test, [key]: min };
  }
}

function sameFailure(original, candidate) {
  // Simplifying a short circuit can accidentally enable a skipped tick().
  // Keep the intended call count even in halt-only programs without a second screen.
  if (original.ticks !== candidate.ticks) return false;
  return Object.keys(modes).every(mode => {
    const a = original[mode], b = candidate[mode];
    if (a.status !== b.status || a.companion !== b.companion) return false;
    if (a.status === 'mismatch')
      return a.screen === b.screen && a.actual[1] === b.actual[1];
    if (a.status === 'compile' || a.status === 'execution')
      return a.message.split('\n')[0] === b.message.split('\n')[0];
    return true;
  });
}

async function shrink(options, file, original) {
  let best = original;
  const seen = new Set();
  for (;;) {
    let changed = false;
    for (const test of smallerTests(best.test)) {
      const key = JSON.stringify(test);
      if (seen.has(key)) continue;
      seen.add(key);
      const candidate = await trial(options, file, test);
      if (sameFailure(original, candidate)) {
        best = candidate;
        changed = true;
        break;
      }
    }
    if (!changed) return best;
  }
}

// Allocate indices in the parent, including duplicate detection. A replay
// starting at the reported index always gets exactly the original program.
function* corpus({ seed, start, count, expanded }) {
  const seen = new Set();
  for (let index = start; count > 0; index++) {
    if (index > 0xffffffff) throw new Error('Case index overflow');
    const test = generate(seed, index, expanded);
    if (expanded) {
      const { source } = program(test);
      if (seen.has(source)) continue;
      seen.add(source);
    }
    count--;
    yield { index, test };
  }
}

function recordSizes(report, baseline) {
  if (baseline && baseline.source !== report.source)
    throw new Error('Size baseline does not match the generated source');
  if (baseline && JSON.stringify(baseline.inputs) !== JSON.stringify(report.inputs))
    throw new Error('Size baseline does not match the keyboard inputs');
  const entry = { source: report.source };
  if (report.inputs) entry.inputs = report.inputs;
  for (const mode of Object.keys(modes)) {
    const result = report[mode];
    entry[mode] = result.status === 'pass' ? result.cells : null;
    if (baseline && baseline[mode] !== null) {
      if (!Number.isInteger(baseline[mode]) || baseline[mode] < 1)
        throw new Error('Invalid size baseline for ' + mode);
      result.previousCells = baseline[mode];
      if (result.status === 'pass' && result.cells > baseline[mode])
        result.status = 'growth';
    }
  }
  return entry;
}

async function runCase(options, file, test) {
  const report = await trial(options, file, test);
  if (options.shrink &&
      Object.keys(modes).some(mode => ['mismatch', 'compile', 'execution', 'overrun'].includes(report[mode].status))) {
    const reduced = await shrink(options, file, report);
    if (reduced !== report) report.reduced = reduced;
  }
  return report;
}

async function run(options) {
  const { seed, start, count, compiler, budget, jobs, out } = options;
  if (!compiler) throw new Error('Build mkpro-native or specify --compiler PATH');
  const settings = { seed, start, count, expanded: !!options.expanded, budget: budget ?? 105 };
  const summary = { ...settings, normal: {}, noSearch: {}, failures: 0 };
  const sizes = { ...settings, cases: {} };
  const baseline = options.baseline && JSON.parse(fs.readFileSync(options.baseline, 'utf8'));
  if (options.baseline && (!baseline?.cases ||
      Object.keys(settings).some(key => settings[key] !== baseline[key])))
    throw new Error('Size baseline does not match the requested corpus and budget');
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'mkpro-fuzz-'));
  const cases = corpus(options);
  let completed = 0;
  let folder;
  async function worker(thread) {
    for (let item; !(item = cases.next()).done;) {
      const { index, test } = item.value;
      const file = path.join(temp, `case-${index}.mkpro`);
      let report;
      if (thread) {
        thread.postMessage({ file, test });
        [report] = await once(thread, 'message');
      } else {
        report = await runCase(options, file, test);
      }
      if (baseline && !baseline.cases[index])
        throw new Error('Size baseline missing case ' + index);
      const entry = recordSizes(report, baseline?.cases[index]);
      if (++completed % 1000 === 0)
        console.error(`Checked ${completed}/${count} programs in both modes`);
      if (options['write-sizes']) sizes.cases[index] = entry;
      let failed = false;
      for (const mode of Object.keys(modes)) {
        const { status } = report[mode];
        summary[mode][status] = (summary[mode][status] || 0) + 1;
        if (status !== 'pass') failed = true;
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
      const saveSources = (name, probe) => {
        fs.writeFileSync(name + '.mkpro', probe.source);
        if (probe.rejection) fs.writeFileSync(name + '.invalid.mkpro', probe.rejection.source);
        if (probe.opposite) fs.writeFileSync(name + '.opposite.mkpro', probe.opposite.source);
      };
      saveSources(base, report);
      const record = { seed, index, budget, expanded: !!options.expanded, ...report };
      if (report.reduced) saveSources(base + '.reduced', report.reduced);
      fs.writeFileSync(base + '.json', JSON.stringify(record, null, 2) + '\n');
      fs.unlinkSync(file);
      summary.failures++;
      console.error(`Case ${index}  ${report.normal.status} / ${report.noSearch.status}`);
    }
  }
  try {
    // A lengthy synchronous ROM run must not block other compiler processes
    // from draining stdout or trigger a spurious compiler timeout.
    const concurrency = Math.min(count, jobs);
    const workers = Array.from({ length: concurrency }, async () => {
      const thread = concurrency > 1 ? new Worker(__filename, { workerData: options }) : null;
      try {
        await worker(thread);
      } catch (error) {
        cases.return();
        throw error;
      } finally {
        if (thread) await thread.terminate();
      }
    });
    const results = await Promise.allSettled(workers);
    const failure = results.find(item => item.status === 'rejected');
    if (failure) throw failure.reason;
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
  if (folder) fs.writeFileSync(path.join(folder, 'summary.json'), JSON.stringify(summary, null, 2) + '\n');
  if (options['write-sizes'])
    fs.writeFileSync(options['write-sizes'], JSON.stringify(sizes, null, 2) + '\n');
  console.log(JSON.stringify(summary));
  if (summary.failures || !summary.normal.pass || !summary.noSearch.pass) process.exitCode = 1;
}

function options(argv) {
  const { values } = parseArgs({ args: argv, options: {
    compiler: { type: 'string', default: defaultCompiler },
    budget: { type: 'string' },
    expanded: { type: 'boolean' },
    baseline: { type: 'string' }, 'write-sizes': { type: 'string' },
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
  --expanded            distinct programs with equivalent forms, loops, boards and keyboard input
  --write-sizes FILE    save sources and passing sizes in both modes
  --baseline FILE       fail if any previously passing program grows
  --jobs N              concurrent compiler processes, 1..16 (3)
  --budget N            request and verify a cell limit, 1..105 (MK-61 default 105)
  --out DIR             parent of the failure directory (build/language-fuzz)
  --shrink              try smaller programs on failure`);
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

if (require.main === module && parentPort) {
  parentPort.on('message', async ({ file, test }) => {
    parentPort.postMessage(await runCase(workerData, file, test));
  });
} else if (require.main === module) {
  main().catch(error => {
    console.error(error.message);
    process.exitCode = 2;
  });
}
module.exports = { generate, program, execute, reductions, smallerTests, sameFailure, compare, corpus,
  recordSizes, matchesDisplay, setupFromListing };
