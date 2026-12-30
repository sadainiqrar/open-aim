const test = require('node:test');
const assert = require('node:assert/strict');
const { KEY, readPing } = require('../app/net-ping.cjs');

test('Simulated ping is clamped and defaults to 0', () => {
  assert.equal(readPing({}), 0);
  assert.equal(readPing({ [KEY]: '60' }), 60);
  assert.equal(readPing({ [KEY]: '900' }), 150);
  assert.equal(readPing({ [KEY]: '-4' }), 0);
  assert.equal(readPing({ [KEY]: 'fast' }), 0);
  assert.equal(readPing(null), 0);
});
