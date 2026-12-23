import { useCallback, useContext, useEffect, useRef, useState } from 'preact/hooks';
import { msg } from '@lingui/core/macro';
import { Trans, useLingui } from '@lingui/react/macro';
import { ApiServiceContext, machine } from '../../../services/ApiService.js';
import { downloadJson } from '../../../utils/download.js';
import { formatUnit } from '../../../utils/units.js';
import { uptimeParts } from '../../../utils/systemInfo.js';
import { SystemTabSkeleton } from '../../../components/skeletons/SettingsSkeletons.jsx';
import { FontAwesomeIcon } from '@fortawesome/react-fontawesome';
import { faCheck } from '@fortawesome/free-solid-svg-icons/faCheck';
import { faCaretRight } from '@fortawesome/free-solid-svg-icons/faCaretRight';
import { Spinner } from '../../../components/Spinner.jsx';
import Section from '../../../components/Card.jsx';
import { PatchNotes } from '../PatchNotes.jsx';

const imageUrlToBase64 = async blob => {
  return new Promise((onSuccess, onError) => {
    try {
      const reader = new FileReader();
      reader.onload = function () {
        onSuccess(this.result);
      };
      reader.onerror = function () {
        onError(new Error('FileReader failed to read image blob.'));
      };
      reader.readAsDataURL(blob);
    } catch (e) {
      onError(e instanceof Error ? e : new Error(String(e)));
    }
  });
};

// esp_reset_reason_t of ESP-IDF 4.4, which the display firmware builds against.
const RESET_REASONS = {
  0: msg`Unknown`,
  1: msg`Power-on`,
  2: msg`External pin`,
  3: msg`Software restart`,
  4: msg`Panic / exception`,
  5: msg`Interrupt watchdog`,
  6: msg`Task watchdog`,
  7: msg`Other watchdog`,
  8: msg`Deep-sleep wake`,
  9: msg`Brownout (power dip)`,
  10: msg`SDIO`,
};

const formatUptime = seconds => {
  const parts = uptimeParts(seconds);
  return parts ? parts.map(({ value, unit }) => formatUnit(value, unit)).join(' ') : '—';
};

const getRssiStatusClass = rssi => {
  if (rssi < -90) return 'status-error';
  if (rssi < -80) return 'status-warning';
  return 'status-success';
};

// A wire has no signal strength to grade; only BLE can be weak.
const getLinkStatusClass = (link, rssi) => {
  if (link === 'none') return 'status-error';
  return link === 'ble' ? getRssiStatusClass(rssi) : 'status-success';
};

// lib/OTA/src/GitHubOTA.h: the chosen update is no longer the one on offer, nothing was written.
const OTA_PHASE_STALE = 6;

function OtaProgressView({ phase, progress, headless }) {
  const { t } = useLingui();
  const finished = phase === 4;
  const failed = phase === 5;
  const getOtaPhaseText = p => {
    switch (p) {
      case 1:
        return headless ? t`Updating Headless firmware` : t`Updating Display firmware`;
      case 2:
        return headless ? t`Updating Headless filesystem` : t`Updating Display filesystem`;
      case 3:
        return t`Updating controller firmware`;
      case 5:
        return t`Update failed`;
      default:
        return t`Finished`;
    }
  };

  return (
    <div className='flex flex-col items-center gap-4 py-12'>
      {!failed && <Spinner size={8} />}
      <span className='text-base-content text-xl font-medium'>{getOtaPhaseText(phase)}</span>
      {failed ? (
        <span role='alert' className='text-base-content/70 max-w-md text-center'>
          <Trans>
            The update could not be completed and the device kept its current firmware. Check the
            network connection and start the update again.
          </Trans>
        </span>
      ) : (
        <span className='text-base-content text-lg font-medium'>{finished ? 100 : progress}%</span>
      )}
      {(finished || failed) && (
        <a href='/' className='btn btn-primary'>
          <Trans>Back</Trans>
        </a>
      )}
    </div>
  );
}

