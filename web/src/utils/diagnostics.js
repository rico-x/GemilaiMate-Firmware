// Settings → Diagnostics: a short, timestamped record of what the display reports, for bench checks
// before a board goes into a machine. Read-only: nothing here sends a command to the machine.

export const BUTTON_NAMES = ['brew', 'steam', 'third'];
export const STALE_AFTER_MS = 3000;
export const SAMPLE_PERIOD_MS = 1000;
export const RECORDING_LIMIT_MS = 10 * 60 * 1000;
export const RECORDING_LIMIT_EVENTS = 2000;

// autodetectValue of the official controller's board configurations (ControllerConfig.h, v1.10.0).
// The controller reports only the name, so this is what the name implies, not a measured ID.
export const EXPECTED_BOARD_IDS = {
  'GaggiMate Standard Rev 1.x': 0,
  'GaggiMate Standard Rev 2.x': 1,
  'GaggiMate Pro Rev 1.0': 2,
  'GaggiMate Pro Lego Build': 3,
  'GaggiMate Pro Rev 1.1': 4,
  'GaggiMate Max Rev 1.x': 5,
  'GaggiMate Standard Rev 3.x': 6,
};

// Touch counters the display reports since boot (GUITION only). Averages and maxima are not counters.
export const TOUCH_COUNTERS = [
  'interrupts',
  'reads',
  'i2cErrors',
  'recovered',
  'failedReads',
  'contacts',
  'polledContacts',
  'shortTaps',
  'missed',
  'uiPolls',
  'presses',
  'releases',
  'cancels',
  'blocked',
];

// The counters since a baseline the user took, e.g. before tapping one button 100 times. null without a report;
// a display that restarted since the baseline counts from zero again.
export function touchSince(touch, base) {
  if (!touch) return null;
  const result = { ...touch };
  if (!base) return result;
  const restarted = TOUCH_COUNTERS.some(key => (touch[key] ?? 0) < (base[key] ?? 0));
  if (restarted) return result;
  for (const key of TOUCH_COUNTERS) result[key] = (touch[key] ?? 0) - (base[key] ?? 0);
  return result;
}

// Contacts the panel saw that never reached the UI as a press: held back by the guard, wake touches on a dark
// screen, or lost. With the screen lit, a tap test should show 0.
export function touchUndelivered(touch) {
  return touch ? Math.max(0, touch.contacts - touch.presses) : 0;
}

// null until the display has reported its state; the display keeps the last readings while the link is down.
export function controllerLinkUp(status) {
  if (!status?.system) return null;
  return status.controllerLink !== 'none' && !['starting', 'waiting'].includes(status.system.state);
}

export function steamLevelState(status) {
  if (!status?.hasSteamLevel) return 'none';
  if (status.steamBoilerLow === null || status.steamBoilerLow === undefined) return 'unknown';
  return status.steamBoilerLow ? 'low' : 'ok';
}

// Why the readings on screen may not be current; the browser link is checked first.
export function staleReason({ connected, status }, now) {
  if (!connected) return 'browser';
  const at = status?.timestamp ? new Date(status.timestamp).getTime() : 0;
  if (!at || now - at > STALE_AFTER_MS) return 'status';
  if (controllerLinkUp(status) === false) return 'controller';
  return null;
}

// Only for tank diagnostics. The controller sends a filtered range every 5 s.
// Match the display's 15 s timeout. Reject implausible tank distances (including
// the ~8 m no-target values) without changing the machine's control logic.
export function tankReading(state, now) {
  const { tofDistance, tofMeasuredAt, waterLevelPercent, albaWaterLevelAvailable } = state.status;
  const ageMs = Number.isFinite(tofMeasuredAt) ? Math.max(0, now - tofMeasuredAt) : null;
  const distanceMm = Number.isFinite(tofDistance) && tofMeasuredAt !== null ? tofDistance : null;
  let quality = 'ok';
  if (!distanceMm) quality = 'missing';
  else if (staleReason(state, now) || ageMs >= 15000) quality = 'stale';
  else if (distanceMm < 0 || distanceMm > 2000) quality = 'range';
  else if (ageMs === null) quality = 'unknown'; // older display firmware
  const percent =
    quality === 'ok' &&
    albaWaterLevelAvailable &&
    Number.isFinite(waterLevelPercent) &&
    waterLevelPercent >= 0 &&
    waterLevelPercent <= 100
      ? waterLevelPercent
      : null;
  return { distanceMm, percent, ageMs, quality };
}

const round = (value, digits) =>
  Number.isFinite(value) ? Number(value.toFixed(digits)) : (value ?? null);

const timers = {
  set: (callback, ms) => {
    const id = setTimeout(callback, ms);
    id?.unref?.(); // Node only: a pending limit must not keep the test runner alive
    return id;
  },
  clear: id => clearTimeout(id),
};

export class DiagnosticsRecorder {
  // `timer` schedules the time limit; it does not depend on telemetry, which stops when a link is lost.
  constructor(clock = () => Date.now(), timer = timers) {
    this.clock = clock;
    this.timer = timer;
    this.deadline = null;
    this.events = [];
    this.samples = [];
    this.startedAt = null;
    this.stoppedAt = null;
    this.stopReason = null;
    this.recording = false;
    this.last = null;
    this.lastSampleAt = 0;
    this.listeners = new Set();
  }

