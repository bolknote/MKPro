'use strict';

const { test } = require('node:test');
const assert = require('node:assert/strict');
const { generate, program, execute, reductions, smallerTests, sameFailure, compare, corpus,
  matchesDisplay, recordSizes, setupFromListing } = require('./mkpro-fuzz.cjs');

test('each index reproduces the same program in isolation', () => {
  const cases = Array.from({ length: 64 }, (_, i) => program(generate(61, i)));
  assert.match(cases[51].source, /a \+= \(\(\(!0\) \* n\) <= 3\)/);
  assert.deepEqual(cases[51].expected, [0, 0]);
  for (let i = cases.length - 1; i >= 0; i--)
    assert.deepEqual(program(generate(61, i)), cases[i]);
  assert.notDeepEqual(program(generate(62, 51)), cases[51]);
});

test('the oracle tracks evaluation order and skipped calls', () => {
  const observe = (expr, form = 'pause') => program({ a: 2, b: -3, n: 1, form, expr }).expected;
  assert.deepEqual(observe(['first', 'n', 'tick()']), [1, 2]);
  assert.deepEqual(observe(['pair', 'tick()', 'tick()']), [23, 3]);
  assert.deepEqual(observe(['+', 'tick()', 'n'], 'update'), [6, 2]);
  assert.deepEqual(observe(['&&', 0, 'tick()']), [0, 1]);
  assert.deepEqual(observe(['||', -1, 'tick()']), [1, 1]);
  assert.deepEqual(observe(['&&', 1, 'tick()'], 'if'), [1, 2]);
  assert.deepEqual(observe(['div', -7, 3]), [-2, 1]);
  assert.deepEqual(observe(['%', -7, 3]), [-1, 1]);
});

test('expanded corpus includes distinct deep, indexed, fractional and loop programs', () => {
  const inputs = new Set(), forms = new Set();
  let deep = false, power = false, variableDivisor = false, fractional = false;
  for (const { index, test } of corpus({ seed: 61, start: 0, count: 10000, expanded: true })) {
    const { source, expected } = program(test);
    assert.deepEqual(test, generate(61, index, true));
    assert.ok(expected.every(Number.isFinite));
    inputs.add(source);
    forms.add(test.form);
    if (test.expr) deep ||= test.expr.flat(Infinity).length > 9;
    power ||= source.includes(' ^ ') || source.includes(' ** ');
    variableDivisor ||= source.includes(' % b') || source.includes(' / b');
    fractional ||= expected.some(value => !Number.isInteger(value));
  }
  assert.equal(inputs.size, 10000);
  for (const target of ['array', 'group', 'nested', 'loop', 'if', 'assign', 'update',
    'match', 'typed', 'bank', 'while', 'board', 'grid', 'prompt', 'read',
    'shadow', 'precision', 'popcount', 'grouping', 'constant', 'bound', 'threshold', 'preview',
    'return', 'dispatch', 'normalize', 'static', 'operands', 'case', 'alignment',
    'initializer', 'square', 'preload', 'offsets', 'rollover', 'residue', 'relation',
    'readBranch', 'macroDraw', 'bankInit', 'stops', 'assigned', 'composition', 'preservation'])
    assert.ok(forms.has(target));
  assert.ok(deep && power && variableDivisor && fractional);
});

test('expanded numeric oracles account for rounding, name binding and masked digits', () => {
  const rounding = { form: 'precision', a: 12, exponent: 12, literal: true };
  assert.deepEqual(program(rounding).expected, [0]);
  assert.deepEqual(program({ ...rounding, grouped: true }).expected, [12]);
  const step = { form: 'shadow', lower: 2, position: 1, direction: 1, name: 'sign', replacement: 2 };
  assert.deepEqual(program(step).expected, [41]);
  assert.deepEqual(program({ ...step, position: 2, name: 'frac' }).expected, [40]);
  const count = { form: 'popcount', digits: 7, inclusive: true, payload: '7777777' };
  assert.deepEqual(program(count).expected, [21]);
  assert.deepEqual(program({ ...count, payload: '8888899' }).expected, [2]);
  assert.deepEqual(program({ ...count, digits: 3, payload: '0177777' }).expected, [4]);
});

