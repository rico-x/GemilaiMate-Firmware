import { useContext, useEffect, useState } from 'preact/hooks';
import { Trans, useLingui } from '@lingui/react/macro';
import { FontAwesomeIcon } from '@fortawesome/react-fontawesome';
import { faCircleDot } from '@fortawesome/free-solid-svg-icons/faCircleDot';
import { faCircleStop } from '@fortawesome/free-solid-svg-icons/faCircleStop';
import { faDownload } from '@fortawesome/free-solid-svg-icons/faDownload';
import { faTrashCan } from '@fortawesome/free-solid-svg-icons/faTrashCan';
import Section from '../../../components/Card.jsx';
import { ApiServiceContext, machine } from '../../../services/ApiService.js';
import { downloadJson } from '../../../utils/download.js';
import { formatUnit } from '../../../utils/units.js';
import { modeLabel } from '../../../app/machineStatus.js';
import {
  DiagnosticsRecorder,
  EXPECTED_BOARD_IDS,
  RECORDING_LIMIT_EVENTS,
  RECORDING_LIMIT_MS,
  controllerLinkUp,
  staleReason,
  steamLevelState,
  tankReading,
  touchSince,
  touchUndelivered,
} from '../../../utils/diagnostics.js';

// One recording per page load, so it survives a tab switch; leaving this tab stops it.
const recorder = new DiagnosticsRecorder();
const SHOWN_EVENTS = 200;
const TOUCH_REFRESH_MS = 2000;

function Row({ label, children, muted = false }) {
  return (
    <>
      <dt className='opacity-70'>{label}</dt>
      <dd className={muted ? 'opacity-50' : ''}>{children}</dd>
    </>
  );
}

