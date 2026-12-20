import { i18n } from '@lingui/core';
import { msg } from '@lingui/core/macro';

// Display labels only. Metric keys, stored values, and wire formats use the original units.
const unitMessages = {
  bar: msg({ message: 'bar', context: 'unit symbol' }),
  'ml/s': msg({ message: 'ml/s', context: 'unit symbol' }),
  'g/s': msg({ message: 'g/s', context: 'unit symbol' }),
  mm: msg({ message: 'mm', context: 'unit symbol' }),
  ml: msg({ message: 'ml', context: 'unit symbol' }),
  g: msg({ message: 'g', context: 'unit symbol' }),
  ms: msg({ message: 'ms', context: 'unit symbol' }),
  s: msg({ message: 's', context: 'unit symbol' }),
  min: msg({ message: 'min', context: 'unit symbol' }),
  h: msg({ message: 'h', context: 'unit symbol' }),
  d: msg({ message: 'd', context: 'unit symbol' }),
  kg: msg({ message: 'kg', context: 'unit symbol' }),
  l: msg({ message: 'l', context: 'unit symbol' }),
  KB: msg({ message: 'KB', context: 'unit symbol' }),
  MB: msg({ message: 'MB', context: 'unit symbol' }),
  's·√bar/mL': msg({ message: 's·√bar/mL', context: 'unit symbol' }),
  'bar·s/mL': msg({ message: 'bar·s/mL', context: 'unit symbol' }),
};

export function unitLabel(unit) {
  return typeof unit === 'string' && Object.hasOwn(unitMessages, unit)
    ? i18n._(unitMessages[unit])
    : unit;
}

export function formatUnit(value, unit) {
  return `${value}\u00a0${unitLabel(unit)}`;
}