test('scalar calls and numeric dispatch have independent results at rounding boundaries', () => {
  const call = { form: 'return', op: '>', operand: 2, rhs: 4, offset: 0 };
  assert.deepEqual(program(call).expected, [0]);
  assert.match(program(call).source, /return x > 4/);
  assert.deepEqual(program({ ...call, op: '%', operand: -7, twice: true }).expected, [0, -3]);
  assert.deepEqual(program({ ...call, op: '==', twice: true, offset: 1 }).expected, [2, 1]);
  for (const first of ['1E-13', '-1E8']) {
    const probe = { form: 'dispatch', labels: [first, '1'], selector: '0', marker: 3 };
    assert.deepEqual(program(probe).expected, [3]);
    assert.deepEqual(program({ ...probe, selector: first }).expected, [4]);
    assert.deepEqual(program({ ...probe, selector: '1' }).expected, [5]);
  }
});

test('live dispatch keeps adjacent labels distinct after folding the fixed selector', () => {
  for (const marker of [3, 4]) {
    const { opposite } = program({ form: 'dispatch', labels: ['-1E8', '1'], selector: '1', marker });
    assert.match(opposite.source, /x = read\(\)/);
    assert.deepEqual(opposite.inputs, ['99999998E-8']);
    assert.deepEqual(opposite.expected, [marker]);
    const values = marker % 2 ? ['1', '99999999E-8'] : ['99999999E-8', '1'];
    assert.deepEqual(opposite.replay.map(probe => probe.inputs[0]), ['1-E8', ...values]);
    assert.deepEqual(opposite.replay.map(probe => probe.expected[0]), [marker + 1, marker + 2, marker + 3]);
    assert.equal(opposite.source.match(/\n    1 =>/g).length, 1);
  }
});

test('normalization uses integer residue and invalid companions isolate static checks', () => {
  const wrap = { form: 'normalize', width: 4, shared: true };
  for (const [value, expected] of [[9999997, 1], [-9999999, 1], [99999999, 3], [0, 4]]) {
    const sample = program({ ...wrap, value });
    assert.deepEqual(sample.expected, [expected, expected]);
    assert.match(sample.source, /grid_wrap\(x, 4\)/);
    assert.match(sample.source, /grid_norm\(x\)/);
  }
  for (const [value, fractional, integer] of [[9999997, 0.8, 1], [-9999999, 1.2, 1],
    [99999999, 4, 3], [-9999997, 3.2, 3]]) {
    const sample = program({ ...wrap, mixed: true, value });
    assert.deepEqual(sample.expected, [fractional, integer, fractional, integer]);
    assert.match(sample.source, /fn wrap\(v\)/);
  }
  for (const target of ['flag', 'counter', 'index', 'duplicate']) {
    const sample = program({ form: 'static', target, root: 2, named: true, divisor: 3, marker: 5 });
    assert.deepEqual(sample.expected, [5]);
    assert.match(sample.source, /const K = sqrt\(1\)/);
    assert.match(sample.rejection.source, target === 'index' ? /1 \/ 3/ : /sqrt\(4\)/);
    assert.equal(sample.source.split('\n').slice(2).join('\n'),
      sample.rejection.source.split('\n').slice(2).join('\n'));
    assert.ok(sample.rejection.message);
  }
});

test('input operands and constant macros have independent display and diagnostic checks', () => {
  const operands = { form: 'operands', k: 1234, inputs: [7, 4] };
  for (const [variant, value] of Object.entries({
    cancel: 7, offset: 2475, equal: 0, subtract: 3, update: 1241, digit: 1274,
    set: 6, near: -1, inline: -3,
  })) {
    const sample = program({ ...operands, variant });
    assert.deepEqual(sample.expected, [value, 1234]);
    assert.equal(sample.inputs.length, sample.source.match(/read\(\)/g).length);
  }
  for (const macro of ['sum', 'grid_norm', 'digit_at']) {
    const sample = program({ form: 'static', macro, target: 'index', root: 2, marker: 5 });
    assert.deepEqual(sample.expected, [5]);
    assert.ok(sample.source.includes(macro) && sample.rejection.source.includes(macro));
    assert.notEqual(sample.source, sample.rejection.source);
  }
});

