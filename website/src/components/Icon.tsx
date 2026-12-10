import { HugeiconsIcon } from "@hugeicons/react";

type IconData = Parameters<typeof HugeiconsIcon>[0]["icon"];

/** A Hugeicons stroke icon, sized and colored by its parent text. */
export function Icon({ icon, size = 18, stroke = 1.6, className }: { icon: IconData; size?: number; stroke?: number; className?: string }) {
  return <HugeiconsIcon icon={icon} size={size} strokeWidth={stroke} color="currentColor" className={className} aria-hidden="true" />;
}
