'use strict';

const { test } = require('node:test');
const assert = require('node:assert/strict');
const { generate, program, execute, reductions, sameFailure, compare } = require('./mkpro-fuzz.cjs');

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
  assert.ok(!sameFailure(report, { ...report, noSearch: { status: 'pass' } }));
  const rejection = message => ({ ...report, normal: { status: 'compile', message } });
  assert.ok(!sameFailure(rejection('unknown label'), rejection('unknown register')));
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
});

test('ROM runner loads either the installer or preloads and resumes the same machine', () => {
  const steps = (...bytes) => bytes.map(opcode => ({ opcode }));
  const main = steps(0x60, 0x50, 0x60, 0x01, 0x10, 0x50);
  const preloads = [{ register: '0', value: '3' }];
  const setupProgram = { steps: steps(0x04, 0x40, 0x50) };
  assert.deepEqual(execute({ steps: main, preloads }, 2), ['3,', '4,']);
  assert.deepEqual(execute({ steps: main, preloads, setupProgram }, 2), ['4,', '5,']);
  assert.throws(() => execute({ steps: steps(...Array(106).fill(0)), preloads }, 1), /truncated/);
});
