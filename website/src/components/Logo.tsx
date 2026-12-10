import { useId } from "react";

/** The A1Edit mark: an ember orange badge, a geometric A1, in/out brackets in two corners. */
export function Mark({ size = 32, className }: { size?: number; className?: string }) {
  const id = useId();
  return (
    <svg viewBox="0 0 64 64" width={size} height={size} className={className} aria-hidden="true">
      <defs>
        <linearGradient id={id} x1="0" y1="0" x2="0" y2="1">
          <stop offset="0" stopColor="#ff8038" />
          <stop offset="1" stopColor="#ee5410" />
        </linearGradient>
      </defs>
      <rect x="2" y="2" width="60" height="60" rx="15" fill={`url(#${id})`} />
      <rect x="2.5" y="2.5" width="59" height="59" rx="14.5" fill="none" stroke="#fff" strokeOpacity=".22" />
      <path fill="#fff" fillRule="evenodd" d="M11 50 L21 15 L31 15 L41 50 L33 50 L30.6 42 L21.4 42 L19 50 Z M23.4 35 L28.6 35 L26 25.6 Z" />
      <path fill="#fff" d="M44 15 H53 V50 H45 V25 L40 28 V20.5 Z" />
      <path fill="none" stroke="#fff" strokeOpacity=".6" strokeWidth="2.6" strokeLinecap="square" d="M10 15 V10 H15 M54 49 V54 H49" />
    </svg>
  );
}

export function Wordmark({ size = 30 }: { size?: number }) {
  return (
    <span className="inline-flex items-center gap-2.5">
      <Mark size={size} />
      <span className="font-bold tracking-[-0.03em] text-[19px] text-ink">A1Edit</span>
    </span>
  );
}
