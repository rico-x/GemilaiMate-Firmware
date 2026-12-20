// Settings → System: how long the display has been running, split into the units shown to the user.
// Leading zero units are dropped; seconds are always shown. Returns null when the firmware sent no value.
export function uptimeParts(seconds) {
  if (seconds === undefined || seconds === null || !Number.isFinite(Number(seconds))) return null;
  const total = Math.max(0, Math.floor(Number(seconds)));
  const days = Math.floor(total / 86400);
  const hours = Math.floor((total % 86400) / 3600);
  const minutes = Math.floor((total % 3600) / 60);
  const parts = [];
  if (days) parts.push({ value: days, unit: 'd' });
  if (hours || days) parts.push({ value: hours, unit: 'h' });
  if (minutes || hours || days) parts.push({ value: minutes, unit: 'min' });
  parts.push({ value: total % 60, unit: 's' });
  return parts;
}