  subscribe(listener) {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  notify() {
    for (const listener of this.listeners) listener();
  }

  entry(type, data = {}, at = this.clock()) {
    return { t: new Date(at).toISOString(), ms: at - this.startedAt, type, ...data };
  }

  // A late timer (background tabs throttle them) must not let later entries in: every entry checks the limit first.
  active() {
    if (this.recording && this.clock() - this.startedAt >= RECORDING_LIMIT_MS) this.expire();
    return this.recording;
  }

  expire() {
    this.stop('time-limit', this.startedAt + RECORDING_LIMIT_MS);
  }

  add(type, data) {
    if (!this.active()) return;
    this.events.push(this.entry(type, data));
    this.checkLimits();
    this.notify();
  }

  checkLimits() {
    if (this.events.length >= RECORDING_LIMIT_EVENTS) this.stop('event-limit');
  }

  // The first entry states the links as they were, so a later loss or restore reads against it.
  start(state) {
    this.events = [];
    this.samples = [];
    this.startedAt = this.clock();
    this.stoppedAt = null;
    this.stopReason = null;
    this.recording = true;
    this.lastSampleAt = 0;
    this.cancelDeadline();
    this.deadline = this.timer.set(() => this.expire(), RECORDING_LIMIT_MS);
    const status = state?.status;
    this.last = this.summary(state);
    this.add('recording', {
      state: 'started',
      browserLink: state?.connected ? 'up' : 'down',
      controllerLink: linkName(controllerLinkUp(status)),
      steamLevel: steamLevelState(status),
      mode: status?.mode ?? null,
    });
  }

  stop(reason = 'user', at = this.clock()) {
    if (!this.recording) return;
    this.cancelDeadline();
    this.events.push(this.entry('recording', { state: 'stopped', reason }, at));
    this.recording = false;
    this.stoppedAt = at;
    this.stopReason = reason;
    this.notify();
  }

  cancelDeadline() {
    if (this.deadline !== null) this.timer.clear(this.deadline);
    this.deadline = null;
  }

  clear() {
    this.cancelDeadline();
    this.recording = false;
    this.events = [];
    this.samples = [];
    this.startedAt = null;
    this.stoppedAt = null;
    this.stopReason = null;
    this.notify();
  }

  summary(state) {
    const status = state?.status;
    return {
      browser: !!state?.connected,
      controller: controllerLinkUp(status),
      steamLevel: steamLevelState(status),
      mode: status?.mode ?? null,
      timestamp: status?.timestamp ? new Date(status.timestamp).getTime() : 0,
    };
  }

  // Called with the machine state on every update: records changes and a reading about once a second.
  observe(state) {
    if (!this.active()) return;
    const now = this.summary(state);
    const before = this.last;
    // While the browser is cut off the display's view is unknown: keep the last fresh frame to compare with.
    const fresh = now.browser && now.timestamp !== before.timestamp;
    this.last = fresh ? now : { ...before, browser: now.browser };
    if (now.browser !== before.browser)
      this.add('browser-link', { state: now.browser ? 'restored' : 'lost' });
    if (fresh) {
      if (
        now.controller !== null &&
        before.controller !== null &&
        now.controller !== before.controller
      )
        this.add('controller-link', {
          state: now.controller ? 'restored' : 'lost',
          link: state.status.controllerLink ?? 'none',
          system: state.status.system?.state ?? null,
        });
      if (now.steamLevel !== before.steamLevel) this.add('steam-level', { state: now.steamLevel });
      if (now.mode !== before.mode && now.mode !== null) this.add('mode', { mode: now.mode });
      if (this.recording && this.clock() - this.lastSampleAt >= SAMPLE_PERIOD_MS) {
        this.lastSampleAt = this.clock();
        const reason = staleReason(state, this.clock());
        const status = state.status;
        this.samples.push(
          this.entry('sample', {
            temperature: round(status.currentTemperature, 2),
            targetTemperature: round(status.targetTemperature, 2),
            pressure: round(status.currentPressure, 3),
            ...(status.albaWaterLevelAvailable ? { tank: tankReading(state, this.clock()) } : {}),
            stale: !!reason,
            ...(reason ? { staleReason: reason } : {}),
          }),
        );
        this.checkLimits();
        this.notify();
      }
    }
  }

  // evt:button from the display: index 0 BREW, 1 STEAM, 2 the third input. The steam level line is not a button.
  button(message) {
    const index = Number(message?.i);
    if (!Number.isInteger(index) || index < 0 || index >= BUTTON_NAMES.length) return;
    this.add('button', {
      button: BUTTON_NAMES[index],
      state: message.p ? 'pressed' : 'released',
      displayMs: Number.isFinite(message.ms) ? message.ms : null,
    });
  }

  // Only diagnostic fields: no settings, network names or addresses.
  toExport(device, exportedAt = this.clock()) {
    const board = device?.board || null;
    return {
      format: 'gemilaimate-diagnostics',
      formatVersion: 1,
      exportedAt: new Date(exportedAt).toISOString(),
      device: {
        displayVersion: device?.displayVersion ?? null,
        displayProtocol: device?.displayProtocol ?? null,
        controllerVersion: device?.controllerVersion || null,
        controllerProtocol: device?.controllerProtocol ?? null,
        board,
        boardId: null,
        boardIdSource: 'not reported by the controller; read it from the controller USB log',
        expectedBoardId: board in EXPECTED_BOARD_IDS ? EXPECTED_BOARD_IDS[board] : null,
      },
      recording: {
        startedAt: this.startedAt ? new Date(this.startedAt).toISOString() : null,
        stoppedAt: this.stoppedAt ? new Date(this.stoppedAt).toISOString() : null,
        stopReason: this.stopReason,
        sampleCount: this.samples.length,
        eventCount: this.events.length,
      },
      events: this.events,
      samples: this.samples,
    };
  }
}

function linkName(up) {
  return up === null ? 'unknown' : up ? 'up' : 'down';
}