test('grouping and constant uses agree at calculator precision', () => {
  const cancellation = { a: 12, exponent: 12 };
  for (const add of [true, false]) {
    const pair = program({ form: 'grouping', ...cancellation, add });
    assert.deepEqual(pair.expected, [12, 12]);
    assert.match(pair.source, /halt\(a [+-] -\(b - c\)\)/);
  }
  const constant = { form: 'constant', ...cancellation, divisor: 3 };
  assert.deepEqual(program(constant).expected, [0, 3, 0, 1]);
  assert.match(program({ ...constant, subtract: true }).source, /12 - 1E12 \+ 1E12/);
  const quotient = program({ ...constant, quotient: true });
  assert.match(quotient.source, /int\(1 \/ 7 \* 7\)/);
  assert.deepEqual(quotient.expected, [0, 3, 0, 1]);
  const bound = { form: 'bound', ...cancellation, step: 3, end: 7, marker: 0 };
  assert.deepEqual(program(bound).expected, [13]);
  assert.deepEqual(program({ ...bound, marker: 1 }).expected, [3]);
  assert.match(program(bound).rejection.source, /step K /);
  assert.match(program(bound).rejection.message, /cannot be zero/);
  for (const test of [constant, bound])
    for (const candidate of smallerTests(test)) {
      assert.ok(candidate.a > 0 && candidate.exponent >= 11);
      assert.ok((candidate.divisor ?? candidate.step) > 0);
    }
  const preview = program({ form: 'preview', n: 1, delta: 3 });
  assert.deepEqual(preview.expected, [4]);
  assert.match(preview.source, /fn preview_value\(/);
  assert.match(preview.rejection.source, /fn preview\(/);
  assert.match(preview.rejection.message, /reserved/);
});

test('thresholds distinguish tiny values and require reproducible setup listings', () => {
  const test = { form: 'threshold', bound: 100, score: 100, op: '>=', yes: '0', no: '4E-13' };
  assert.deepEqual(program(test).expected, [0]);
  assert.deepEqual(program(test).opposite.expected, [4e-13]);
  assert.match(program(test).opposite.source, / = 99 }/);
  assert.deepEqual(program({ ...test, score: 0 }).opposite.expected, [0]);
  assert.match(program({ ...test, score: 0 }).opposite.source, / = 100 }/);
  assert.deepEqual(program({ ...test, score: 99 }).expected, [4e-13]);
  assert.deepEqual(program({ ...test, op: '<' }).expected, [4e-13]);
  const manual = { preloads: [{ register: '7', value: 'B8' }] };
  const listing = 'Setup Block:\n  `R7=L8`\n# Main Listing\n';
  assert.deepEqual(setupFromListing(manual, listing).preloads, [{ register: '7', value: 'L8' }]);
  const sentinel = { preloads: [...manual.preloads, { register: 'd', value: '1|-00' }] };
  assert.throws(() => setupFromListing(sentinel, listing), /missing Rd/);
  const compiled = { ...sentinel, setupProgram: { steps: [{ hex: '4D' }, { hex: '50' }] } };
  const executable = '# Setup Listing\n 00 | 4D | X→П d\n 01 | 50 | С/П\n# Main Listing\n 00 | 50 |';
  assert.equal(setupFromListing(compiled, executable), compiled);
  assert.throws(() => setupFromListing(compiled, executable.replace('4D', '40')), /installer/);
  assert.throws(() => setupFromListing(compiled, listing), /installer/);
});

test('paired sources use the same inputs and independent replay indices', () => {
  const types = new Set();
  for (let block = 0; block < 1000; block += 20) {
    for (const offset of [0, 2, 4]) {
      const a = generate(61, block + offset, true);
      const b = generate(61, block + offset + 1, true);
      const first = program(a), second = program(b);
      assert.notEqual(first.source, second.source);
      assert.deepEqual(first.expected, second.expected);
      assert.equal(first.ticks, second.ticks);
      if (a.form === 'typed') {
        types.add(a.type);
        assert.deepEqual({ ...a, type: 'packed' }, b);
      } else if (a.form === 'match') {
        assert.deepEqual({ ...a, asIf: true }, b);
      } else {
        assert.deepEqual({ ...a, list: true }, b);
      }
    }
  }
  assert.deepEqual(types, new Set(['counter 0..1', 'flag']));
});

test('computed labels observe a saved selector and skip later calls', () => {
  const test = { form: 'match', n: 0, selector: 'n', label: 'tick()', extra: 3, a: 5, b: 7 };
  assert.deepEqual(program(test).expected, [7, 1]);
  assert.deepEqual(program({ ...test, label: ['&&', 'n', 'tick()'], extra: 'tick()' }).expected,
    [5, 0]);
  assert.deepEqual(program({ ...test, selector: 'tick()', extra: ['||', 'n', 'tick()'] }).expected,
    [5, 2]);
});

