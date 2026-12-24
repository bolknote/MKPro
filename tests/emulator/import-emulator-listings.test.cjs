'use strict';

const { test } = require('node:test');
const assert = require('node:assert/strict');
const { parseProgramTable } = require('../../scripts/import-emulator-listings.cjs');

test('exchange keys survive entity decoding and retain their addresses', () => {
  const table = `<h3>Текст программы</h3><table class="center">
    <tr><th>30</th><td><span class="but">3</span></td>
    <td><span class="but">&lt;-&gt;</span></td><td>&#60;-&#62;</td>
    <td></td><td><span class="but">5</span></td></tr></table>`;
  assert.equal(parseProgramTable(table), '30\t3\n31\t↔\n32\t↔\n34\t5\n');
});
