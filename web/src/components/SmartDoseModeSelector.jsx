import PropTypes from 'prop-types';
import { useLingui } from '@lingui/react/macro';

export default function SmartDoseModeSelector({
  mode,
  cupConfigured,
  portafilterConfigured,
  automaticAvailable,
  onChange,
  disabled = false,
}) {
  const { t } = useLingui();
  const choices = [
    ['cup', t`Dosing Cup`, cupConfigured],
    ['automatic', t({ message: 'Auto', context: 'dosing mode' }), automaticAvailable],
    ['portafilter', t`Portafilter`, portafilterConfigured],
  ];
  return (
    <div className='join inline-flex max-w-full' role='group' aria-label={t`Dosing mode`}>
      {choices.map(([value, label, available]) => (
        <button
          key={value}
          type='button'
          className={`btn btn-sm join-item min-h-11 px-3 text-xs sm:px-4 ${mode === value && available ? 'btn-primary' : 'btn-ghost bg-base-100'}`}
          aria-pressed={mode === value && !!available}
          disabled={disabled || !available}
          onClick={() => onChange(value)}
        >
          {label}
        </button>
      ))}
    </div>
  );
}
SmartDoseModeSelector.propTypes = {
  mode: PropTypes.string,
  cupConfigured: PropTypes.bool,
  portafilterConfigured: PropTypes.bool,
  automaticAvailable: PropTypes.bool,
  onChange: PropTypes.func.isRequired,
  disabled: PropTypes.bool,
};