export function DiagnosticsTab() {
  const { t, i18n } = useLingui();
  const api = useContext(ApiServiceContext);
  const state = machine.value;
  const { status, connected, capabilities } = state;
  const [now, setNow] = useState(Date.now());
  const [device, setDevice] = useState(null);
  const [deviceError, setDeviceError] = useState('');
  const [buttons, setButtons] = useState([null, null]);
  const [touchBase, setTouchBase] = useState(null);
  const [, setRevision] = useState(0);
  const linkUp = controllerLinkUp(status);

  useEffect(() => recorder.subscribe(() => setRevision(value => value + 1)), []);
  useEffect(() => () => recorder.stop('left-page'), []);
  useEffect(() => {
    const timer = setInterval(() => setNow(Date.now()), 1000);
    return () => clearInterval(timer);
  }, []);
  useEffect(() => {
    recorder.observe(state);
  }, [state]);
  useEffect(() => {
    const listenerId = api.on('evt:button', message => {
      recorder.button(message);
      if (message.i === 0 || message.i === 1)
        setButtons(current =>
          current.map((button, index) =>
            index === message.i ? { pressed: !!message.p, at: Date.now() } : button,
          ),
        );
    });
    return () => api.off('evt:button', listenerId);
  }, [api]);
  // Versions and the board name are read again whenever either link comes back.
  useEffect(() => {
    if (!connected) return undefined;
    let cancelled = false;
    api
      .request({ tp: 'req:diagnostics' })
      .then(response => {
        if (cancelled) return;
        setDevice(response);
        setDeviceError('');
      })
      .catch(error => {
        if (!cancelled) setDeviceError(error.message);
      });
    return () => {
      cancelled = true;
    };
  }, [api, connected, linkUp]);

  // Displays that count touches (GUITION) are asked again every 2 s, so a tap test can be watched live.
  const countsTouch = !!device?.touch;
  useEffect(() => {
    if (!connected || !countsTouch) return undefined;
    let cancelled = false;
    const timer = setInterval(() => {
      api
        .request({ tp: 'req:diagnostics' })
        .then(response => {
          if (!cancelled) setDevice(response);
        })
        .catch(() => {});
    }, TOUCH_REFRESH_MS);
    return () => {
      cancelled = true;
      clearInterval(timer);
    };
  }, [api, connected, countsTouch]);

  const reason = staleReason(state, now);
  const number = (value, digits) =>
    Number.isFinite(value)
      ? value.toLocaleString(i18n.locale, {
          minimumFractionDigits: digits,
          maximumFractionDigits: digits,
        })
      : '—';
  const clock = value =>
    new Date(value).toLocaleTimeString(i18n.locale, {
      hour: '2-digit',
      minute: '2-digit',
      second: '2-digit',
      fractionalSecondDigits: 3,
      hour12: false,
    });
  const age = status.timestamp
    ? Math.max(0, Math.round((now - new Date(status.timestamp).getTime()) / 1000))
    : null;
  const systemLabels = {
    starting: t`Starting`,
    waiting: t`Waiting for controller`,
    ready: t`Ready`,
    updating: t`Updating`,
    autotuning: t`Autotuning`,
    mismatch: t`Protocol mismatch`,
    error: t`Error`,
  };
  const steamLevelLabels = {
    none: t`Not configured`,
    unknown: t`No reading`,
    low: t`Low`,
    ok: t`Normal`,
  };
  const tank = tankReading(state, now);
  const tankLabels = {
    ok: t`Normal`,
    missing: t`No reading`,
    stale: t`Reading expired`,
    range: t`Out of range`,
    unknown: t`Reading age unknown`,
  };
  const tankAge = Math.floor(tank.ageMs / 1000);
  const staleMessages = {
    browser: t`The browser has lost its connection to the display. Readings are out of date.`,
    status: t`The display has stopped sending readings. Readings are out of date.`,
    controller: t`The display has lost its connection to the controller. Temperature and pressure are the last values received and are out of date.`,
  };
  const stopReasons = {
    user: t`Recording stopped`,
    'event-limit': t`Recording stopped: event limit reached`,
    'time-limit': t`Recording stopped: time limit reached`,
    'left-page': t`Recording stopped: the Diagnostics tab was closed`,
  };
  const describe = event => {
    switch (event.type) {
      case 'recording':
        return event.state === 'started'
          ? t`Recording started`
          : stopReasons[event.reason] || stopReasons.user;
      case 'browser-link':
        return event.state === 'lost'
          ? t`Browser ↔ display: connection lost`
          : t`Browser ↔ display: connection restored`;
      case 'controller-link':
        return event.state === 'lost'
          ? t`Display ↔ controller: connection lost`
          : t`Display ↔ controller: connection restored`;
      case 'button': {
        const name = event.button === 'third' ? t`Third button` : event.button.toUpperCase();
        return event.state === 'pressed' ? t`${name} pressed` : t`${name} released`;
      }
      case 'steam-level': {
        const level = steamLevelLabels[event.state];
        return t`Steam circuit water level: ${level}`;
      }
      case 'mode': {
        const label = modeLabel(event.mode);
        return t`Mode: ${label}`;
      }
      default:
        return event.type;
    }
  };

  const protocolMismatch = t`mismatch`;
  const touch = touchSince(device?.touch, touchBase);
  const hex = value =>
    `0x${Number(value ?? 0)
      .toString(16)
      .toUpperCase()
      .padStart(2, '0')}`;
  const board = device?.board || '';
  const expectedId = board in EXPECTED_BOARD_IDS ? EXPECTED_BOARD_IDS[board] : null;
  const recording = recorder.recording;
  const events = recorder.events;
  const elapsed = recorder.startedAt
    ? Math.round(((recording ? now : recorder.stoppedAt) - recorder.startedAt) / 1000)
    : 0;
  const eventCount = events.length;
  const sampleCount = recorder.samples.length;
  const limitMinutes = RECORDING_LIMIT_MS / 60000;
  const limitEvents = RECORDING_LIMIT_EVENTS;

  const exportRecording = () => {
    const stamp = new Date(recorder.startedAt || Date.now())
      .toISOString()
      .replace(/[-:]/g, '')
      .replace(/\..*/, '');
    downloadJson(recorder.toExport(device), `gemilaimate-diagnostics-${stamp}.json`);
  };

  return (
    <div className='grid grid-cols-1 items-start gap-4 sm:gap-6 lg:grid-cols-2 lg:gap-4'>
      {reason && (
        <div role='alert' className='alert alert-warning lg:col-span-2'>
          <span>{staleMessages[reason]}</span>
        </div>
      )}
      <Section title={t`Live readings`}>
        <dl className='diagnostics-readings grid grid-cols-[max-content_minmax(0,1fr)] gap-x-4 gap-y-2 text-sm'>
          <Row label={t`Browser ↔ display`}>{connected ? t`Connected` : t`Disconnected`}</Row>
          <Row label={t`Display ↔ controller`} muted={reason === 'browser'}>
            {linkUp === null
              ? '—'
              : linkUp && status.controllerLink === 'local'
                ? 'Compact Standalone'
                : linkUp
                  ? `${String(status.controllerLink).toUpperCase()} · ${status.rssi} dBm · ${formatUnit(status.lat, 'ms')}`
                  : t`No connection`}
          </Row>
          <Row label={t`System state`} muted={!!reason}>
            {status.system ? systemLabels[status.system.state] || status.system.state : '—'}
            {status.system?.code ? ` (${status.system.code})` : ''}
          </Row>
          <Row label={t`Mode`} muted={!!reason}>
            {modeLabel(status.mode)}
          </Row>
          <Row label={t`Temperature`} muted={!!reason}>
            {number(status.currentTemperature, 1)} °C
            <span className='opacity-70'> / {number(status.targetTemperature, 0)} °C</span>
          </Row>
          <Row label={t`Pressure`} muted={!!reason}>
            {capabilities.pressure
              ? formatUnit(number(status.currentPressure, 2), 'bar')
              : t`No pressure sensor`}
          </Row>
          {status.albaWaterLevelAvailable && (
            <>
              <Row label={t`Water tank`} muted={!!reason}>
                {tank.percent !== null && <strong>{tank.percent}% · </strong>}
                {tankLabels[tank.quality]}
              </Row>
              <Row label='VL53L0X' muted={!!reason || tank.quality === 'stale'}>
                {tank.distanceMm === null ? '—' : formatUnit(number(tank.distanceMm, 0), 'mm')}
                {tank.ageMs !== null && (
                  <span className='opacity-70'> · {t`${tankAge} s ago`}</span>
                )}
              </Row>
            </>
          )}
          <Row label={t`Steam circuit water level`} muted={!!reason}>
            {steamLevelLabels[steamLevelState(status)]}
          </Row>
          <Row label={t`Last reading`}>{age === null ? '—' : t`${age} s ago`}</Row>
        </dl>
      </Section>

      <Section title={t`Versions and board`}>
        <dl className='diagnostics-device grid grid-cols-[max-content_minmax(0,1fr)] gap-x-4 gap-y-2 text-sm'>
          <Row label={t`Display`}>{device?.displayVersion || '—'}</Row>
          <Row label={t`Controller`}>{device?.controllerVersion || '—'}</Row>
          <Row label={t`Protocol (display / controller)`}>
            {device ? `${device.displayProtocol} / ${device.controllerProtocol ?? '—'}` : '—'}
            {device?.protocolMismatch ? ` · ${protocolMismatch}` : ''}
          </Row>
          <Row label={t`Board reported by the controller`}>{board || t`Not reported yet`}</Row>
          <Row label={t`Board ID`}>
            <span>
              <Trans>
                Not measured. The controller does not report it; read it from the controller USB
                log.
              </Trans>
            </span>
            {expectedId !== null && (
              <span className='block opacity-70'>
                <Trans>Expected for this board name: {expectedId}</Trans>
              </span>
            )}
          </Row>
        </dl>
        {deviceError && (
          <p role='alert' className='text-error text-sm'>
            {deviceError}
          </p>
        )}
      </Section>

      <Section title={t`Buttons`}>
        <p className='text-sm opacity-70'>
          <Trans>
            Press and release BREW and STEAM on the machine. Each edge comes from the controller as
            the display receives it.
          </Trans>
        </p>
        <ul className='diagnostics-buttons grid grid-cols-2 gap-3'>
          {['BREW', 'STEAM'].map((name, index) => {
            const button = buttons[index];
            return (
              <li
                key={name}
                className={`rounded-box border p-3 ${button?.pressed ? 'border-success bg-success/10' : 'border-base-content/10'}`}
              >
                <p className='font-medium'>{name}</p>
                <p className='text-sm'>
                  {!button ? t`No events yet` : button.pressed ? t`Pressed` : t`Released`}
                </p>
                {button && <p className='text-xs opacity-70'>{clock(button.at)}</p>}
              </li>
            );
          })}
        </ul>
      </Section>

      {touch && (
        <Section title={t`Display touch`}>
          <p className='text-sm opacity-70'>
            <Trans>
              Updated every 2 s. Reset the counters, tap one button 100 times and compare the taps
              with the presses the interface received.
            </Trans>
          </p>
          <dl className='diagnostics-touch grid grid-cols-[max-content_minmax(0,1fr)] gap-x-4 gap-y-2 text-sm'>
            {(() => {
              const chip = hex(touch.chipId);
              const firmware = hex(touch.firmware);
              const shortTaps = touch.shortTaps;
              const missed = touch.missed;
              const polled = touch.polledContacts;
              const presses = touch.presses;
              const releases = touch.releases;
              const cancels = touch.cancels;
              const blocked = touch.blocked;
              const undelivered = touchUndelivered(touch);
              const readAvg = number(touch.irqLatencyAvgUs / 1000, 2);
              const readMax = number(touch.irqLatencyMaxUs / 1000, 2);
              const recovered = touch.recovered;
              const failed = touch.failedReads;
              const pollAvg = touch.uiPollAvgMs;
              const pollMax = touch.uiPollMaxMs;
              const screenLast = touch.pressToRefreshLastMs;
              const screenMax = touch.pressToRefreshMaxMs;
              return (
                <>
                  <Row label='CST816'>{t`ID ${chip}, firmware ${firmware}`}</Row>
                  <Row label={t`Taps on the panel`}>
                    <strong>{touch.contacts}</strong>
                    <span className='block opacity-70'>
                      {t`${shortTaps} short, ${missed} lost, ${polled} found without an interrupt`}
                    </span>
                  </Row>
                  <Row label={t`Received by the interface`}>
                    <strong>{t`${presses} presses, ${releases} releases`}</strong>
                    <span className='block opacity-70'>
                      {t`${undelivered} not delivered, ${cancels} cancelled, ${blocked} held back`}
                    </span>
                  </Row>
                  <Row label={t`Touch interrupts`}>
                    {touch.interrupts}
                    <span className='block opacity-70'>
                      {t`read in ${readAvg} ms on average, ${readMax} ms at most`}
                    </span>
                  </Row>
                  <Row label={t`I²C errors`}>
                    {touch.i2cErrors}
                    <span className='block opacity-70'>
                      {t`${recovered} fixed by a retry, ${failed} cancelled a touch`}
                    </span>
                  </Row>
                  <Row label={t`Interface touch poll`}>
                    {t`every ${pollAvg} ms on average, ${pollMax} ms at most`}
                  </Row>
                  <Row
                    label={t`Touch to screen`}
                  >{t`${screenLast} ms, at most ${screenMax} ms`}</Row>
                </>
              );
            })()}
          </dl>
          <div className='flex flex-wrap items-center gap-2'>
            <button type='button' className='btn' onClick={() => setTouchBase(device.touch)}>
              <Trans>Reset counters</Trans>
            </button>
            <span className='text-sm opacity-70'>
              {touchBase ? t`Counting since the reset` : t`Counting since the display started`}
            </span>
          </div>
        </Section>
      )}

      <Section title={t`Recording`} className='lg:col-span-2'>
        <p className='text-sm opacity-70'>
          <Trans>
            Records link changes, button edges, the steam circuit water level, mode changes, and
            temperature, pressure and available tank readings once a second. It stops after{' '}
            {limitMinutes} minutes or {limitEvents} events. The export contains only these
            diagnostic fields.
          </Trans>
        </p>
        <div className='flex flex-wrap items-center gap-2'>
          {recording ? (
            <button type='button' className='btn btn-warning' onClick={() => recorder.stop()}>
              <FontAwesomeIcon icon={faCircleStop} />
              <Trans>Stop recording</Trans>
            </button>
          ) : (
            <button type='button' className='btn btn-primary' onClick={() => recorder.start(state)}>
              <FontAwesomeIcon icon={faCircleDot} />
              <Trans>Start recording</Trans>
            </button>
          )}
          <button type='button' className='btn' disabled={!eventCount} onClick={exportRecording}>
            <FontAwesomeIcon icon={faDownload} />
            <Trans>Export JSON</Trans>
          </button>
          <button
            type='button'
            className='btn btn-ghost'
            disabled={recording || !eventCount}
            onClick={() => recorder.clear()}
          >
            <FontAwesomeIcon icon={faTrashCan} />
            <Trans>Clear</Trans>
          </button>
          {eventCount > 0 && (
            <span role='status' className='diagnostics-summary text-sm opacity-70'>
              <Trans>
                {eventCount} events, {sampleCount} readings, {elapsed} s
              </Trans>
            </span>
          )}
        </div>
        {eventCount > 0 && (
          <div className='overflow-x-auto'>
            <table className='diagnostics-events table-sm table'>
              <thead>
                <tr>
                  <th>
                    <Trans>Time</Trans>
                  </th>
                  <th>
                    <Trans>Since start</Trans>
                  </th>
                  <th>
                    <Trans>Event</Trans>
                  </th>
                </tr>
              </thead>
              <tbody>
                {events
                  .map((event, index) => ({ event, index }))
                  .slice(-SHOWN_EVENTS)
                  .reverse()
                  .map(({ event, index }) => (
                    <tr key={index}>
                      <td className='whitespace-nowrap tabular-nums'>{clock(event.t)}</td>
                      <td className='whitespace-nowrap tabular-nums'>
                        {formatUnit(number(event.ms / 1000, 3), 's')}
                      </td>
                      <td>{describe(event)}</td>
                    </tr>
                  ))}
              </tbody>
            </table>
          </div>
        )}
      </Section>
    </div>
  );
}
