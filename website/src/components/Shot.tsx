import type { ReactNode } from "react";

/** A screenshot set on the brushed silver backdrop, the way sql.studio frames its app. */
export function Shot({ children, className = "" }: { children: ReactNode; className?: string }) {
  return (
    <div className={`frame ${className}`}>
      <div className="frame-bg" aria-hidden="true" />
      <div className="frame-shot">{children}</div>
    </div>
  );
}
