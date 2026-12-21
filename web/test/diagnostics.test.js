import assert from 'node:assert/strict';
import test from 'node:test';
import {
  DiagnosticsRecorder,
  RECORDING_LIMIT_EVENTS,
  RECORDING_LIMIT_MS,
  controllerLinkUp,
  staleReason,
  steamLevelState,
  tankReading,
  touchSince,
  touchUndelivered,
} from '../src/utils/diagnostics.js';

function fakeClock(start = Date.UTC(2026, 11, 7, 10, 0, 0)) {
  let now = start;
  const clock = () => now;
  clock.advance = ms => {
    now += ms;
    return now;
  };
  return clock;
}

function fakeTimer() {
  const pending = new Map();
  let next = 1;
  return {
    pending,
    set(callback, ms) {
      pending.set(next, { callback, ms });
      return next++;
    },
    clear(id) {
      pending.delete(id);
    },
    fire() {
      const due = [...pending.values()];
      pending.clear();
      due.forEach(({ callback }) => callback());
    },
  };
}

const frame = (clock, patch = {}) => ({
  connected: true,
  status: {
    timestamp: new Date(clock()),
    controllerLink: 'ble',
    system: { state: 'ready', message: '', code: 0 },
    mode: 0,
    currentTemperature: 93.04,
    targetTemperature: 93,
    currentPressure: 0.0123,
    hasSteamLevel: false,
    steamBoilerLow: null,
    ...patch,
  },
});

test('controller link and steam level read from the merged status', () => {
  assert.equal(controllerLinkUp(undefined), null);
  assert.equal(controllerLinkUp({ controllerLink: 'ble', system: { state: 'ready' } }), true);
  assert.equal(controllerLinkUp({ controllerLink: 'none', system: { state: 'ready' } }), false);
  assert.equal(controllerLinkUp({ controllerLink: 'ble', system: { state: 'waiting' } }), false);
  assert.equal(steamLevelState({ hasSteamLevel: false }), 'none');
  assert.equal(steamLevelState({ hasSteamLevel: true, steamBoilerLow: null }), 'unknown');
  assert.equal(steamLevelState({ hasSteamLevel: true, steamBoilerLow: true }), 'low');
  assert.equal(steamLevelState({ hasSteamLevel: true, steamBoilerLow: false }), 'ok');
});

test('stale readings name the broken link, the browser one first', () => {
  const clock = fakeClock();
  const state = frame(clock);
  assert.equal(staleReason(state, clock()), null);
  assert.equal(staleReason({ ...state, connected: false }, clock()), 'browser');
  assert.equal(staleReason(state, clock() + 3500), 'status');
  assert.equal(
    staleReason(frame(clock, { controllerLink: 'none', system: { state: 'waiting' } }), clock()),
    'controller',
  );
});

test('button edges are recorded with both timestamps; the steam level line is not a button', () => {
  const clock = fakeClock();
  const recorder = new DiagnosticsRecorder(clock);
  recorder.button({ i: 0, p: true, ms: 1 }); // ignored until recording starts
  recorder.start(frame(clock));
  clock.advance(250);
  recorder.button({ tp: 'evt:button', i: 0, p: true, ms: 12000 });
  clock.advance(400);
  recorder.button({ tp: 'evt:button', i: 0, p: false, ms: 12400 });
  recorder.button({ tp: 'evt:button', i: 1, p: true, ms: 13000 });
  recorder.button({ tp: 'evt:button', i: 1, p: false, ms: 13600 });
  recorder.button({ tp: 'evt:button', i: 3, p: true, ms: 14000 });
  const buttons = recorder.events.filter(event => event.type === 'button');
  assert.deepEqual(
    buttons.map(({ button, state, displayMs, ms }) => [button, state, displayMs, ms]),
    [
      ['brew', 'pressed', 12000, 250],
      ['brew', 'released', 12400, 650],
      ['steam', 'pressed', 13000, 650],
      ['steam', 'released', 13600, 650],
    ],
  );
  assert.equal(buttons[0].t, '2026-12-07T10:00:00.250Z');
});

