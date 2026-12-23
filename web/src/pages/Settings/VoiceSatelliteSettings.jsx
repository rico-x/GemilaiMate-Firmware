import { Fragment } from 'preact';
import { useContext, useEffect, useState } from 'preact/hooks';
import { Trans, useLingui } from '@lingui/react/macro';
import { ApiServiceContext, machine } from '../../services/ApiService.js';

const REFRESH_MS = 1000;
const QUIET_DB = -60;

// Level of a 16 bit sample value relative to full scale.
const fullScaleDb = value => (value > 0 ? 20 * Math.log10(value / 32768) : -Infinity);
const kilobytes = bytes => `${Math.round((bytes || 0) / 1024)} KB`;

function VoiceStatus() {
  const { t } = useLingui();
  const api = useContext(ApiServiceContext);
  const { connected } = machine.value;
  const [voice, setVoice] = useState(null);

  useEffect(() => {
    if (!connected) return undefined;
    let cancelled = false;
    let pending = false;
    const refresh = async () => {
      if (pending || document.hidden) return;
      pending = true;
      try {
        const response = await api.request({ tp: 'req:voice:status' });
        if (!cancelled) setVoice(response.voice);
      } catch {
        if (!cancelled) setVoice(null);
      }
      pending = false;
    };
    refresh();
    const timer = setInterval(refresh, REFRESH_MS);
    return () => {
      cancelled = true;
      clearInterval(timer);
    };
  }, [api, connected]);

  // At once and not with the form: a page left open must not switch a muted microphone on again.
  const switchMicrophone = async () => {
    try {
      const response = await api.request({ tp: 'req:voice:mic', on: !voice.micOn });
      setVoice(response.voice);
    } catch {
      setVoice(null);
    }
  };

  if (!voice?.enabled) return null;
  const states = {
    0: t`Off`,
    1: t`Streaming`,
    2: t`Paused: brewing`,
    3: t`Paused: grinding`,
    4: t`Paused: firmware update`,
    5: t`Stopped, will try again`,
  };
  const faults = {
    memory: t`Not enough free memory: the machine needs it first`,
    driver: t`The microphone could not be started`,
    'no-data': t`The microphone sends no data`,
    silent: t`The microphone sends a constant signal`,
    socket: t`No network socket available`,
  };
  const level = fullScaleDb(voice.rms);
  const peak = fullScaleDb(voice.peak);
  const db = value => (Number.isFinite(value) ? `${value.toFixed(0)} dB` : '—');
  const rows = [
    [t`State`, states[voice.state] ?? '—'],
    voice.fault && [t`Reason`, faults[voice.fault] ?? voice.fault],
    [t`Microphone`, voice.capturing ? t`Capturing sound` : t`Not running`],
    [t`Level / peak`, voice.capturing ? `${db(level)} / ${db(peak)}` : '—'],
    [t`Packets sent`, voice.sent],
    [t`Packets dropped by the display`, voice.dropped],
    [t`Microphone errors / overflows`, `${voice.micErrors} / ${voice.overflows}`],
    [t`UDP errors`, voice.udpErrors],
    [t`Processor`, `${voice.cpu.toFixed(1)} %`],
    [
      t`Internal memory: free / minimum / largest block`,
      `${kilobytes(voice.internalFree)} / ${kilobytes(voice.internalMin)} / ${kilobytes(voice.internalLargest)}`,
    ],
    [t`Free PSRAM`, kilobytes(voice.psramFree)],
    [t`Free task stack`, `${voice.stackLeft} B`],
    [t`Wi-Fi signal`, `${voice.rssi} dBm`],
  ].filter(Boolean);

  return (
    <div className='space-y-3'>
      <button type='button' className='btn btn-sm btn-primary' onClick={switchMicrophone}>
        {voice.micOn ? t`Turn the microphone off` : t`Turn the microphone on`}
      </button>
      <progress
        className='progress progress-primary w-full'
        max='100'
        value={
          voice.capturing
            ? Math.max(0, Math.min(100, (1 - Math.max(level, QUIET_DB) / QUIET_DB) * 100))
            : 0
        }
        aria-label={t`Microphone level`}
      />
      <dl className='grid grid-cols-[1fr_auto] gap-x-4 gap-y-1 text-sm'>
        {rows.map(([label, value]) => (
          <Fragment key={label}>
            <dt className='opacity-70'>{label}</dt>
            <dd className='text-right tabular-nums'>{value}</dd>
          </Fragment>
        ))}
      </dl>
      <p className='text-sm opacity-70'>
        <Trans>
          UDP is not acknowledged: whether the assistant receives the sound is shown only on the
          assistant.
        </Trans>
      </p>
    </div>
  );
}

// Only displays with a supported microphone report voiceEnabled.
export function VoiceSatelliteSettings({ formData, onChange }) {
  const { t } = useLingui();
  if (formData.voiceEnabled === undefined) return null;

  const field = (key, label, props) => (
    <div className='form-control'>
      <label htmlFor={key} className='mb-2 block text-sm font-medium'>
        {label}
      </label>
      <input
        id={key}
        name={key}
        className='input input-bordered w-full'
        value={formData[key]}
        onChange={onChange(key)}
        {...props}
      />
    </div>
  );
  const toggle = (key, label) => (
    <div className='flex items-center justify-between gap-4'>
      <label htmlFor={key} className='text-sm font-medium'>
        {label}
      </label>
      <input
        id={key}
        name={key}
        value={key}
        type='checkbox'
        className='toggle toggle-primary'
        checked={!!formData[key]}
        onChange={onChange(key)}
      />
    </div>
  );

  return (
    <div className='bg-base-200 rounded-lg p-4'>
      <div className='flex items-center justify-between'>
        <span className='text-xl font-medium'>
          <Trans>Voice assistant</Trans>
        </span>
        <input
          id='voiceEnabled'
          name='voiceEnabled'
          value='voiceEnabled'
          type='checkbox'
          className='toggle toggle-primary'
          checked={!!formData.voiceEnabled}
          onChange={onChange('voiceEnabled')}
          aria-label={t`Enable voice assistant`}
        />
      </div>
      {formData.voiceEnabled && (
        <div className='border-base-300 mt-4 space-y-4 border-t pt-4'>
          <p className='text-sm opacity-70'>
            <Trans>
              The display's microphone streams all sound in the room, unencrypted, to the assistant
              in your home network. Changes apply when saved, without a restart.
            </Trans>
          </p>
          <div className='grid grid-cols-1 gap-4 sm:grid-cols-2'>
            {field('voiceServerIp', t`Assistant IP address`, {
              type: 'text',
              inputMode: 'decimal',
              required: true,
              pattern: '((25[0-5]|2[0-4][0-9]|1?[0-9]?[0-9])([.](?!$)|$)){4}',
            })}
            {field('voiceServerPort', t`UDP port`, {
              type: 'number',
              min: 1,
              max: 65535,
              required: true,
            })}
            {field('voiceDeviceId', t`Microphone ID`, {
              type: 'number',
              min: 1,
              max: 2147483647,
              required: true,
            })}
            {field('voiceRoom', t`Room (note, not sent)`, { type: 'text', maxLength: 32 })}
            {field('voiceGain', t`Gain`, {
              type: 'number',
              min: 0.1,
              max: 4,
              step: 0.1,
              required: true,
            })}
          </div>
          {toggle('voicePauseBrew', t`Pause while brewing`)}
          {toggle('voicePauseGrind', t`Pause while grinding`)}
          <VoiceStatus />
        </div>
      )}
    </div>
  );
}
