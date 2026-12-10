import { useRef, type ReactNode, type ElementType } from "react";
import { useInView } from "~/lib/hooks";

/** Adds `in` once the element scrolls into view. Pairs with .wipe and .rise. */
export function Reveal({
  as: Tag = "div",
  className = "",
  children,
  delay = 0,
  ratio = 0.15,
}: {
  as?: ElementType;
  className?: string;
  children: ReactNode;
  delay?: number;
  ratio?: number;
}) {
  const ref = useRef<HTMLElement>(null);
  const seen = useInView(ref, ratio, true);
  return (
    // The observed wrapper carries no clip-path: Chrome counts a target's own
    // clip-path, so a fully wiped element would never report as visible.
    <Tag ref={ref} className={seen ? "in" : undefined}>
      <div className={className} style={delay ? { ["--d" as string]: `${delay}s` } : undefined}>
        {children}
      </div>
    </Tag>
  );
}