test('browser and controller link losses are recorded as different events', () => {
  const clock = fakeClock();
  const recorder = new DiagnosticsRecorder(clock);
  recorder.start(frame(clock));
  clock.advance(1000);
  recorder.observe(frame(clock, { controllerLink: 'none' }));
  clock.advance(500);
  recorder.observe(frame(clock, { controllerLink: 'none', system: { state: 'waiting' } }));
  clock.advance(6000);
  recorder.observe(frame(clock, { system: { state: 'waiting' } }));
  clock.advance(500);
  recorder.observe(frame(clock));
  clock.advance(1000);
  const last = frame(clock);
  recorder.observe({ ...last, connected: false });
  // While the browser is cut off, a frozen status must not look like a controller change.
  clock.advance(1000);
  recorder.observe({ ...frame(clock, { controllerLink: 'none' }), connected: false });
  clock.advance(1000);
  recorder.observe(frame(clock));
  const links = recorder.events
    .filter(event => event.type.endsWith('-link'))
    .map(event => [event.type, event.state, event.ms]);
  assert.deepEqual(links, [
    ['controller-link', 'lost', 1000],
    ['controller-link', 'restored', 8000],
    ['browser-link', 'lost', 9000],
    ['browser-link', 'restored', 11000],
  ]);
});

test('readings are sampled about once a second and flagged while out of date', () => {
  const clock = fakeClock();
  const recorder = new DiagnosticsRecorder(clock);
  recorder.start(frame(clock));
  for (let i = 0; i < 6; i++) {
    clock.advance(500);
    recorder.observe(frame(clock, i >= 4 ? { controllerLink: 'none' } : {}));
  }
  assert.equal(recorder.samples.length, 3);
  assert.deepEqual(
    recorder.samples.map(sample => [sample.temperature, sample.pressure, sample.stale]),
    [
      [93.04, 0.012, false],
      [93.04, 0.012, false],
      [93.04, 0.012, true],
    ],
  );
  assert.equal(recorder.samples[2].staleReason, 'controller');
});

test('the export holds the same events and only diagnostic fields', () => {
  const clock = fakeClock();
  const recorder = new DiagnosticsRecorder(clock);
  recorder.start(frame(clock));
  clock.advance(100);
  recorder.button({ i: 1, p: true, ms: 5 });
  clock.advance(100);
  recorder.stop();
  const exported = recorder.toExport({
    tp: 'res:diagnostics',
    rid: 'abc',
    displayVersion: 'v1.10.0-gm',
    displayProtocol: 16,
    controllerVersion: 'v1.10.0',
    controllerProtocol: 16,
    board: 'GaggiMate Pro Rev 1.1',
    uptimeMs: 1234,
  });
  assert.deepEqual(Object.keys(exported), [
    'format',
    'formatVersion',
    'exportedAt',
    'device',
    'recording',
    'events',
    'samples',
  ]);
  assert.deepEqual(exported.device, {
    displayVersion: 'v1.10.0-gm',
    displayProtocol: 16,
    controllerVersion: 'v1.10.0',
    controllerProtocol: 16,
    board: 'GaggiMate Pro Rev 1.1',
    boardId: null,
    boardIdSource: 'not reported by the controller; read it from the controller USB log',
    expectedBoardId: 4,
  });
  assert.equal(exported.events, recorder.events);
  assert.deepEqual(
    exported.events.map(event => event.type),
    ['recording', 'button', 'recording'],
  );
  assert.equal(exported.recording.stopReason, 'user');
  assert.equal(JSON.parse(JSON.stringify(exported)).events[1].t, '2026-12-07T10:00:00.100Z');
});

test('recording stops by itself at the event limit', () => {
  const clock = fakeClock();
  const recorder = new DiagnosticsRecorder(clock);
  recorder.start(frame(clock));
  for (let i = 0; i < RECORDING_LIMIT_EVENTS + 10; i++) recorder.button({ i: i % 2, p: true });
  assert.equal(recorder.recording, false);
  assert.equal(recorder.stopReason, 'event-limit');
  assert.equal(recorder.events.length, RECORDING_LIMIT_EVENTS + 1);
});

test('the time limit stops a recording while no telemetry arrives', () => {
  const clock = fakeClock();
  const timer = fakeTimer();
  const recorder = new DiagnosticsRecorder(clock, timer);
  recorder.start(frame(clock));
  assert.deepEqual(
    [...timer.pending.values()].map(entry => entry.ms),
    [RECORDING_LIMIT_MS],
  );
  clock.advance(1000);
  recorder.observe({ ...frame(clock), connected: false }); // the browser loses the display for good
  clock.advance(RECORDING_LIMIT_MS + 30000); // nothing arrives any more
  timer.fire();
  assert.equal(recorder.recording, false);
  assert.equal(recorder.stopReason, 'time-limit');
  assert.equal(recorder.stoppedAt - recorder.startedAt, RECORDING_LIMIT_MS);
  assert.deepEqual(recorder.events.at(-1), {
    t: '2026-12-07T10:10:00.000Z',
    ms: RECORDING_LIMIT_MS,
    type: 'recording',
    state: 'stopped',
    reason: 'time-limit',
  });
});