function StorageAndMemorySection({ formData }) {
  const { t } = useLingui();
  return (
    <Section title={t`Storage & Memory`} className='h-full'>
      <div className='grid grid-cols-1 gap-6'>
        {formData.spiffsTotal !== undefined && (
          <div className='flex flex-col space-y-2'>
            <span className='text-base-content/70 text-sm font-medium'>
              <Trans>Storage (LittleFS)</Trans>
            </span>
            <div className='bg-base-300 h-3 w-full overflow-hidden rounded'>
              <div
                className='bg-primary h-full transition-all'
                style={{ width: `${formData.spiffsUsedPct || 0}%` }}
              />
            </div>
            <div className='text-base-content/60 text-xs'>
              {formatUnit(((formData.spiffsUsed || 0) / 1024).toFixed(1), 'KB')} /{' '}
              {formatUnit((formData.spiffsTotal / 1024).toFixed(1), 'KB')} ({formData.spiffsUsedPct}
              %)
            </div>
          </div>
        )}

        {formData.sdTotal !== undefined && (
          <div className='flex flex-col space-y-2'>
            <span className='text-base-content/70 text-sm font-medium'>
              <Trans>Storage (SD-Card)</Trans>
            </span>
            <div className='bg-base-300 h-3 w-full overflow-hidden rounded'>
              <div
                className='bg-primary h-full transition-all'
                style={{ width: `${formData.sdUsedPct || 0}%` }}
              />
            </div>
            <div className='text-base-content/60 text-xs'>
              {formatUnit(((formData.sdUsed || 0) / 1024 / 1024).toFixed(1), 'MB')} /{' '}
              {formatUnit((formData.sdTotal / 1024 / 1024).toFixed(1), 'MB')} ({formData.sdUsedPct}
              %)
            </div>
          </div>
        )}

        {formData.heapTotal !== undefined && (
          <div className='flex flex-col space-y-2'>
            <span className='text-base-content/70 text-sm font-medium'>
              <Trans>Free Memory (Heap)</Trans>
            </span>
            <div className='bg-base-300 h-3 w-full overflow-hidden rounded'>
              <div
                className='bg-primary h-full transition-all'
                style={{
                  width: `${formData.heapTotal > 0 ? ((formData.heapTotal - formData.heapFree) / formData.heapTotal) * 100 : 0}%`,
                }}
              />
            </div>
            <div className='text-base-content/60 text-xs'>
              {formatUnit(((formData.heapTotal - formData.heapFree || 0) / 1024).toFixed(1), 'KB')}{' '}
              / {formatUnit((formData.heapTotal / 1024).toFixed(1), 'KB')} (
              {(formData.heapTotal > 0
                ? ((formData.heapTotal - formData.heapFree) / formData.heapTotal) * 100
                : 0
              ).toFixed(2)}
              %) ({t`Frag:`}{' '}
              {(formData.heapFree > 0
                ? 100 - (formData.heapLargest * 100) / formData.heapFree
                : 0
              ).toFixed(2)}
              %)
            </div>
          </div>
        )}
        {formData.standalone && (
          <div className='flex flex-col space-y-2'>
            <span>
              <Trans>Free PSRAM</Trans> · {formatUnit((formData.psramFree / 1024).toFixed(0), 'KB')}{' '}
              / {formatUnit((formData.psramTotal / 1024).toFixed(0), 'KB')}
            </span>
            <span>
              <Trans>Minimum free internal RAM</Trans> ·{' '}
              {formatUnit((formData.internalMinFree / 1024).toFixed(1), 'KB')}
            </span>
          </div>
        )}
      </div>
    </Section>
  );
}

