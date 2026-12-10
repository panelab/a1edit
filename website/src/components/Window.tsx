import { useEffect, useRef, useState } from "react";
import { motion, useScroll, useTransform } from "motion/react";
import { useInView, useReducedMotion } from "~/lib/hooks";
import { timecode } from "~/lib/timecode";
import { wavePath } from "~/lib/wave";

const DUR = 16;
const IN = 2;
const OUT = 13;

// Abstract frames: each clip is a gradient, the monitor shows the one under the playhead.
const CLIPS = [
  { from: 0, to: 4.5, name: "dawn.mov", bg: "linear-gradient(135deg, #10204a 0%, #2f6fe0 48%, #9cc6ff 100%)" },
  { from: 4.5, to: 8, name: "dusk.mov", bg: "linear-gradient(165deg, #0d1222 0%, #33405a 52%, #e8a23a 100%)" },
  { from: 8, to: 12.5, name: "tide.mov", bg: "radial-gradient(circle at 32% 38%, #5fe3f5 0%, #0f7891 42%, #062433 100%)" },
  { from: 12.5, to: 16, name: "mist.mov", bg: "linear-gradient(120deg, #2b2b31 0%, #8d8d96 52%, #e6e6ea 100%)" },
];
const TITLES = [
  { from: 1, to: 4, name: "Title" },
  { from: 9.5, to: 12, name: "Lower third" },
];

const pct = (s: number) => `${(s / DUR) * 100}%`;

/** A macOS-style window holding a small coded editor: monitor, transport and timeline. */
export function Window() {
  const ref = useRef<HTMLDivElement>(null);
  const head = useRef<HTMLDivElement>(null);
  const tc = useRef<HTMLSpanElement>(null);
  const reduced = useReducedMotion();
  const visible = useInView(ref, 0.05);
  const [clip, setClip] = useState(0);
  const [title, setTitle] = useState(-1);
  const { scrollYProgress } = useScroll({ target: ref, offset: ["start end", "start 0.25"] });
  const tilt = useTransform(scrollYProgress, [0, 1], [14, 0]);
  const scale = useTransform(scrollYProgress, [0, 1], [0.94, 1]);

  useEffect(() => {
    const set = (t: number) => {
      if (head.current) head.current.style.left = pct(t);
      if (tc.current) tc.current.textContent = timecode(t);
      const c = CLIPS.findIndex((k) => t >= k.from && t < k.to);
      setClip((cur) => (cur === c ? cur : c));
      const ti = TITLES.findIndex((k) => t >= k.from && t < k.to);
      setTitle((cur) => (cur === ti ? cur : ti));
    };
    if (reduced) return set(2.5);
    if (!visible) return;
    let raf = 0;
    let last = performance.now();
    let t = Number(head.current?.dataset.t ?? 0);
    const tick = (now: number) => {
      t = (t + (now - last) / 1000) % DUR;
      last = now;
      if (head.current) head.current.dataset.t = String(t);
      set(t);
      raf = requestAnimationFrame(tick);
    };
    raf = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(raf);
  }, [reduced, visible]);

  return (
    <div className="window-wrap">
      <motion.div
        ref={ref}
        className="window"
        style={reduced ? undefined : { rotateX: tilt, scale }}
        role="img"
        aria-label="An illustration of the A1Edit window: a monitor showing abstract gradient frames above a timeline with title, video and audio tracks and a moving playhead."
      >
        <div className="win-bar">
          <span className="lights">
            <i style={{ background: "#ff5f57" }} />
            <i style={{ background: "#febc2e" }} />
            <i style={{ background: "#28c840" }} />
          </span>
          <span className="win-title">Untitled.a1edit</span>
          <span className="flex items-center gap-1.5">
            <span className="win-chip hidden sm:inline-flex">Edit</span>
            <span className="win-chip hidden sm:inline-flex">Color</span>
            <span className="win-chip primary">Export</span>
          </span>
        </div>

        <div className="win-monitor">
          <div className="frame">
            {CLIPS.map((c, i) => (
              <span key={c.name} className={`frame-layer ${i === clip ? "on" : ""}`} style={{ background: c.bg }} />
            ))}
            <span className="frame-sun" />
            <span className={`frame-title ${title === 0 ? "on" : ""}`}>edited freely.</span>
            <span className={`frame-lower ${title === 1 ? "on" : ""}`}>
              <b>A1Edit</b> open source, MIT
            </span>
          </div>
        </div>

        <div className="win-transport mono">
          <span ref={tc} className="text-primary">00:00:00:00</span>
          <span className="text-mute">{timecode(DUR)}</span>
        </div>

        <div className="win-tl">
          <div className="win-labels">
            <span style={{ height: 22 }} />
            <span>V2</span>
            <span>V1</span>
            <span>A1</span>
          </div>
          <div className="win-tracks">
            <div className="win-ruler">
              {Array.from({ length: DUR * 2 + 1 }, (_, i) => (
                <i key={i} className={i % 4 === 0 ? "M" : ""} style={{ left: pct(i / 2) }} />
              ))}
              {Array.from({ length: DUR / 2 }, (_, i) => (
                <b key={i} style={{ left: pct(i * 2) }}>
                  {timecode(i * 2).slice(3, 8)}
                </b>
              ))}
              <span className="win-io" style={{ left: pct(IN), width: pct(OUT - IN) }} />
            </div>
            <div className="win-lane">
              {TITLES.map((t, i) => (
                <div key={t.name} className={`wclip title ${i === title ? "on" : ""}`} style={{ left: pct(t.from), width: `calc(${pct(t.to - t.from)} - 2px)` }}>
                  {t.name}
                </div>
              ))}
            </div>
            <div className="win-lane tall">
              {CLIPS.map((c, i) => (
                <div key={c.name} className={`wclip video ${i === clip ? "on" : ""}`} style={{ left: pct(c.from), width: `calc(${pct(c.to - c.from)} - 2px)` }}>
                  <span className="thumb" style={{ background: c.bg }} />
                  <span className="nm">{c.name}</span>
                </div>
              ))}
            </div>
            <div className="win-lane tall">
              <div className="wclip audio" style={{ left: 0, width: "100%" }}>
                <svg viewBox="0 0 800 40" preserveAspectRatio="none">
                  <path d={wavePath(800, 40, 9, 4)} />
                </svg>
              </div>
            </div>
            <div ref={head} className="win-head" />
          </div>
        </div>
      </motion.div>
    </div>
  );
}