test('a late timer does not let entries past the time limit in', () => {
  const clock = fakeClock();
  const timer = fakeTimer();
  const recorder = new DiagnosticsRecorder(clock, timer);
  recorder.start(frame(clock));
  clock.advance(RECORDING_LIMIT_MS + 5000); // the throttled timer has not fired yet
  recorder.button({ i: 0, p: true, ms: 1 });
  recorder.observe(frame(clock));
  assert.equal(recorder.recording, false);
  assert.deepEqual(
    recorder.events.map(event => [event.type, event.state, event.ms]),
    [
      ['recording', 'started', 0],
      ['recording', 'stopped', RECORDING_LIMIT_MS],
    ],
  );
  assert.equal(recorder.samples.length, 0);
  assert.equal(timer.pending.size, 0);
  timer.fire(); // nothing left to stop
  assert.equal(recorder.events.length, 2);
});

test('stopping or clearing cancels the time limit', () => {
  const clock = fakeClock();
  const timer = fakeTimer();
  const recorder = new DiagnosticsRecorder(clock, timer);
  recorder.start(frame(clock));
  recorder.stop();
  assert.equal(timer.pending.size, 0);
  recorder.start(frame(clock));
  recorder.clear();
  assert.equal(timer.pending.size, 0);
  assert.equal(recorder.recording, false);
});

test('tank uses the age of the ToF sample, including when telemetry keeps repeating it', () => {
  const clock = fakeClock();
  const measured = clock();
  const state = (patch = {}) => ({
    ...frame(clock, {
      tofDistance: 127,
      tofMeasuredAt: measured,
      waterLevelPercent: 46,
      albaWaterLevelAvailable: true,
      ...patch,
    }),
    capabilities: { tof: true },
  });
  const read = patch => tankReading(state(patch), clock());
  assert.deepEqual(read(), { distanceMm: 127, percent: 46, ageMs: 0, quality: 'ok' });
  assert.equal(read({ waterLevelPercent: 0 }).percent, 0);
  assert.equal(read({ albaWaterLevelAvailable: false }).percent, null);
  assert.equal(read({ tofMeasuredAt: null }).distanceMm, null);
  assert.equal(read({ tofMeasuredAt: undefined }).quality, 'unknown');
  assert.equal(read({ tofDistance: 0, waterLevelPercent: 100 }).quality, 'missing');
  assert.equal(read({ controllerLink: 'none' }).quality, 'stale');
  const recorder = new DiagnosticsRecorder(clock);
  recorder.start(state());
  clock.advance(1000);
  recorder.observe(state({ tofDistance: 8182, waterLevelPercent: 0 }));
  assert.deepEqual(recorder.toExport(null).samples[0].tank, {
    distanceMm: 8182,
    percent: null,
    ageMs: 1000,
    quality: 'range',
  });
  clock.advance(14000);
  assert.equal(read().quality, 'stale');
  assert.equal(read().percent, null);
  assert.equal(read({ tofMeasuredAt: clock() }).percent, 46);
  recorder.stop();
});

test('touch counters count from the baseline and restart with the display', () => {
  const base = { contacts: 10, presses: 9, shortTaps: 2, uiPollMaxMs: 80 };
  const now = { contacts: 110, presses: 109, shortTaps: 30, uiPollMaxMs: 120 };
  const since = touchSince(now, base);
  assert.equal(since.contacts, 100);
  assert.equal(since.presses, 100);
  assert.equal(since.shortTaps, 28);
  assert.equal(since.uiPollMaxMs, 120, 'maxima are shown as reported');
  assert.equal(touchUndelivered(since), 0);
  const rebooted = touchSince({ contacts: 3, presses: 2 }, base);
  assert.equal(rebooted.contacts, 3);
  assert.equal(touchUndelivered(rebooted), 1);
  assert.equal(touchSince(undefined, base), null);
  assert.deepEqual(touchSince(now, null), now);
});
