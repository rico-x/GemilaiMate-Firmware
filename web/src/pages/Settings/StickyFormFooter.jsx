import { Trans } from '@lingui/react/macro';
import { Spinner } from '../../components/Spinner.jsx';

export function StickyFormFooter({ submitting, onRestart, restartAllowed }) {
  return (
    <div className='border-base-content/10 bg-base-300/95 sticky bottom-0 z-40 mt-6 border-t pt-3 pb-[max(0.75rem,env(safe-area-inset-bottom))] backdrop-blur-md portrait:max-md:ps-14'>
      <div className='flex flex-col gap-2 sm:flex-row sm:items-center sm:justify-start sm:gap-4'>
        <div className='flex w-full flex-wrap items-stretch gap-2 sm:w-auto'>
          <button
            type='submit'
            className='btn btn-primary btn-sm h-auto min-h-8 flex-auto py-1.5 whitespace-normal sm:flex-none'
            disabled={submitting}
          >
            {submitting && <Spinner size={4} className='mr-2' />}
            <Trans>Save</Trans>
          </button>
          {restartAllowed && (
            <button
              type='submit'
              name='restart'
              className='btn btn-secondary btn-sm h-auto min-h-8 flex-auto py-1.5 whitespace-normal sm:flex-none'
              disabled={submitting}
              onClick={onRestart}
            >
              <Trans>Save & Restart</Trans>
            </button>
          )}
        </div>
        <div className='text-base-content/60 text-[11px] leading-tight sm:max-w-xs'>
          {restartAllowed ? (
            <Trans>* Restart required for Wi-Fi, Timezone, or Plugin changes.</Trans>
          ) : (
            <Trans>You can save now. Put the machine in standby to restart.</Trans>
          )}
        </div>
      </div>
    </div>
  );
}