test('while conditions, bank copies and board membership have independent oracles', () => {
  const loop = { form: 'while', n: 1, limit: 6, skip: 1, stop: 5, step: 2, sentinel: 5 };
  assert.deepEqual(program(loop).expected, [5, 3]);
  assert.deepEqual(program({ ...loop, sentinel: 11 }).expected, [7, 5]);
  assert.deepEqual(program({ form: 'bank', slots: [0, 7, 3], index: 2 }).expected, [7, 0, 7, 3]);
  const board = { form: 'board', n: 1, mark: 0, probe: 6, scale: 8 };
  assert.deepEqual(program(board).expected, [1, 0]);
  assert.deepEqual(program({ ...board, probe: 0 }).expected, [9, 0]);
  const grid = { form: 'grid', x: 1, y: 0, width: 9, height: 7, mark: 59, probe: 59, n: 1 };
  assert.deepEqual(program(grid).expected, [2]);
  assert.deepEqual(program({ ...grid, probe: 19 }).expected, [1]);
  for (const nested of [true, false]) {
    const prompt = program({ form: 'prompt', inputs: [3, 7], prompt: 42, nested, scale: 9 });
    assert.deepEqual(prompt.inputs, [3, 7]);
    assert.deepEqual(prompt.expected, [34]);
  }
});

test('reducing non-expression programs removes transfers and simplifies indexed updates', () => {
  const cases = [...corpus({ seed: 61, start: 0, count: 1024, expanded: true })];
  for (const form of ['loop', 'nested', 'while', 'array', 'group', 'match', 'read', 'board',
    'grid', 'prompt', 'bank', 'typed']) {
    const example = cases.find(({ test }) => test.form === form && test.factor !== 1);
    assert.ok(example, 'missing ' + form + ' example for reduction');
    const reduced = [...smallerTests(example.test)];
    assert.ok(reduced.length, form);
    for (const item of reduced) {
      const probe = program(item);
      assert.ok(probe.expected.every(Number.isFinite));
      const original = program(example.test);
      assert.notDeepEqual([probe.source, probe.inputs], [original.source, original.inputs]);
    }
    if (['loop', 'nested', 'while'].includes(form))
      assert.ok(reduced.some(item => !program(item).source.includes('break')));
    if (['array', 'group'].includes(form))
      assert.ok(reduced.some(item => !program(item).source.includes(' * ')));
  }
});

test('indexed updates bind the target once before any reads on the right', () => {
  for (const form of ['array', 'group']) {
    const test = { form, slots: [2, -4, -4], n: 0, op: '+=', factor: 8,
      indexCall: true, readCall: true };
    assert.deepEqual(program(test).expected, [-27, 3]);
    assert.deepEqual(program({ ...test, indexCall: false }).expected, [20, 2]);
    assert.deepEqual(program({ ...test, indexCall: false, readCall: false }).expected, [19, 1]);
  }
  assert.deepEqual(program({ form: 'nested', n: 0, rows: 3, columns: 4, skip: 1,
    stop: 3, outerSkip: 2, weight: 10 }).expected, [44, 4]);
});

test('expanded probes compare call spelling, live counters, initializers and exact formulas', () => {
  const mixed = program({ form: 'case', variant: 'subtract', inputs: [3, 2], k: 15 });
  assert.match(mixed.source, /ReAd\(\) - ReAd\(\)/);
  assert.deepEqual(mixed.expected, [1, 15]);
  const wrap = { form: 'rollover', high: 9, amount: 1 };
  assert.deepEqual(program({ ...wrap, up: true }).expected, [10, 1, 9, 1]);
  assert.deepEqual(program({ ...wrap, up: false }).expected, [-1, 1, 0, 1]);
  assert.match(program({ ...wrap, up: true }).opposite.source, /i \+= 2/);
  assert.deepEqual(program({ ...wrap, up: false }).opposite.expected, [9]);
  const chain = { form: 'initializer', base: 1234, offset: 1, observe: true };
  assert.deepEqual(program(chain).expected, [1235, 5]);
  assert.deepEqual(program({ ...chain, draw: true, observe: false }).expected, [5]);
  assert.deepEqual(program({ form: 'offsets', a: 7, k: 12, m: 12 }).expected, [31]);
  for (const formula of ['v ^ 2', 'v ** 2', 'v * v', 'pow(v, 2)'])
    assert.deepEqual(program({ form: 'square', a: 3, b: 4, formula }).expected, [9, 16]);
});

