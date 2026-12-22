import { signal } from '@preact/signals';

// Compact Standalone refuses requests that write its flash while a process runs (WebSocketHandler::writesFiles).
export const DEVICE_BUSY = 'compact_busy';
// Time of the last refusal; DeviceNotices.jsx explains it, whatever page sent the request.
export const deviceBusyAt = signal(0);

export function noteDeviceBusy(error) {
  if (error !== DEVICE_BUSY) return false;
  deviceBusyAt.value = Date.now();
  return true;
}

// For callers that report a failed POST in their own words.
export async function noteBusyResponse(response) {
  if (response.status === 409) noteDeviceBusy((await response.json().catch(() => null))?.error);
}