function MaintenanceSection({
  downloadSupportData,
  onHistoryRebuild,
  rebuilding,
  rebuilt,
  rebuildProgress,
}) {
  const { t } = useLingui();
  const current = rebuildProgress.current;
  const total = rebuildProgress.total;
  return (
    <Section title={t`Maintenance & Support`} className='h-full'>
      <div className='flex flex-col flex-wrap gap-4 sm:flex-row'>
        <button type='button' className='btn btn-outline btn-sm' onClick={downloadSupportData}>
          <Trans>Download Support Data</Trans>
        </button>

        <a href='/setup' className='btn btn-outline btn-sm'>
          <Trans>Run Setup Wizard</Trans>
        </a>

        <button
          type='button'
          className='btn btn-outline btn-sm'
          onClick={onHistoryRebuild}
          disabled={rebuilding}
        >
          <Trans>Rebuild Shot History</Trans>
          {rebuilding && (
            <>
              <Spinner size={4} className='ml-2' />
              {rebuildProgress.total > 0 && (
                <span className='ml-2 text-xs'>
                  {rebuildProgress.current}/{rebuildProgress.total}
                </span>
              )}
            </>
          )}
          {rebuilt && (
            <span className='text-success ml-2'>
              <FontAwesomeIcon icon={faCheck} />
            </span>
          )}
        </button>
      </div>

      {rebuilding && (
        <div className='mt-4 max-w-md'>
          <div className='text-base-content/70 mb-1 text-xs'>
            {rebuildProgress.status === 'starting' ||
            rebuildProgress.status === 'scanning' ||
            rebuildProgress.total === 0
              ? t`Scanning shot history files...`
              : t`Processing shot history files (${current}/${total})`}
          </div>
          <div className='bg-base-300 h-2 w-full overflow-hidden rounded'>
            <div
              className={`h-full transition-all duration-300 ${
                rebuildProgress.total === 0 ? 'bg-primary animate-pulse' : 'bg-primary'
              }`}
              style={{
                width:
                  rebuildProgress.total > 0
                    ? `${(rebuildProgress.current / rebuildProgress.total) * 100}%`
                    : '30%',
              }}
            />
          </div>
        </div>
      )}
    </Section>
  );
}

// Why the display does not offer a newer controller build (WebUIPlugin::updateOTAStatus).
function ControllerBlocked({ status }) {
  const { t } = useLingui();
  const version = status.latestControllerVersion;
  const reason = status.controllerBlocked;
  if (!reason || !version) return null;
  const series = status.controllerSeries;
  const protocol = status.controllerBlockedProtocol;
  const expected = status.controllerProtocol;
  let text;
  if (status.controllerBuild === 'gemilaimate') {
    text = t`GemilaiMate ${version} is not offered for the controller: it uses another Bluetooth protocol. Update the display first.`;
  } else if (reason === 'series') {
    text = t`GaggiMate ${version} is not offered: this display supports the ${series} series.`;
  } else if (reason === 'protocol-mismatch') {
    text = t`GaggiMate ${version} is not offered: it uses Bluetooth protocol ${protocol}, this display needs ${expected}.`;
  } else {
    text = t`GaggiMate ${version} is not offered: its Bluetooth protocol is not verified for this display.`;
  }
  return <p className='text-xs'>{text}</p>;
}

// A firmware change that is not an update: a heading, what it does, and a button that asks once more.
function FirmwareChange({ title, start, install, disabled, onInstall, children }) {
  const [confirming, setConfirming] = useState(false);
  return (
    <div className='border-base-content/5 mt-6 border-t pt-6'>
      <h3 className='text-sm font-medium'>{title}</h3>
      <div className='text-base-content/70 mt-1 space-y-1 text-xs'>{children}</div>
      {confirming ? (
        <div className='mt-3 flex flex-wrap gap-2'>
          <button
            type='button'
            className='btn btn-error btn-sm h-auto min-h-8 whitespace-normal'
            disabled={disabled}
            onClick={() => {
              setConfirming(false);
              onInstall();
            }}
          >
            {install}
          </button>
          <button
            type='button'
            className='btn btn-ghost btn-sm'
            onClick={() => setConfirming(false)}
          >
            <Trans>Cancel</Trans>
          </button>
        </div>
      ) : (
        <button
          type='button'
          className='btn btn-outline btn-sm mt-3 h-auto min-h-8 whitespace-normal'
          disabled={disabled}
          onClick={() => setConfirming(true)}
        >
          {start}
        </button>
      )}
    </div>
  );
}

