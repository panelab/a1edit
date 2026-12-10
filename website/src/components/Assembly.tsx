import { useRef, useState } from "react";
import { motion, useMotionValueEvent, useScroll, useTransform, type MotionValue } from "motion/react";
import { useReducedMotion } from "~/lib/hooks";
import { Slate } from "./Slate";

const W = 3360;
const H = 2100;

type PanelDef = {
  id: string;
  rect: [number, number, number, number];
  widths: [number, number];
  from: { x: number; y: number; z: number; rx: number; ry: number; rz: number };
  caption: string;
};

// Crop rectangles measured on the 3360x2100 Edit workspace screenshot, in
// the order the panels fly in.
const PANELS: PanelDef[] = [
  { id: "program", rect: [1427, 59, 1925, 1001], widths: [577, 1155], from: { x: 42, y: -34, z: -1400, rx: -18, ry: -42, rz: -6 }, caption: "Program monitor. What plays here is what exports." },
  { id: "source", rect: [8, 59, 1411, 1001], widths: [423, 846], from: { x: -38, y: -40, z: -1200, rx: -24, ry: 38, rz: 7 }, caption: "Source monitor. Mark in with I, out with O, then a comma to insert." },
  { id: "bin", rect: [8, 1068, 840, 1024], widths: [252, 504], from: { x: -52, y: 26, z: -900, rx: 12, ry: 52, rz: -9 }, caption: "Project bin. Bins, subclips, proxies and several sequences per project." },
  { id: "timeline", rect: [943, 1068, 2305, 1024], widths: [691, 1383], from: { x: 18, y: 62, z: -800, rx: 48, ry: -12, rz: 4 }, caption: "Timeline. Titles, keyframes, waveforms, nests and multicam." },
  { id: "tools", rect: [855, 1068, 81, 1024], widths: [24, 48], from: { x: -8, y: 70, z: 300, rx: 0, ry: 0, rz: 90 }, caption: "Twelve tools in one column. Ripple, roll, slip, slide, razor and the rest." },
  { id: "meters", rect: [3255, 1068, 97, 1024], widths: [29, 58], from: { x: 56, y: 30, z: 200, rx: 0, ry: -64, rz: 14 }, caption: "Meters with solo. Audio mixes a quarter second ahead, on its own thread." },
  { id: "menu", rect: [0, 0, 3360, 52], widths: [1008, 2016], from: { x: 0, y: -48, z: -600, rx: 70, ry: 0, rz: 0 }, caption: "Workspaces along the top: Edit, Color, Export. Every panel can move." },
];
const FINAL = "Assembled. Rearrange it, save it as a workspace, remap every key.";
const START = (i: number) => 0.04 + i * 0.1;
const SPAN = 0.22;

const ease = (k: number) => 1 - Math.pow(1 - k, 3);

function Panel({ def, i, p, still }: { def: PanelDef; i: number; p: MotionValue<number>; still: boolean }) {
  const [x, y, w, h] = def.rect;
  const k = useTransform(p, [START(i), START(i) + SPAN], [0, 1], { clamp: true });
  const transform = useTransform(k, (v) => {
    const r = 1 - ease(v);
    const f = def.from;
    return `translate3d(${f.x * r}vw, ${f.y * r}vh, ${f.z * r}px) rotateX(${f.rx * r}deg) rotateY(${f.ry * r}deg) rotateZ(${f.rz * r}deg)`;
  });
  const opacity = useTransform(k, [0, 0.35], [0, 1]);
  const filter = useTransform(k, (v) => {
    const b = (1 - ease(v)) * 12;
    return b < 0.2 ? "none" : `blur(${b.toFixed(1)}px)`;
  });
  const set = (ext: string) => def.widths.map((wd) => `/img/p-${def.id}-${wd}.${ext} ${wd}w`).join(", ");
  const sizes = `(max-width: 760px) ${Math.ceil((w / W) * 92)}vw, ${Math.ceil((w / W) * 1240)}px`;
  return (
    <motion.div
      className="panel"
      style={{
        left: `${(x / W) * 100}%`,
        top: `${(y / H) * 100}%`,
        width: `${(w / W) * 100}%`,
        height: `${(h / H) * 100}%`,
        ...(still ? {} : { transform, opacity, filter }),
      }}
    >
      <picture>
        <source type="image/avif" srcSet={set("avif")} sizes={sizes} />
        <img src={`/img/p-${def.id}-${def.widths[1]}.webp`} srcSet={set("webp")} sizes={sizes} alt="" loading="lazy" decoding="async" width={Math.round(w * 0.6)} height={Math.round(h * 0.6)} />
      </picture>
    </motion.div>
  );
}