test('computed values, input branches and startup dependencies have independent oracles', () => {
  const wrap = { form: 'residue', width: 10, amount: 2 };
  assert.deepEqual(program({ ...wrap, up: true }).expected, [1, 1]);
  assert.deepEqual(program({ ...wrap, up: false }).expected, [-1, -1]);
  const at = { form: 'relation', places: 7, gap: 5, op: '>' };
  assert.deepEqual(program(at).expected, [1, 1]);
  assert.deepEqual(program({ ...at, op: '<=' }).expected, [0, 0]);
  assert.deepEqual(program({ ...at, op: '==', reverse: true }).expected, [1, 1]);
  const branch = program({ form: 'readBranch', input: 4, limit: 3, second: true,
    op: '>', marker: 19 });
  assert.deepEqual(branch.inputs, [4, 3]);
  assert.deepEqual(branch.expected, [19]);
  assert.deepEqual(branch.opposite.expected, [1]);
  assert.deepEqual(branch.replay.map(probe => probe.expected), [[19], [0]]);
  const adjusted = program({ form: 'readBranch', input: 2, limit: 3, offset: 2,
    op: '>', marker: 19 });
  assert.match(adjusted.source, /read\(\) \+ 2 > 3/);
  assert.deepEqual(adjusted.expected, [19]);
  for (const [macro, value] of Object.entries({ digit_at: 3, digit_set: 24, eq_any: -4, near_any: -1 })) {
    const probe = program({ form: 'macroDraw', base: 23, digit: 4, macro });
    assert.deepEqual(probe.expected, [value]);
    assert.equal(probe.setupDraws, 1);
  }
  const bank = program({ form: 'bankInit', values: [2, 3, 4], index: 2, draw: true });
  assert.deepEqual(bank.expected, [4]);
  assert.match(bank.source, /random\(3\.\.3\)/);
  const stops = program({ form: 'stops', value: 4, offset: 2 });
  assert.deepEqual(stops.expected, [4, 4]);
  assert.equal(stops.stops, 2);
  assert.deepEqual(stops.opposite.expected, stops.expected);
  const assigned = { form: 'assigned', value: 7, k: 12, draw: true };
  assert.deepEqual(program(assigned).expected, [7]);
  assert.deepEqual(program({ ...assigned, sum: true }).expected, [31]);
});

test('alignment keeps the sign of a half tick and direct loads keep eight digits', () => {
  const at = { form: 'alignment', places: 7, gap: 5 };
  assert.deepEqual(program(at).expected, [1e-6, 1e-6, 0, 0]);
  assert.deepEqual(program({ ...at, reverse: true }).expected, [0, 0, 1, 1]);
  assert.deepEqual(program({ ...at, gap: 1 }).expected, [0, 0, 1, 1]);
  const literal = program({ form: 'preload', digits: 12345678, zeros: 2, negative: true });
  assert.deepEqual(literal.expected, [-0.0012345678]);
  assert.deepEqual(literal.expected, literal.opposite.expected);
  assert.match(literal.opposite.source, /expected_mode_only/);
  for (const value of ['0.12345678', '1.2345678E-1', '12345678E-8', '-0.00000001',
    '0.00012345678', '12345678E-7', '001.2345678', '1E+21', '-1.23e+45']) {
    const steps = [{ opcode: 0x60 }, { opcode: 0x50 }];
    const [screen] = execute({ steps, preloads: [{ register: '0', value }] }, 1);
    assert.ok(matchesDisplay(screen, Number(value)), value + ' displayed ' + screen);
  }
});

test('exact fractions include the scientific notation used below one', () => {
  assert.ok(matchesDisplay('-1,25     -01', -0.125));
  assert.ok(matchesDisplay('9,9999998-01', 0.99999998));
  assert.ok(matchesDisplay('1,2345678 12', 1234567800000));
  assert.ok(!matchesDisplay('9,9999998-01', 1));
  assert.ok(matchesDisplay('5,       -01', 0.5));
  assert.ok(matchesDisplay('-0,', 0));
  assert.ok(!matchesDisplay('1,2499999', 1.25));
  assert.ok(!matchesDisplay('ЕГГОГ', 0));
});