// Rolls the display back to the official GaggiMate firmware of the supported series; one-way without USB.
function VanillaRollback({ version, ownController, disabled, onInstall }) {
  const { t } = useLingui();
  return (
    <FirmwareChange
      title={t`Return to the official GaggiMate`}
      start={t`Roll back to GaggiMate…`}
      install={t`Install GaggiMate ${version}`}
      disabled={disabled}
      onInstall={onInstall}
    >
      <p>
        <Trans>
          Installs the official GaggiMate {version} display firmware. Settings and profiles stay;
          the Russian display language and GemilaiMate updates go away. Coming back to GemilaiMate
          takes a USB flash.
        </Trans>
      </p>
      {ownController && (
        <p className='alert alert-warning text-xs'>
          <Trans>
            Return the controller to GaggiMate first: the official display cannot do it.
          </Trans>
        </p>
      )}
    </FirmwareChange>
  );
}

// Moves the controller between the GaggiMate and the GemilaiMate build over the display link, no USB needed.
function ControllerSwitch({ status, disabled, onInstall }) {
  const { t } = useLingui();
  const version = status.controllerSwitchVersion ?? status.controllerSwitchBlocked;
  if (!version) return null;
  if (status.controllerBuild === 'gemilaimate') {
    return (
      <FirmwareChange
        title={t`Return the controller to the official GaggiMate`}
        start={t`Roll the controller back to GaggiMate…`}
        install={t`Install GaggiMate ${version} on the controller`}
        disabled={disabled}
        onInstall={onInstall}
      >
        <p>
          <Trans>
            Installs the official GaggiMate {version} on the controller through this display, no USB
            needed. You can come back to GemilaiMate the same way.
          </Trans>
        </p>
        {machine.value.capabilities.stockChangeover && (
          <p className='alert alert-warning text-xs'>
            <Trans>
              The official firmware does not know the stock NTC tap: the changeover relays stay off,
              the stock board runs the machine, and the coffee temperature is missing without a
              separate thermocouple.
            </Trans>
          </p>
        )}
      </FirmwareChange>
    );
  }
  if (status.controllerSwitchBlocked) {
    return (
      <p className='mt-6 text-xs'>
        {t`GemilaiMate ${version} is not offered for the controller: it uses another Bluetooth protocol. Update the display first.`}
      </p>
    );
  }
  return (
    <FirmwareChange
      title={t`Move the controller to GemilaiMate`}
      start={t`Move the controller to GemilaiMate…`}
      install={t`Install GemilaiMate ${version} on the controller`}
      disabled={disabled}
      onInstall={onInstall}
    >
      <p>
        <Trans>
          Installs GemilaiMate {version} on the controller through this display, no USB needed. It
          supports the stock NTC tap and the changeover relays, and the controller then updates from
          GemilaiMate. If the new version does not start or does not find the display, a power cycle
          brings the previous one back.
        </Trans>
      </p>
    </FirmwareChange>
  );
}

