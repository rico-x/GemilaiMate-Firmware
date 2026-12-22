import { useEffect, useState } from 'preact/hooks';
import { Trans, useLingui } from '@lingui/react/macro';
import { msg } from '@lingui/core/macro';
import Section from '../../../components/Card.jsx';
import { machine } from '../../../services/ApiService.js';

// "error" of a refused request, see ForgetBlocker.h in the firmware.
const REFUSED = {
  updating: msg`An update is running. Wait until it has finished.`,
  autotuning: msg`PID autotuning is running. Wait until it has finished.`,
  process: msg`The machine is busy. Stop the shot, steam, water or grinding first.`,
  steam: msg`The machine is in steam mode. Switch to another mode first.`,
};
const FAILED = msg`GemilaiMate didn't accept the request. Check the connection and try again.`;

// The display and the controller are paired one to one. Forgetting here clears the display's side only.
export function ControllerPairingSection() {
  const { t, i18n } = useLingui();
  const [step, setStep] = useState('idle'); // idle, confirm, sending, dropping, searching, paired
  const [error, setError] = useState(null);
  const link = machine.value.status.controllerLink;
  const linked = link === 'ble' || link === 'uart';

  // The forgotten controller is skipped, so a link that comes back belongs to another one.
  useEffect(() => {
    if (step === 'dropping' && !linked) setStep('searching');
    if (step === 'searching' && linked) setStep('paired');
  }, [step, linked]);

  const onForget = async () => {
    setStep('sending');
    setError(null);
    try {
      const response = await fetch('/api/controller/forget', { method: 'post' });
      if (response.ok) {
        setStep(linked ? 'dropping' : 'searching');
        return;
      }
      const body = await response.json().catch(() => ({}));
      setError(REFUSED[body.error] ?? FAILED);
    } catch (e) {
      console.error('Forgetting the controller failed:', e);
      setError(FAILED);
    }
    setStep('idle');
  };

  return (
    <Section title={t`Machine controller`}>
      <div className='flex flex-col gap-4'>
        <div className='flex items-center justify-between gap-4'>
          <span className='text-base-content/75 text-sm'>
            <Trans>
              The display works with one controller and remembers it. Forget it to pair the display
              with another one, for example after replacing the board.
            </Trans>
          </span>
          <span className={`badge shrink-0 ${linked ? 'badge-success' : 'badge-ghost'}`}>
            {linked ? (
              <Trans context='controller state'>Connected</Trans>
            ) : (
              <Trans context='controller state'>Not connected</Trans>
            )}
          </span>
        </div>

        {error && (
          <div role='alert' className='alert alert-error text-sm'>
            {i18n._(error)}
          </div>
        )}
        {(step === 'dropping' || step === 'searching') && (
          <div role='status' className='alert alert-warning text-sm'>
            <Trans>
              The controller is forgotten. The display is looking for another one that is open for
              pairing. To return to the previous controller, restart the display.
            </Trans>
          </div>
        )}
        {step === 'paired' && (
          <div role='status' className='alert alert-success text-sm'>
            <Trans>The display is paired with another controller.</Trans>
          </div>
        )}

        {link === 'uart' ? (
          <p className='text-base-content/70 text-sm'>
            <Trans>
              The controller is connected by cable, the Bluetooth pairing is not in use.
            </Trans>
          </p>
        ) : step === 'confirm' || step === 'sending' ? (
          <div className='flex flex-col gap-3'>
            <div className='alert alert-warning text-sm' role='note'>
              <Trans>
                The machine stops responding to the display until another controller is found. A new
                controller is open for pairing until it gets its first display. The previous one
                keeps this display: to pair it with a different display, power the machine on with
                the steam switch on.
              </Trans>
            </div>
            <div className='flex flex-wrap gap-2'>
              <button
                type='button'
                className='btn btn-error btn-sm'
                onClick={onForget}
                disabled={step === 'sending'}
              >
                <Trans>Forget controller</Trans>
              </button>
              <button
                type='button'
                className='btn btn-ghost btn-sm'
                onClick={() => setStep('idle')}
                disabled={step === 'sending'}
              >
                <Trans>Cancel</Trans>
              </button>
            </div>
          </div>
        ) : (
          (step === 'idle' || step === 'paired') && (
            <button
              type='button'
              className='btn btn-outline btn-sm self-start'
              onClick={() => {
                setError(null);
                setStep('confirm');
              }}
            >
              <Trans>Forget controller…</Trans>
            </button>
          )
        )}
      </div>
    </Section>
  );
}
