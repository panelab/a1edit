import { useRef } from "react";
import { motion, useScroll, useTransform, type MotionValue } from "motion/react";
import { useReducedMotion } from "~/lib/hooks";
import { Mark } from "./Logo";

// Chunky editor glyphs: white fill, black outline, drawn on a 100 unit grid.
const S = { fill: "#fff", stroke: "#0b0b0c", strokeWidth: 5, strokeLinejoin: "round" as const, strokeLinecap: "round" as const };

function Razor() {
  return (
    <svg viewBox="0 0 100 100">
      <path {...S} d="M14 30 H86 a6 6 0 0 1 6 6 V43 a7 7 0 0 0 0 14 V64 a6 6 0 0 1 -6 6 H14 a6 6 0 0 1 -6 -6 V57 a7 7 0 0 0 0 -14 V36 a6 6 0 0 1 6 -6 Z" />
      <path fill="#0b0b0c" d="M31 45 H69 a5 5 0 0 1 0 10 H31 a5 5 0 0 1 0 -10 Z" />
      <path fill="none" stroke="#0b0b0c" strokeWidth="3" strokeLinecap="round" d="M18 63 H82" />
    </svg>
  );
}

function Playhead() {
  return (
    <svg viewBox="0 0 100 100">
      <rect {...S} x="4" y="62" width="92" height="16" rx="4" />
      <path fill="none" stroke="#0b0b0c" strokeWidth="3" strokeLinecap="round" d="M18 66 V71 M34 66 V71 M66 66 V71 M82 66 V71" />
      <rect {...S} x="44" y="30" width="12" height="66" rx="3" />
      <path {...S} d="M24 4 H76 V30 L50 48 L24 30 Z" />
    </svg>
  );
}

function Clapper() {
  return (
    <svg viewBox="0 0 100 100">
      <rect {...S} x="10" y="42" width="80" height="48" rx="7" />
      <path fill="none" stroke="#0b0b0c" strokeWidth="5" d="M10 57 H90" />
      <path fill="#0b0b0c" d="M24 44 L34 44 L28 55 L18 55 Z M46 44 L56 44 L50 55 L40 55 Z M68 44 L78 44 L72 55 L62 55 Z" />
      <g transform="rotate(-14 12 38)">
        <rect {...S} x="10" y="22" width="80" height="16" rx="4" />
        <path fill="#0b0b0c" d="M26 24 L36 24 L30 36 L20 36 Z M48 24 L58 24 L52 36 L42 36 Z M70 24 L80 24 L74 36 L64 36 Z" />
      </g>
    </svg>
  );
}

function Ripple() {
  return (
    <svg viewBox="0 0 100 100">
      <path {...S} d="M14 16 H36 V29 H28 V71 H36 V84 H14 Z" />
      <path {...S} d="M86 16 H64 V29 H72 V71 H64 V84 H86 Z" />
      <path {...S} strokeWidth="4" d="M38 50 L50 39 V45 H60 V55 H50 V61 Z" />
    </svg>
  );
}

function Wave() {
  const bars = [22, 42, 62, 80, 56, 36, 20];
  return (
    <svg viewBox="0 0 100 100">
      {bars.map((h, i) => (
        <rect key={i} {...S} strokeWidth="4.5" x={8 + i * 12.5} y={50 - h / 2} width="9" height={h} rx="4.5" />
      ))}
    </svg>
  );
}

function Badge() {
  return (
    <span className="glyph-badge">
      <Mark size={100} />
    </span>
  );
}

type G = { el: React.ReactNode; left: number; top: number; size: number; depth: number; rot: number; delay: number; name: string };
const GLYPHS: G[] = [
  { name: "playhead", el: <Playhead />, left: 9, top: 24, size: 105, depth: 0.6, rot: -6, delay: 0 },
  { name: "razor", el: <Razor />, left: 25, top: 60, size: 127, depth: 1.2, rot: -18, delay: 1.1 },
  { name: "badge", el: <Badge />, left: 44, top: 16, size: 112, depth: 0.4, rot: 4, delay: 0.5 },
  { name: "clapper", el: <Clapper />, left: 57, top: 58, size: 137, depth: 1.4, rot: 6, delay: 1.7 },
  { name: "ripple", el: <Ripple />, left: 73, top: 20, size: 107, depth: 0.8, rot: -4, delay: 0.8 },
  { name: "wave", el: <Wave />, left: 87, top: 60, size: 122, depth: 1.1, rot: 0, delay: 1.4 },
];

function Glyph({ g, p, still }: { g: G; p: MotionValue<number>; still: boolean }) {
  const y = useTransform(p, [0, 1], [g.depth * 70, g.depth * -90]);
  return (
    <motion.div
      className="glyph"
      style={{
        left: `${g.left}%`,
        top: `${g.top}%`,
        ["--s" as string]: `${g.size}px`,
        ...(still ? {} : { y }),
      }}
    >
      <div className="glyph-bob" style={{ animationDelay: `${-g.delay}s`, ["--r" as string]: `${g.rot}deg` }}>
        {g.el}
      </div>
    </motion.div>
  );
}

/** The viewfinder under the headline, with editor glyphs floating at different depths. */
export function GlyphStage() {
  const ref = useRef<HTMLDivElement>(null);
  const reduced = useReducedMotion();
  const { scrollYProgress } = useScroll({ target: ref, offset: ["start end", "end start"] });
  return (
    <div ref={ref} className="stage" aria-hidden="true">
      <div className="stage-glow" />
      <span className="vf tl" />
      <span className="vf tr" />
      <span className="vf bl" />
      <span className="vf br" />
      {GLYPHS.map((g) => (
        <Glyph key={g.name} g={g} p={scrollYProgress} still={reduced} />
      ))}
    </div>
  );
}
