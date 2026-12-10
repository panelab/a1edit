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
  { name: "playhead", el: <Playhead />, left: 13, top: 34, size: 104, depth: 0.5, rot: -5, delay: 0 },
  { name: "razor", el: <Razor />, left: 34, top: 66, size: 118, depth: 0.9, rot: -14, delay: 1.6 },
  { name: "badge", el: <Badge />, left: 56, top: 28, size: 112, depth: 0.35, rot: 4, delay: 0.7 },
  { name: "wave", el: <Wave />, left: 82, top: 58, size: 116, depth: 0.8, rot: 0, delay: 2.3 },
];

function Glyph({ g, p, still }: { g: G; p: MotionValue<number>; still: boolean }) {
  const y = useTransform(p, [0, 1], [g.depth * 40, g.depth * -50]);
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

/** Editor glyphs under the headline, drifting at different depths as the page scrolls. */
export function GlyphStage() {
  const ref = useRef<HTMLDivElement>(null);
  const reduced = useReducedMotion();
  const { scrollYProgress } = useScroll({ target: ref, offset: ["start end", "end start"] });
  return (
    <div ref={ref} className="stage" aria-hidden="true">
      <div className="stage-glow" />
      {GLYPHS.map((g) => (
        <Glyph key={g.name} g={g} p={scrollYProgress} still={reduced} />
      ))}
    </div>
  );
}
