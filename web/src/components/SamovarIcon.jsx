import { useId } from 'preact/hooks';

/**
 * Samovar on a tray in the line style of the former GaggiMate cup: outline in currentColor, the Russian
 * tricolour filling the body like the Italian one filled the cup.
 * @param {object} props
 * @param {string | number} [props.width]
 * @param {string | number} [props.height]
 */
export function SamovarIcon({ width, height }) {
  const clipPathId = useId();
  const body = 'M38 31C24 39 24 65 40 73L78 73C94 65 94 39 80 31Z';

  return (
    <svg
      viewBox='0 0 118 101'
      width={width}
      height={height}
      style={{ display: 'block', flexShrink: 0, color: 'var(--analyzer-source-gm-badge-text)' }}
      aria-hidden='true'
    >
      <defs>
        <clipPath id={clipPathId}>
          <path d={body} />
        </clipPath>
      </defs>
      <g clipPath={`url(#${clipPathId})`}>
        <rect x='20' y='44' width='78' height='9.5' fill='#ffffff' />
        <rect x='20' y='53.5' width='78' height='9.5' fill='#0039a6' />
        <rect x='20' y='63' width='78' height='12' fill='#d52b1e' />
      </g>
      <g
        fill='none'
        stroke='currentColor'
        strokeWidth='7.5'
        strokeLinecap='round'
        strokeLinejoin='round'
      >
        <path d={body} />
        <path d='M47 31L49 22L69 22L71 31' />
        <path d='M27 40C15 39 14 54 26 55' />
        <path d='M91 40C103 39 104 54 92 55' />
        <path d='M93 63L105 63L105 70' />
        <path d='M50 73L46 86L72 86L68 73' />
        <path d='M16 95L102 95' strokeWidth='8.4' />
      </g>
      <g fill='currentColor'>
        <rect x='39' y='0' width='8.5' height='15' rx='4.25' />
        <rect x='54.75' y='0' width='8.5' height='15' rx='4.25' />
        <rect x='70.5' y='0' width='8.5' height='15' rx='4.25' />
      </g>
    </svg>
  );
}
