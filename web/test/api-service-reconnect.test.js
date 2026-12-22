import assert from 'node:assert/strict';
import { registerHooks } from 'node:module';
import test, { beforeEach, mock } from 'node:test';

// ApiService's Vite-only imports (?raw assets, import.meta.env, Lingui macros) are stubbed for plain Node.
const stubs = {
  '/utils/warnings.js': 'export const parseWarningStates = () => ({});',
  '/app/platform.js': "export const isApp = false; export const nativePlatform = () => 'web';",
  '/app/machines.js': 'export const machineSocketUrl = () => null;',
};
registerHooks({
  resolve(specifier, context, next) {
    const stub = Object.keys(stubs).find(suffix => specifier.endsWith(suffix));
    if (stub)
      return { url: `data:text/javascript,${encodeURIComponent(stubs[stub])}`, shortCircuit: true };
    return next(specifier, context);
  },
});

class FakeWebSocket {
  static OPEN = 1;
  static instances = [];
  listeners = {};
  readyState = 0;
  constructor(url) {
    this.url = url;
    FakeWebSocket.instances.push(this);
  }
  addEventListener(type, listener) {
    (this.listeners[type] ??= []).push(listener);
  }
  // Like the browser, close() only queues the close event; the test delivers it with fire().
  close() {
    this.readyState = 3;
  }
  fire(type, event = {}) {
    if (type === 'open') this.readyState = FakeWebSocket.OPEN;
    for (const listener of this.listeners[type] ?? []) listener(event);
  }
}
globalThis.WebSocket = FakeWebSocket;
globalThis.window = { location: { protocol: 'http:', host: 'localhost' } };

const { default: ApiService, createMachineState } = await import('../src/services/ApiService.js');

let api;
beforeEach(() => {
  mock.timers.reset();
  mock.timers.enable({ apis: ['setTimeout'] });
  mock.method(console, 'log', () => {});
  FakeWebSocket.instances = [];
  api = new ApiService({ socketUrl: 'ws://machine/ws', state: createMachineState() });
});

const sockets = () => FakeWebSocket.instances;
const connected = () => api.state.value.connected;

test('a close queued before a background suspend does not start a reconnect loop on resume', () => {
  api.connect();
  sockets()[0].fire('open');
  api.close();
  assert.equal(connected(), false);

  api.reopen();
  sockets()[1].fire('open');
  sockets()[0].fire('close');

  assert.equal(connected(), true);
  mock.timers.tick(60_000);
  assert.equal(sockets().length, 2, 'no further sockets were opened');
});

test('a replaced socket closing late leaves the new connection alone', () => {
  api.connect();
  sockets()[0].fire('open');
  api.connect();
  sockets()[1].fire('open');
  sockets()[0].fire('close');

  assert.equal(connected(), true);
  mock.timers.tick(60_000);
  assert.equal(sockets().length, 2);
});

test('stale messages and errors from a replaced socket are ignored', () => {
  api.connect();
  api.connect();
  sockets()[1].fire('open');
  sockets()[0].fire('error');
  assert.equal(sockets()[1].readyState, FakeWebSocket.OPEN, 'the current socket was not closed');
});

test('losing the current connection still reconnects with backoff', () => {
  api.connect();
  sockets()[0].fire('open');
  sockets()[0].fire('close');
  assert.equal(connected(), false);

  mock.timers.tick(999);
  assert.equal(sockets().length, 1);
  mock.timers.tick(1);
  assert.equal(sockets().length, 2);

  sockets()[1].fire('close');
  mock.timers.tick(1_999);
  assert.equal(sockets().length, 2, 'second attempt waits 2 s');
  mock.timers.tick(1);
  assert.equal(sockets().length, 3);
});

test('close() marks the machine disconnected and schedules nothing', () => {
  api.connect();
  sockets()[0].fire('open');
  api.close();
  sockets()[0].fire('close');

  assert.equal(connected(), false);
  mock.timers.tick(60_000);
  assert.equal(sockets().length, 1);
});

test('only ToF telemetry refreshes the tank timestamp, even at a constant distance', () => {
  mock.timers.reset();
  mock.timers.enable({ apis: ['Date'], now: 30000 });
  const status = () => api.state.value.status;
  api._onStatus({ tof: 127, tofa: 1000, wl: 46 });
  assert.equal(status().tofMeasuredAt, 29000);
  assert.equal(status().waterLevelPercent, 46);
  mock.timers.tick(1000);
  api._onStatus({ tofc: true });
  assert.equal(status().tofMeasuredAt, 29000);
  api._onStatus({ tof: 127, tofa: 0 });
  assert.equal(status().tofMeasuredAt, 31000);
  api._onStatus({ tof: 127, tofa: -1 });
  assert.equal(status().tofMeasuredAt, null);
  api._onStatus({ tof: 127 });
  assert.equal(status().tofMeasuredAt, undefined);
});

test('standalone restart permission and received ping gaps survive partial status frames', () => {
  const status = () => api.state.value.status;
  assert.equal(status().restartAllowed, undefined);
  api._onStatus({ m: 0, restartAllowed: true, maxPingGapMs: 980 });
  api._onStatus({ lnk: 'local', ct: 24 });
  assert.equal(status().restartAllowed, true);
  assert.equal(status().maxPingGapMs, 980);
  api._onStatus({ m: 1, restartAllowed: false, maxPingGapMs: 3010 });
  assert.equal(status().restartAllowed, false);
  assert.equal(status().maxPingGapMs, 3010);
});

test('the reason for switched-off outputs stays until the device clears it', () => {
  const status = () => api.state.value.status;
  api._onStatus({ cs: { r: 'board', id: 7, mv: 812 } });
  api._onStatus({ ct: 24 });
  assert.equal(status().outputStop.reason, 'board');
  assert.equal(status().outputStop.boardId, 7);
  assert.equal(status().outputStop.millivolts, 812);
  api._onStatus({ cs: { r: 'stall', ms: 5010 } });
  assert.equal(status().outputStop.silentMs, 5010);
  api._onStatus({ cs: null });
  assert.equal(status().outputStop, null);
});

test('a request refused during a process fails instead of looking like a save', async () => {
  const { deviceBusyAt } = await import('../src/utils/deviceBusy.js');
  deviceBusyAt.value = 0;
  const sent = [];
  api.connect();
  sockets()[0].send = data => sent.push(JSON.parse(data));
  sockets()[0].fire('open');
  const answer = extra => {
    const { tp, rid } = sent.at(-1);
    const data = JSON.stringify({ tp: tp.replace('req:', 'res:'), rid, ...extra });
    sockets()[0].fire('message', { data });
  };
  const refused = api.request({ tp: 'req:history:notes:save', id: 1 });
  answer({ error: 'compact_busy' });
  await assert.rejects(refused, /compact_busy/);
  assert.ok(deviceBusyAt.value > 0);
  // Other errors keep reaching the caller as an answer.
  const other = api.request({ tp: 'req:profiles:save' });
  answer({ error: 'Invalid profile' });
  assert.equal((await other).error, 'Invalid profile');
});