export function SystemTab() {
  const { t, i18n } = useLingui();
  const apiService = useContext(ApiServiceContext);
  const [isLoading, setIsLoading] = useState(true);
  const [submitting, setSubmitting] = useState(false);
  const [formData, setFormData] = useState({});
  const [phase, setPhase] = useState(0);
  const [progress, setProgress] = useState(0);
  // The display refused an install because the offer changed after it was shown (PHASE_STALE).
  const [offerChanged, setOfferChanged] = useState(false);
  const status = machine.value.status;
  const uptime = status.displayUptime ?? formData.displayUptime;
  const ipAddress = status.displayIPAddress ?? formData.displayIPAddress;
  const apAddress = status.displayAPAddress ?? formData.displayAPAddress;
  const resetReason = formData.displayResetReason;
  const resetReasonLabel = RESET_REASONS[resetReason]
    ? i18n._(RESET_REASONS[resetReason])
    : t`code ${resetReason}`;
  const rssi = status.rssi;
  // Firmware without the link field only ever talks BLE.
  const controllerLink = status.controllerLink ?? 'ble';
  const lat = status.lat;
  const rtx = status.rtx;
  const headless = !!machine.value.capabilities.headless;

  const downloadSupportData = useCallback(async () => {
    try {
      const settingsResponse = await fetch(`/api/settings`);
      const data = await settingsResponse.json();
      delete data.wifiPassword;
      delete data.haPassword;
      const coredumpBlob = await fetch(`/api/core-dump`).then(r => r.blob());
      let coredump = await imageUrlToBase64(coredumpBlob);
      coredump = coredump.substring(coredump.indexOf('base64,') + 7);
      const supportFile = {
        settings: data,
        versions: formData,
        coredump,
      };
      const ts = Date.now();
      downloadJson(supportFile, `support-${ts}.dat`);
    } catch (e) {
      console.error('Error downloading support data:', e);
    }
  }, [formData]);

  useEffect(() => {
    const listenerId = apiService.on('res:ota-settings', msg => {
      setFormData(msg);
      setIsLoading(false);
      setSubmitting(false);
    });
    return () => {
      apiService.off('res:ota-settings', listenerId);
    };
  }, [apiService]);

  useEffect(() => {
    const listenerId = apiService.on('evt:ota-progress', msg => {
      if (msg.phase === OTA_PHASE_STALE) {
        // Nothing was written; the status that follows shows the new offer for a separate confirmation.
        setOfferChanged(true);
        setPhase(0);
        setProgress(0);
        return;
      }
      setProgress(msg.progress);
      setPhase(msg.phase);
    });
    return () => {
      apiService.off('evt:ota-progress', listenerId);
    };
  }, [apiService]);

  useEffect(() => {
    const listenerId = apiService.on('evt:history-rebuild-progress', msg => {
      setRebuildProgress({
        total: msg.total || 0,
        current: msg.current || 0,
        status: msg.status || '',
      });

      if (msg.status === 'completed' || msg.status === 'error') {
        setRebuilding(false);
        setRebuilt(msg.status === 'completed');
      }
    });
    return () => {
      apiService.off('evt:history-rebuild-progress', listenerId);
    };
  }, [apiService]);

  useEffect(() => {
    setTimeout(() => {
      apiService.send({ tp: 'req:ota-settings' });
    }, 500);
  }, [apiService]);

  const formRef = useRef();

  const onSubmit = useCallback(
    async e => {
      e.preventDefault();
      setSubmitting(true);
      const form = formRef.current;
      const data = new FormData(form);
      apiService.send({ tp: 'req:ota-settings', update: true, channel: data.get('channel') });
    },
    [apiService],
  );

  // The request names the exact offer shown, so the display installs that image or nothing.
  const onUpdate = useCallback(
    component => {
      const offers = {
        display: [formData.latestDisplayVersion, formData.latestDisplaySha256],
        controller: [formData.latestControllerVersion, formData.latestControllerSha256],
        'controller-switch': [formData.controllerSwitchVersion, formData.controllerSwitchSha256],
        'vanilla-display': [formData.vanillaDisplayVersion, ''],
      };
      const [version = '', sha256 = ''] = offers[component] ?? [];
      setOfferChanged(false);
      apiService.send({ tp: 'req:ota-start', cp: component, version, sha256 });
    },
    [apiService, formData],
  );

  const [rebuilding, setRebuilding] = useState(false);
  const [rebuilt, setRebuilt] = useState(false);
  const [rebuildProgress, setRebuildProgress] = useState({ total: 0, current: 0, status: '' });

  useEffect(() => {
    const listenerId = apiService.on('res:history:rebuild', response => {
      if (response.error) setRebuilding(false); // refused: no progress events follow
    });
    return () => {
      apiService.off('res:history:rebuild', listenerId);
    };
  }, [apiService]);

  const onHistoryRebuild = useCallback(async () => {
    setRebuilt(false);
    setRebuilding(true);
    setRebuildProgress({ total: 0, current: 0, status: 'starting' });
    apiService.send({ tp: 'req:history:rebuild' });
  }, [apiService]);

  if (phase > 0) {
    return <OtaProgressView phase={phase} progress={progress} headless={headless} />;
  }

  if (isLoading) {
    return <SystemTabSkeleton />;
  }

  const { splitChannels, latestVersion } = formData;
  const ownController = formData.controllerBuild === 'gemilaimate';
  const controllerVersion = splitChannels ? formData.latestControllerVersion : latestVersion;
  const displayVersion = splitChannels ? formData.latestDisplayVersion : latestVersion;

  const diagnostics = (
    <>
      <StorageAndMemorySection formData={formData} />

      <MaintenanceSection
        downloadSupportData={downloadSupportData}
        onHistoryRebuild={onHistoryRebuild}
        rebuilding={rebuilding}
        rebuilt={rebuilt}
        rebuildProgress={rebuildProgress}
      />
    </>
  );

  const channelForm = (
    <form ref={formRef} onSubmit={onSubmit} className='space-y-4'>
      <div className='form-control max-w-md'>
        <label htmlFor='channel' className='mb-2 block text-sm font-medium'>
          <Trans>Update Channel</Trans>
        </label>
        <div className='mb-2 flex w-full flex-wrap items-center gap-2'>
          <select id='channel' name='channel' className='select select-bordered min-w-32 flex-1'>
            <option value='latest' selected={formData.channel === 'latest'}>
              {t({ message: 'Stable', context: 'update channel' })}
            </option>
            <option value='nightly' selected={formData.channel === 'nightly'}>
              {t({ message: 'Nightly', context: 'update channel' })}
            </option>
          </select>
          <button
            type='submit'
            className='btn btn-secondary h-auto min-h-10 grow py-2 whitespace-normal sm:grow-0'
            disabled={submitting}
          >
            <Trans>Save Channel & Refresh</Trans>
          </button>
        </div>
        {splitChannels && (
          <p className='text-base-content/60 text-xs'>
            {ownController ? (
              <Trans>
                One channel for both: the display and the controller update from GemilaiMate.
              </Trans>
            ) : (
              <Trans>
                One channel for both: the display updates from GemilaiMate, the controller from
                GaggiMate builds whose Bluetooth protocol is verified for this display.
              </Trans>
            )}
          </p>
        )}
      </div>
    </form>
  );

  const offerChangedNotice = offerChanged && (
    <div role='alert' className='alert alert-warning md:col-span-2'>
      <span>
        <Trans>
          The update on offer changed before it started, so nothing was installed. Check the version
          shown now and start the update again.
        </Trans>
      </span>
    </div>
  );

  if (formData.standalone) {
    // The update replaces the program that controls the machine: the device takes it only in standby and without an
    // error (Controller::canUpdateStandalone).
    const updateReady = status.restartAllowed === true && status.system?.state !== 'error';
    return (
      <div className='space-y-4 sm:space-y-6 lg:grid lg:grid-cols-2 lg:gap-4'>
        <Section title='Compact Standalone' className='h-full'>
          <div className='space-y-2'>
            <div>
              {formData.hardware} · {formData.displayVersion}
            </div>
            <div>
              <Trans>Controller Connection</Trans> ·{' '}
              {controllerLink === 'local' ? t`Local` : t`Not connected`}
            </div>
            <div>
              <Trans>Maximum ping interval</Trans> ·{' '}
              {status.maxPingGapMs ? formatUnit(status.maxPingGapMs, 'ms') : '—'}
            </div>
            <div>
              <Trans>Display Uptime</Trans> · {formatUptime(uptime)}
            </div>
            {resetReason !== undefined && (
              <div>
                <Trans>Last reset: {resetReasonLabel}</Trans>
              </div>
            )}
            <div>IP · {ipAddress || t`Wi-Fi disconnected`}</div>
            {apAddress && (
              <div>
                <Trans>Access point: {apAddress}</Trans>
              </div>
            )}
          </div>
        </Section>
        <Section title={t`System Version & Updates`} className='h-full'>
          <div className='space-y-4'>
            {channelForm}
            <div className='flex flex-wrap items-center gap-2'>
              <span className='font-semibold break-all'>{formData.displayVersion}</span>
              {formData.displayUpdateAvailable && (
                <>
                  <FontAwesomeIcon icon={faCaretRight} className='text-primary' />
                  <span className='text-primary text-sm font-bold'>
                    {formData.latestDisplayVersion}
                  </span>
                </>
              )}
            </div>
            {offerChangedNotice}
            <div className='flex flex-wrap items-center gap-3'>
              <PatchNotes
                channel={formData.channel}
                components={[
                  {
                    id: 'display',
                    label: 'Compact Standalone',
                    installedVersion: formData.displayVersion,
                    latestVersion: formData.latestDisplayVersion,
                  },
                ]}
              />
              <button
                type='button'
                className='btn btn-secondary btn-sm'
                disabled={!formData.displayUpdateAvailable || !updateReady || submitting}
                onClick={() => onUpdate('display')}
              >
                <Trans>Update firmware</Trans>
              </button>
            </div>
            <p className='text-base-content/60 text-xs'>
              <Trans>
                Updates install only in standby, with all outputs off. If the new version does not
                start properly, a restart returns the previous one.
              </Trans>
            </p>
          </div>
        </Section>
        {diagnostics}
      </div>
    );
  }

  return (
    <div className='space-y-4 sm:space-y-6 lg:grid lg:grid-cols-2 lg:gap-4'>
      {/* Firmware updates channel */}
      <Section title={t`System Version & Updates`} className='h-full'>
        {channelForm}

        <div className='border-base-content/5 mt-6 grid grid-cols-1 gap-6 border-t pt-6 md:grid-cols-2'>
          <div className='flex flex-col space-y-1'>
            <span className='text-base-content/70 text-sm font-medium'>
              <Trans>Hardware</Trans>
            </span>
            <span className='text-base-content font-semibold'>{formData.hardware}</span>
          </div>

          <div className='flex flex-col space-y-1'>
            <span className='text-base-content/70 text-sm font-medium'>
              <Trans>Display Uptime</Trans>
            </span>
            <span className='text-base-content font-semibold'>{formatUptime(uptime)}</span>
            {resetReason !== undefined && (
              <span className='text-base-content/60 text-xs'>
                <Trans>Last reset: {resetReasonLabel}</Trans>
              </span>
            )}
          </div>
          <div className='flex flex-col space-y-1'>
            <span className='text-base-content/70 text-sm font-medium'>
              <Trans>Display IP Address</Trans>
            </span>
            <span className='text-base-content font-semibold'>
              {ipAddress || t`Wi-Fi disconnected`}
            </span>
            {apAddress && (
              <span className='text-base-content/60 text-xs'>
                <Trans>Access point: {apAddress}</Trans>
              </span>
            )}
          </div>

          <div className='flex flex-col space-y-1'>
            <span className='text-base-content/70 text-sm font-medium'>
              <Trans>Controller Connection</Trans>
            </span>
            <span className='text-base-content flex items-center gap-2 font-semibold'>
              {controllerLink === 'uart' && (
                <Trans>
                  UART (Roundtrip: {lat} ms, Resends: {rtx})
                </Trans>
              )}
              {controllerLink === 'ble' && (
                <Trans>
                  Bluetooth, {rssi}dB (Roundtrip: {lat} ms, Resends: {rtx})
                </Trans>
              )}
              {controllerLink === 'none' && <Trans>Not connected</Trans>}
              <span
                className={`indicator-item status ${getLinkStatusClass(controllerLink, rssi)}`}
              />
            </span>
          </div>

          <div className='flex flex-col space-y-2'>
            <span className='text-base-content/70 text-sm font-medium'>
              <Trans>Controller Version</Trans>
            </span>
            <div className='flex flex-wrap items-center gap-2'>
              <span className='text-base-content font-semibold break-all'>
                {formData.controllerVersion}
              </span>
              {formData.controllerUpdateAvailable && (
                <>
                  <FontAwesomeIcon icon={faCaretRight} className='text-primary' />
                  <span className='text-primary text-sm font-bold'>{controllerVersion}</span>
                </>
              )}
            </div>
            <ControllerBlocked status={formData} />
          </div>

          <div className='flex flex-col space-y-2'>
            <span className='text-base-content/70 text-sm font-medium'>
              {headless ? <Trans>Headless Version</Trans> : <Trans>Display Version</Trans>}
            </span>
            <div className='flex flex-wrap items-center gap-2'>
              <span className='text-base-content font-semibold break-all'>
                {formData.displayVersion}
              </span>
              {formData.displayUpdateAvailable && (
                <>
                  <FontAwesomeIcon icon={faCaretRight} className='text-primary' />
                  <span className='text-primary text-sm font-bold'>{displayVersion}</span>
                </>
              )}
            </div>
          </div>
          {offerChangedNotice}
          {/* Own grid row, so the update buttons below stay on one line */}
          <div className='flex flex-wrap items-center gap-3 md:col-span-2'>
            <PatchNotes
              channel={formData.channel}
              components={
                splitChannels
                  ? [
                      {
                        id: 'display',
                        label: headless ? t`Headless (GemilaiMate)` : t`Display (GemilaiMate)`,
                        installedVersion: formData.displayVersion,
                        latestVersion: displayVersion,
                      },
                      {
                        id: 'controller',
                        source: ownController ? 'display' : 'controller',
                        label: ownController
                          ? t`Controller (GemilaiMate)`
                          : t`Controller (GaggiMate)`,
                        installedVersion: formData.controllerVersion,
                        latestVersion: controllerVersion,
                      },
                    ]
                  : [
                      {
                        id: 'controller',
                        // shortcut: when both are behind, the display wins even if the controller is older; both share one build.
                        installedVersion:
                          !formData.displayUpdateAvailable && formData.controllerUpdateAvailable
                            ? formData.controllerVersion
                            : formData.displayVersion,
                        latestVersion,
                      },
                    ]
              }
            />
          </div>
          <button
            type='button'
            className='btn btn-secondary btn-sm'
            disabled={!formData.controllerUpdateAvailable || submitting}
            onClick={() => onUpdate('controller')}
          >
            <Trans>Update Controller</Trans>
          </button>
          <button
            type='button'
            className='btn btn-secondary btn-sm'
            disabled={!formData.displayUpdateAvailable || submitting}
            onClick={() => onUpdate('display')}
          >
            {headless ? <Trans>Update Headless</Trans> : <Trans>Update Display</Trans>}
          </button>
          {!splitChannels && (
            <div className='flex flex-col space-y-2 md:col-span-2'>
              <button
                type='button'
                className='btn btn-secondary btn-sm flex-auto'
                disabled={
                  (!formData.controllerUpdateAvailable && !formData.displayUpdateAvailable) ||
                  submitting
                }
                onClick={() => onUpdate('both')}
              >
                <Trans>Update both</Trans>
              </button>
            </div>
          )}
        </div>

        <ControllerSwitch
          status={formData}
          disabled={submitting}
          onInstall={() => onUpdate('controller-switch')}
        />

        {formData.vanillaDisplayVersion && (
          <VanillaRollback
            version={formData.vanillaDisplayVersion}
            ownController={ownController}
            disabled={submitting}
            onInstall={() => onUpdate('vanilla-display')}
          />
        )}

        <div className='alert alert-warning mt-6'>
          <span>
            <Trans>
              Make sure to backup your profiles from the profiles screen before updating the
              display.
            </Trans>
          </span>
        </div>
      </Section>

      {diagnostics}
    </div>
  );
}
