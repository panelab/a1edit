import type { CSSProperties, ReactNode } from "react";

/** A screenshot on a white mat with a soft shadow. */
export function Shot({ children, className = "", style }: { children: ReactNode; className?: string; style?: CSSProperties }) {
  return (
    <div className={`frame ${className}`} style={style}>
      <div className="frame-shot">{children}</div>
    </div>
  );
}