test('size comparisons use the same source and each mode independently', () => {
  const report = { source: 'test', normal: { status: 'pass', cells: 4 },
    noSearch: { status: 'pass', cells: 5 } };
  const baseline = recordSizes(report);
  report.normal.cells = 5;
  report.noSearch.cells = 4;
  recordSizes(report, baseline);
  assert.equal(report.normal.status, 'growth');
  assert.equal(report.normal.previousCells, 4);
  assert.equal(report.noSearch.status, 'pass');
  assert.throws(() => recordSizes({ ...report, source: 'changed' }, baseline), /source/);
  const keyed = { ...report, inputs: [0, 3] };
  const withInputs = recordSizes(keyed);
  assert.deepEqual(withInputs.inputs, [0, 3]);
  assert.throws(() => recordSizes(keyed, baseline), /inputs/);
  assert.throws(() => recordSizes({ ...keyed, inputs: [3, 0] }, withInputs), /inputs/);
});

test('for retains the index at break and steps on continue', () => {
  const loop = { form: 'loop', n: 0, start: 3, end: 0, step: -1, skip: 2, stop: 1 };
  assert.deepEqual(program(loop).expected, [3, 1]);
  assert.deepEqual(program({ ...loop, stop: 2 }).expected, [4, -1]);
  assert.deepEqual(program({ ...loop, step: 1 }).expected, [0, 3]);
});

test('shrinking removes operations without producing zero divisors', () => {
  const expr = ['div', ['+', 'tick()', ['||', 'a', 1]], 3];
  const options = [...reductions(expr)];
  assert.ok(options.some(item => item === 0));
  for (const candidate of options) {
    if (!Array.isArray(candidate)) continue;
    assert.ok(candidate.flat(Infinity).length < expr.flat(Infinity).length);
    if (candidate[0] === 'div') assert.equal(candidate[2], 3);
  }
});

test('shrinking keeps the effects of short circuits and the failure in each mode', () => {
  const source = generate(61, 203);
  const wrong = { status: 'mismatch', screen: 1, actual: ['8,', '5,'] };
  const report = { ...program(source), normal: wrong, noSearch: wrong };
  const extraCall = program({ ...source, expr: ['+', 'tick()', 'tick()'] });
  assert.equal(report.ticks, 1);
  assert.equal(extraCall.ticks, 2);
  assert.ok(sameFailure(report, { ...report, ...program({ ...source, expr: 'tick()' }) }));
  assert.ok(!sameFailure(report, { ...report, ...extraCall }));
  assert.ok(!sameFailure(report, { ...report, normal: { ...wrong, actual: ['8,', '6,'] } }));
  assert.ok(!sameFailure(report, { ...report, normal: { ...wrong, companion: true } }));
  assert.ok(!sameFailure(report, { ...report, noSearch: { status: 'pass' } }));
  const rejection = message => ({ ...report, normal: { status: 'compile', message } });
  assert.ok(!sameFailure(rejection('unknown label'), rejection('unknown register')));
  const stalled = { ...report, normal: { status: 'execution', message: 'Frame limit reached' } };
  assert.ok(sameFailure(stalled, { ...stalled, ...program({ ...source, expr: 'tick()' }) }));
  assert.ok(!sameFailure(stalled, { ...stalled, normal: { status: 'execution', message: 'load' } }));
});

test('a successful compiler response must fit the requested cell limit', () => {
  const compiled = {
    steps: [{ opcode: 1, hex: '01' }, { opcode: 0x50, hex: '50' }],
    preloads: [],
  };
  const report = compare(compiled, [1], 1);
  assert.equal(report.status, 'overrun');
  assert.equal(report.cells, 2);
  assert.equal(report.limit, 1);
  assert.equal(compare(compiled, [1], 2).status, 'pass');
  assert.equal(compare(compiled, [2], 2).screen, 1);
  const lost = compare({ ...compiled, steps: compiled.steps.slice(0, 1) }, [1], 2);
  assert.equal(lost.status, 'execution');
  assert.match(lost.message, /stop/);
});

