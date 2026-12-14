import { Trans, useLingui } from '@lingui/react/macro';
import Section from '../../../components/Card.jsx';
import { ToggleField } from '../../../components/SettingsFormField.jsx';
import { machine } from '../../../services/ApiService.js';

// Codes of StockChangeover::Wait in the controller firmware.
const useWaitText = () => {
  const { t } = useLingui();
  return {
    1: t`A fault is latched: the relays keep their owner until the machine is switched off.`,
    2: t`The setting was already on at power-on. Switch it off and on again to confirm.`,
    3: t`No link to the display.`,
    4: t`The stock board fills the steam block after power-on (30 s).`,
    5: t`The steam knob is open, or its SW wire is not confirmed.`,
    6: t`The panel was used within the last minute: a stock cycle may be running.`,
    7: t`Stopping the controller's pump, valve and heater.`,
    8: t`Waiting for the stop to settle.`,
    9: t`Checking the SW wire after the stop.`,
    10: t`The steam knob was opened and the loads went back to the stock board. Switch the setting off and on to take over again.`,
  };
};

// GemilaiMate NTC tap build: the changeover relays hand the pump, brew valve and boiler heater either to the stock
// board or to the controller. The stock firmware cannot report that its outputs have stopped, so the switch is manual.
// The toggle is the request. The controller reports the setting it received, its coil command and why a move waits;
// nothing reads the relay contacts back, so the coil command is shown as a command, not as who drives the loads.
export function StockChangeoverSection({ formData, onChange }) {
  const { t } = useLingui();
  const waitText = useWaitText();
  if (!machine.value.capabilities.stockChangeover) return null;
  const state = machine.value.status.stockChangeover;
  const coil = !state
    ? t`unknown, no data from the controller`
    : state.coil
      ? t`on: hand the loads to GemilaiMate`
      : t`off: leave the loads to the stock board`;
  const request = { 1: t`off`, 2: t`on` }[state?.request] ?? t`not received since power-on`;
  return (
    <Section title={t`Stock board changeover`}>
      <fieldset className='mb-4'>
        <ToggleField
          label={t`GemilaiMate drives the pump, brew valve and heater`}
          htmlFor='stockChangeover'
          checked={!!formData.stockChangeover}
          onChange={onChange('stockChangeover')}
        />
      </fieldset>
      <dl className='mb-2 grid grid-cols-[auto_1fr] gap-x-3 gap-y-1 text-sm' aria-live='polite'>
        <dt className='opacity-70'>
          <Trans>Relay command</Trans>
        </dt>
        <dd className='font-semibold'>{coil}</dd>
        {state && (
          <>
            <dt className='opacity-70'>
              <Trans>Setting on the controller</Trans>
            </dt>
            <dd>{request}</dd>
          </>
        )}
        {state?.wait > 0 && (
          <>
            <dt className='opacity-70'>
              <Trans>Waiting</Trans>
            </dt>
            <dd>{waitText[state.wait] ?? t`Unknown reason (${state.wait}).`}</dd>
          </>
        )}
      </dl>
      <p className='mb-4 text-xs opacity-70'>
        <Trans>
          The relay contacts are not read back. With the JP1 jumper off or a failed relay the stock
          board keeps the loads even when the command is on: listen for the relay click.
        </Trans>
      </p>
      <p className='text-base-content/85 mb-4 text-sm opacity-70'>
        <Trans>
          Off: the stock board runs the machine, steam included. On: the controller takes over once
          the steam knob is closed and checked and the panel buttons have not been used for a
          minute. After every power-on and after steam the setting has to be switched off and on
          again. Opening the steam knob hands the loads back to the stock board; a lost display link
          does not.
        </Trans>
      </p>
      <div className='alert alert-warning text-sm' role='note'>
        <Trans>
          Switch only with the machine stopped: no shot, steam or hot water running on either board.
          The controller stops its own pump, valve and heater before the relays move, but it cannot
          see the stock board's. Opening the steam knob ends a shot run by the controller: the loads
          go back to the stock board for steam.
        </Trans>
      </div>
    </Section>
  );
}
