import { useEffect, useRef } from "react";
import { motion, useScroll, useTransform } from "motion/react";
import { useReducedMotion } from "~/lib/hooks";
import { timecode } from "~/lib/timecode";
import { wavePath } from "~/lib/wave";

export type PrimaryDownload = { label: string; href: string; note: string };

const SPAN = 24; // seconds across the floor
const LOOP = 18; // real seconds for one sweep
const IN = 4;
const OUT = 18.5;

type Clip = { from: number; to: number; kind: "v" | "t" | "a"; label: string; hl?: boolean; seed?: number };
const LANES: { name: string; clips: Clip[] }[] = [
  { name: "V3", clips: [{ from: 14, to: 17.5, kind: "v", label: "B_ROLL_07" }] },
  { name: "V2", clips: [{ from: 1.5, to: 6, kind: "t", label: "TITLE" }, { from: 16, to: 21, kind: "t", label: "LOWER THIRD" }] },
  {
    name: "V1",
    clips: [
      { from: 0, to: 7.5, kind: "v", label: "A001_C003" },
      { from: 7.5, to: 12, kind: "v", label: "A001_C007", hl: true },
      { from: 12, to: 19, kind: "v", label: "A002_C001" },
      { from: 19, to: 24, kind: "v", label: "A002_C004" },
    ],
  },
  { name: "A1", clips: [{ from: 0, to: 24, kind: "a", label: "score.wav", seed: 7 }] },
  { name: "A2", clips: [{ from: 3, to: 9, kind: "a", label: "room.wav", seed: 3 }, { from: 13, to: 20.5, kind: "a", label: "vo.wav", seed: 11 }] },
];

const pct = (s: number) => `${(s / SPAN) * 100}%`;

function Floor({ headRef }: { headRef: React.RefObject<HTMLDivElement | null> }) {
  return (
    <div className="floor">
      <div className="floor-ruler">
        {Array.from({ length: SPAN * 2 + 1 }, (_, i) => (
          <i key={i} className={i % 4 === 0 ? "M" : ""} style={{ left: pct(i / 2) }} />
        ))}
        {Array.from({ length: SPAN / 2 }, (_, i) => (
          <b key={i} style={{ left: pct(i * 2) }}>
            {timecode(i * 2)}
          </b>
        ))}
        <span className="floor-io" style={{ left: pct(IN), width: pct(OUT - IN) }} />
      </div>
      {LANES.map((lane) => (
        <div key={lane.name} className="lane">
          {lane.clips.map((c) => (
            <div key={c.label + c.from} className={`fclip ${c.kind} ${c.hl ? "hl" : ""}`} style={{ left: pct(c.from), width: `calc(${pct(c.to - c.from)} - 3px)` }}>
              <span>{c.label}</span>
              {c.kind === "a" && (
                <svg viewBox="0 0 600 40" preserveAspectRatio="none">
                  <path d={wavePath(600, 40, c.seed ?? 5)} />
                </svg>
              )}
            </div>
          ))}
        </div>
      ))}
      <span className="floor-mark" style={{ left: pct(IN) }} />
      <span className="floor-mark" style={{ left: pct(OUT) }} />
      <div ref={headRef} className="floor-head" />
    </div>
  );
}

export function Hero({ primary, version }: { primary: PrimaryDownload; version: string }) {
  const ref = useRef<HTMLElement>(null);
  const head = useRef<HTMLDivElement>(null);
  const tc = useRef<HTMLSpanElement>(null);
  const reduced = useReducedMotion();
  const { scrollYProgress: p } = useScroll({ target: ref, offset: ["start start", "end start"] });

  const floorTilt = useTransform(p, [0, 1], [58, 72]);
  const floorY = useTransform(p, [0, 1], ["0%", "18%"]);
  const ruleY = useTransform(p, [0, 1], ["0%", "-30%"]);
  const yA1 = useTransform(p, [0, 1], ["0%", "-60%"]);
  const yEdit = useTransform(p, [0, 1], ["0%", "-140%"]);
  const ySide = useTransform(p, [0, 1], ["0%", "-90%"]);
  const fade = useTransform(p, [0, 0.5], [1, 0]);
  const hudInset = useTransform(p, [0, 1], [0, 36]);
  const dark = useTransform(p, [0.2, 1], [0, 0.8]);

  // The playhead sweeps the floor and the HUD reads its timecode.
  useEffect(() => {
    const h = head.current;
    if (!h) return;
    const set = (t: number) => {
      h.style.left = pct(t);
      if (tc.current) tc.current.textContent = timecode(t);
    };
    if (reduced) return set(9.5);
    let raf = 0;
    const t0 = performance.now();
    const tick = (now: number) => {
      const t = (((now - t0) / 1000 / LOOP) * SPAN) % SPAN;
      set(t);
      raf = requestAnimationFrame(tick);
    };
    raf = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(raf);
  }, [reduced]);

  const m = !reduced;
  return (
    <section ref={ref} id="top" className="hero" aria-labelledby="hero-title">
      <motion.div className="hero-horizon" aria-hidden="true" style={m ? { y: ruleY } : undefined}>
        {Array.from({ length: 97 }, (_, i) => (
          <i key={i} className={i % 8 === 0 ? "M" : ""} />
        ))}
      </motion.div>

      <motion.div className="floor-wrap" aria-hidden="true" style={m ? { y: floorY } : undefined}>
        <motion.div className="floor-tilt" style={m ? { rotateX: floorTilt } : undefined}>
          <Floor headRef={head} />
        </motion.div>
      </motion.div>
      <div className="hero-scrim" aria-hidden="true" />
      <motion.div className="hero-dark" style={{ opacity: m ? dark : 0 }} aria-hidden="true" />

      <div className="letterbox top" />
      <div className="letterbox bottom" />

      <motion.div className="hud mono" aria-hidden="true" style={m ? { opacity: fade, margin: hudInset } : undefined}>
        <span className="c tl" />
        <span className="c tr" />
        <span className="c bl" />
        <span className="c br" />
        <div className="hud-row t">
          <span className="rec">
            <span className="rec-dot" /> REC
          </span>
          <span className="hide-sm">SC 01 / TAKE 1</span>
          <span>1920×1080 · 24 FPS</span>
        </div>
        <div className="hud-row b">
          <span>
            TC <span ref={tc}>00:00:00:00</span>
          </span>
          <span className="hide-sm">
            <span className="text-rec">IN</span> {timecode(IN)} · <span className="text-rec">OUT</span> {timecode(OUT)}
          </span>
          <span>{version}</span>
        </div>
      </motion.div>

      <h1 id="hero-title" className="hero-type" aria-label="Edit freely.">
        <motion.span className="hero-a1" style={m ? { y: yA1 } : undefined} aria-hidden="true">
          Edit
        </motion.span>
        <motion.span className="hero-edit" style={m ? { y: yEdit } : undefined} aria-hidden="true">
          freely.
        </motion.span>
      </h1>

      <motion.div className="hero-side" style={m ? { y: ySide, opacity: fade } : undefined}>
        <p>A1Edit is the open-source alternative to the editor you use now: no account, no subscription.</p>
        <div className="hero-ctas">
          <a className="btn btn-primary" href={primary.href}>
            <span className="bar" aria-hidden="true" />
            {primary.label}
          </a>
          <a className="btn btn-ghost" href="https://github.com/panelab/a1edit">
            GitHub
          </a>
        </div>
        <p className="meta mono">{primary.note}</p>
      </motion.div>
    </section>
  );
}