test('ROM runner loads either the installer or preloads and resumes the same machine', () => {
  const steps = (...bytes) => bytes.map(opcode => ({ opcode }));
  const main = steps(0x60, 0x50, 0x60, 0x01, 0x10, 0x50);
  const preloads = [{ register: '0', value: '3' }];
  const setupProgram = { steps: steps(0x04, 0x40, 0x50) };
  assert.deepEqual(execute({ steps: main, preloads }, 2), ['3,', '4,']);
  assert.deepEqual(execute({ steps: main, preloads, setupProgram }, 2), ['4,', '5,']);
  const reads = steps(0x50, 0x40, 0x50, 0x60, 0x11, 0x50);
  assert.deepEqual(execute({ steps: reads, preloads: [] }, 1, [2, 9]), ['7,']);
  assert.throws(() => execute({ steps: steps(...Array(106).fill(0)), preloads }, 1), /truncated/);
});

test('boundary cases replay draws, raw inputs, setup, rejected exponents and cell limits', () => {
  const cases = new Map();
  for (let i = 19; i < 8000; i += 20) {
    const probe = generate(61020, i, true);
    assert.equal(probe.form, 'boundary');
    cases.set(probe.variant, program(probe));
    for (const smaller of smallerTests(probe)) {
      assert.equal(smaller.variant, probe.variant);
      assert.ok(program(smaller).expected.every(Number.isFinite));
    }
  }
  assert.equal(cases.size, 20);
  assert.deepEqual(cases.get(0).expected, [4, 6, 9, 1, 8, 9, 4]);
  assert.equal(cases.get(4).draws, 1);
  assert.equal(cases.get(13).setupDraws, 2);
  assert.match(cases.get(11).rejection.source, /E-1\d\d/);
  assert.match(cases.get(15).source, /takes T = .*Z = .*Y = .*X = n - /);
  assert.equal(cases.get(16).source.match(/done:/g).length, 2);
  assert.match(cases.get(17).source, /F x\^\{2\}/);
  const replace = cases.get(18), sum = cases.get(19);
  assert.equal(replace.maxCells, 3);
  assert.equal(replace.expected[0], replace.inputs[1]);
  assert.equal(sum.maxCells, 6);
  assert.equal(sum.expected[0], sum.inputs[0] + sum.inputs[1]);
  assert.deepEqual(sum.replay, [{ inputs: [1, 0], expected: [1] }]);
});

test('interaction cases observe both array slots, stop counts, subsequent draws and size', () => {
  const cases = new Map();
  for (let i = 11; i < 8000; i += 20) {
    const probe = generate(62927, i, true);
    assert.equal(probe.form, 'interaction');
    cases.set(probe.variant, program(probe));
    for (const smaller of smallerTests(probe)) {
      assert.equal(smaller.variant, probe.variant);
      assert.ok(program(smaller).expected.every(Number.isFinite));
    }
  }
  assert.equal(cases.size, 20);
  const fixed = (variant, digit = 0) => program({form: 'interaction', variant, x: 1, y: 7, k: 23, digit});
  assert.deepEqual(fixed(0).expected, [8, 7]);
  assert.deepEqual(fixed(1).expected, [1, 6]);
  assert.deepEqual(fixed(2, 5).expected, [25]);
  for (const i of [3, 4, 5, 6]) assert.equal(cases.get(i).setupDraws, 1);
  assert.deepEqual(fixed(4).expected, [27]);
  assert.deepEqual(fixed(5, 2).expected, [29]);
  assert.deepEqual(fixed(6, 3).expected, [-52]);
  assert.deepEqual(fixed(7).inputs, ['1-']);
  assert.deepEqual(fixed(8).replay[0].expected, [1]);
  assert.equal(cases.get(9).draws, 1);
  assert.match(cases.get(10).source, /line_count/);
  for (const i of [11, 12]) assert.equal(cases.get(i).stops, 2);
  assert.equal(fixed(12).opposite.stops, 3);
  assert.deepEqual(fixed(12).opposite.inputs, [0, 1]);
  assert.deepEqual(fixed(13, 1).expected, [1, 1, 0, 0, 1, 0, 1, 1]);
  assert.deepEqual(fixed(13, 2).expected, [0, 0, 1, 1, 0, 1, 0, 0]);
  assert.deepEqual(fixed(13, 3).expected, [1, 1, 2, 2, 1, 2, 1, 1]);
  assert.deepEqual(fixed(13).expected, [0, 0, 1, 1, 0, 1, 0, 0]);
  assert.deepEqual(fixed(14).expected, [710]);
  assert.match(fixed(15).rejection.source, /0\.0{99}1\)/);
  assert.deepEqual([16, 17, 18, 19].map(i => cases.get(i).maxCells), [8, 5, 12, 9]);
  assert.deepEqual([16, 17, 18, 19].map(i => cases.get(i).replay[1].expected[0]), [0, 13, 1, 0]);
});

