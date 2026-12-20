import assert from 'node:assert/strict';
import test from 'node:test';
import { uptimeParts } from '../src/utils/systemInfo.js';

const text = parts => parts.map(({ value, unit }) => `${value}${unit}`).join(' ');

test('uptime without a value from the firmware is unknown', () => {
  assert.equal(uptimeParts(undefined), null);
  assert.equal(uptimeParts(null), null);
  assert.equal(uptimeParts('n/a'), null);
});

test('uptime drops leading zero units and always keeps seconds', () => {
  assert.equal(text(uptimeParts(0)), '0s');
  assert.equal(text(uptimeParts(59.9)), '59s');
  assert.equal(text(uptimeParts(61)), '1min 1s');
  assert.equal(text(uptimeParts(3600)), '1h 0min 0s');
  assert.equal(text(uptimeParts(90061)), '1d 1h 1min 1s');
  assert.equal(text(uptimeParts(-5)), '0s');
});