export function Assembly() {
  const ref = useRef<HTMLElement>(null);
  const reduced = useReducedMotion();
  const { scrollYProgress: p } = useScroll({ target: ref, offset: ["start start", "end end"] });
  const [idx, setIdx] = useState(-1);

  const tilt = useTransform(p, [0, 0.9], [16, 0]);
  const scale = useTransform(p, [0, 0.9, 1], [0.9, 1, 1]);
  const floor = useTransform(p, [0.0, 0.3], [0, 1]);

  useMotionValueEvent(p, "change", (v) => {
    let i = -1;
    PANELS.forEach((_, k) => {
      if (v >= START(k) + 0.04) i = k;
    });
    if (v >= START(PANELS.length - 1) + SPAN + 0.02) i = PANELS.length;
    setIdx((cur) => (cur === i ? cur : i));
  });

  const shown = reduced ? PANELS.length : idx;
  const caption = shown < 0 ? "Scroll to cut it together." : shown >= PANELS.length ? FINAL : PANELS[shown].caption;
  const count = Math.max(0, Math.min(PANELS.length, shown + 1));

  return (
    <section ref={ref} id="assemble" className="asm" aria-labelledby="asm-title">
      <div className="asm-pin">
        <div className="asm-head">
          <div>
            <Slate sc={2} label="Assemble" />
            <h2 id="asm-title" className="mt-4">
              The editor <span className="serif font-normal">assembles</span> itself.
            </h2>
          </div>
          <p className="mono text-[12px] text-mute text-right hidden sm:block" aria-hidden="true">
            PANEL {String(count).padStart(2, "0")} / 07
            <br />
            3360 × 2100 · EDIT WORKSPACE
          </p>
        </div>

        <div className="asm-stage-wrap">
          <motion.div
            className="asm-stage"
            style={reduced ? undefined : { rotateX: tilt, scale }}
            role="img"
            aria-label="The A1Edit Edit workspace: Source and Program monitors on top, the project bin, tools, a timeline with titles, video clips and audio waveforms, and audio meters below."
          >
            <motion.div className="asm-floor" style={reduced ? undefined : { opacity: floor }}>
              {PANELS.map((d) => (
                <span
                  key={d.id}
                  className="guide"
                  style={{ left: `${(d.rect[0] / W) * 100}%`, top: `${(d.rect[1] / H) * 100}%`, width: `${(d.rect[2] / W) * 100}%`, height: `${(d.rect[3] / H) * 100}%` }}
                >
                  {d.rect[2] > 300 && d.rect[3] > 300 && <span>{d.id.toUpperCase()}</span>}
                </span>
              ))}
            </motion.div>
            {PANELS.map((d, i) => (
              <Panel key={d.id} def={d} i={i} p={p} still={reduced} />
            ))}
          </motion.div>
        </div>

        <div className="subtitle" aria-hidden="true">
          <span className="tag">
            <b>●</b> {shown >= 0 && shown < PANELS.length ? PANELS[shown].id.toUpperCase() : shown >= PANELS.length ? "PRINT" : "STANDBY"}
          </span>
          <p key={caption}>{caption}</p>
        </div>
        <ol className="sr-only">
          {PANELS.map((d) => (
            <li key={d.id}>{d.caption}</li>
          ))}
          <li>{FINAL}</li>
        </ol>
      </div>
    </section>
  );
}