test('composition probes replay input, board origins, draw sequences and cell budgets', () => {
  const variants = new Set();
  for (let i = 12; i < 10000; i += 20) {
    const probe = generate(261259, i, true);
    if (probe.form !== 'composition') continue;
    variants.add(probe.variant);
    const generated = program(probe);
    assert.deepEqual(generated, program(generate(261259, i, true)));
    assert.ok(generated.expected.every(Number.isFinite));
    for (const reduced of smallerTests(probe))
      assert.ok(program(reduced).expected.every(Number.isFinite));
  }
  assert.equal(variants.size, 20);
  const fixed = (variant, digit = 0, x = 1, y = 1) =>
    program({form: 'composition', variant, x, y, k: 42, digit});
  assert.deepEqual(fixed(1, 2).expected, [2, 42]);
  assert.deepEqual(fixed(3, 1).replay, [{inputs: [43], expected: [0]}]);
  assert.deepEqual(fixed(4, 1, 2).inputs, ['2-']);
  assert.deepEqual(fixed(5).expected, [10]);
  assert.deepEqual(fixed(5).opposite.expected, [13]);
  assert.deepEqual(fixed(6, 0, 2, 2).expected, [12]);
  assert.match(fixed(8, 0, 5, 6).source, /m \+= 54\nm \+= 55/);
  assert.deepEqual(fixed(9, 1, 3, 5).expected, [46]);
  assert.deepEqual(fixed(11).expected, [1]);
  assert.deepEqual(fixed(12).expected.slice(0, 6), [2, 2, 1, 1, 2, 1]);
  assert.deepEqual(fixed(13).expected.slice(0, 6), [1, 1, 0, 0, 1, 0]);
  assert.deepEqual(fixed(14).expected.slice(0, 6), [2, 3, 4, 0, 4, 4]);
  for (const variant of [5, 6, 12, 13, 14]) assert.equal(fixed(variant).draws, 1);
  assert.deepEqual([15, 16, 17, 18, 19].map(i => fixed(i).maxCells), [5, 8, 2, 14, 2]);
});

test('preservation probes keep inputs, pending operands, setup and roll sequences observable', () => {
  const variants = new Set();
  for (let i = 12; i < 10000; i += 20) {
    const probe = generate(26122761, i, true);
    if (probe.form !== 'preservation') continue;
    variants.add(probe.variant);
    const generated = program(probe);
    assert.deepEqual(generated, program(generate(26122761, i, true)));
    if (generated.opposite) assert.deepEqual(generated.expected, generated.opposite.expected);
    for (const reduced of smallerTests(probe))
      assert.ok(program(reduced).expected.every(Number.isFinite));
  }
  assert.equal(variants.size, 20);
  const fixed = (variant, digit = 0) =>
    program({form: 'preservation', variant, x: 7, y: 2, k: 42, digit});
  assert.deepEqual(fixed(0).expected, [49]);
  assert.deepEqual(fixed(1).expected, [0, 7]);
  assert.deepEqual(fixed(2).expected, [0, 42]);
  assert.deepEqual(fixed(3).expected, [15]);
  assert.deepEqual(fixed(4, 2).expected, [-8]);
  assert.deepEqual(fixed(5, 1).replay, [{inputs: [2, 1], expected: [3]}]);
  assert.deepEqual(fixed(6).expected, [11]);
  assert.equal(fixed(7).setupDraws, 1);
  assert.equal(fixed(7).opposite.draws, 1);
  assert.deepEqual(fixed(8, 1).expected.slice(0, 8), [0, 4, 0, 6, 1, 9, 1, 1]);
  assert.deepEqual(fixed(9).expected, [1]);
  assert.deepEqual(fixed(10, 7).expected, [41]);
  assert.deepEqual(fixed(11).expected, [33.9]);
  assert.deepEqual(fixed(12).expected, [8.14]);
  assert.match(fixed(13, 1).source, /neighbor_count/);
  assert.match(fixed(13).source, /line_count/);
  assert.deepEqual(fixed(14).expected, [7044]);
  assert.deepEqual([15, 16, 17, 18, 19].map(i => fixed(i).maxCells), [12, 8, 10, 2, 13]);
});
