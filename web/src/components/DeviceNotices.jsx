import { useEffect, useState } from 'preact/hooks';
import { Trans, useLingui } from '@lingui/react/macro';
import { machine } from '../services/ApiService.js';
import { deviceBusyAt } from '../utils/deviceBusy.js';
import { requestSettings } from '../utils/settingsRequest.js';

const BUSY_NOTICE_MS = 8000;

// Compact Standalone: why the outputs stay off (evt:status `cs`), and the restart that brings them back.
function OutputStopAlert({ stop, restartAllowed }) {
  const { t } = useLingui();
  const [restarting, setRestarting] = useState(false);
  const [failed, setFailed] = useState(false);

  const restart = async () => {
    setRestarting(true);
    setFailed(false);
    try {
      await requestSettings({ method: 'POST', body: new URLSearchParams({ restart: '1' }) });
    } catch {
      setFailed(true);
    } finally {
      setRestarting(false);
    }
  };

  const { reason, boardId, millivolts } = stop;
  const seconds = ((stop.silentMs || 0) / 1000).toFixed(1);
  const texts = {
    board: [
      t`Controller board not recognized, all outputs are off`,
      t`The ID divider reads ${millivolts} mV (ID ${boardId}), ID 3 (Pro Lego) or ID 4 (Compact) is expected. Disconnect power and check the ID resistors: R1 and R2 on the Shield, R7 and R8 on Compact.`,
    ],
    stall: [
      t`Pump, valves and heaters were switched off`,
      t`The control logic did not respond for ${seconds} s. The outputs stay off until a restart.`,
    ],
    fault: [
      t`Temperature fault, all outputs are off`,
      t`A restart does not clear it. Disconnect the machine and USB from power and check the temperature sensor and the heater relay before using it again.`,
    ],
  };
  const [title, text] = texts[reason] ?? texts.stall;

  return (
    <div
      role='alert'
      className='alert alert-error mb-4 flex flex-col items-start text-left sm:flex-row'
    >
      <div className='flex-1'>
        <p className='font-semibold'>{title}</p>
        <p className='text-sm'>{text}</p>
        {failed && (
          <p className='mt-1 text-sm'>
            <Trans>The restart was refused. Put the machine in standby and try again.</Trans>
          </p>
        )}
      </div>
      {reason !== 'fault' && (
        <button
          type='button'
          className='btn btn-sm'
          disabled={restarting || !restartAllowed}
          onClick={restart}
        >
          <Trans>Restart</Trans>
        </button>
      )}
    </div>
  );
}

function BusyToast() {
  const at = deviceBusyAt.value;
  const [visible, setVisible] = useState(false);
  useEffect(() => {
    const left = at + BUSY_NOTICE_MS - Date.now();
    if (left <= 0) return;
    setVisible(true);
    const timer = setTimeout(() => setVisible(false), left);
    return () => clearTimeout(timer);
  }, [at]);
  if (!visible) return null;
  return (
    <div className='toast toast-top toast-center z-50 w-full max-w-md'>
      <div role='status' className='alert alert-warning whitespace-normal'>
        <Trans>
          Not done: the board writes its memory only between processes. Try again when the current
          one has finished.
        </Trans>
      </div>
    </div>
  );
}

export function DeviceNotices() {
  const { connected, status } = machine.value;
  if (connected && status.outputStop)
    return (
      <OutputStopAlert stop={status.outputStop} restartAllowed={status.restartAllowed === true} />
    );
  return <BusyToast />;
}
