import { useEffect, useRef, useState } from "react";
import { motion, useScroll, useTransform } from "motion/react";
import { Pic } from "./Pic";
import { Reveal } from "./Reveal";
import { Slate } from "./Slate";
import { useInView, useReducedMotion } from "~/lib/hooks";

/** Moves its child against the scroll for a little depth. */
function Drift({ children, amount = 60, className = "" }: { children: React.ReactNode; amount?: number; className?: string }) {
  const ref = useRef<HTMLDivElement>(null);
  const reduced = useReducedMotion();
  const { scrollYProgress } = useScroll({ target: ref, offset: ["start end", "end start"] });
  const y = useTransform(scrollYProgress, [0, 1], [amount, -amount]);
  return (
    <motion.div ref={ref} className={className} style={reduced ? undefined : { y }}>
      {children}
    </motion.div>
  );
}

/* SC 04: editing. Tools as keycaps you can hover. */
const TOOLS: { name: string; key?: string; does: string }[] = [
  { name: "Selection", key: "V", does: "Picks, moves and trims clips." },
  { name: "Track Select", key: "A", does: "Grabs everything from the click onward." },
  { name: "Ripple", key: "B", does: "Trims an edit and closes the gap behind it." },
  { name: "Roll", key: "N", does: "Moves a cut between two clips. Length stays put." },
  { name: "Rate Stretch", does: "Changes a clip's speed by dragging its end." },
  { name: "Razor", key: "C", does: "Cuts a clip in two where you click." },
  { name: "Slip", key: "Y", does: "Shifts the footage inside a clip. The clip stays put." },
  { name: "Slide", does: "Moves a clip and trims its neighbors to fit." },
  { name: "Pen", does: "Draws keyframes and shapes." },
  { name: "Hand", key: "H", does: "Pans the timeline." },
  { name: "Zoom", does: "Zooms the timeline in and out." },
  { name: "Type", does: "Types a title straight onto the Program monitor." },
];

export function Editing() {
  const [tool, setTool] = useState(2);
  return (
    <section id="edit" className="scene" aria-labelledby="edit-title">
      <div className="mx-auto max-w-[1400px]">
        <Slate sc={4} label="Edit" />
        <h2 id="edit-title" className="big mt-6 max-w-[11em]">
          Twelve tools. <span className="serif">Most</span> are one key away.
        </h2>

        <div className="mt-12 flex flex-wrap gap-2.5" role="group" aria-label="Timeline tools">
          {TOOLS.map((t, i) => (
            <button
              key={t.name}
              type="button"
              className="chip"
              aria-pressed={i === tool}
              onMouseEnter={() => setTool(i)}
              onFocus={() => setTool(i)}
              onClick={() => setTool(i)}
            >
              <span className="k" aria-hidden="true">{t.key ?? "·"}</span>
              {t.name}
            </button>
          ))}
        </div>
        <p className="mt-6 text-[clamp(20px,2.2vw,30px)] tracking-tight font-medium min-h-[1.4em]" aria-live="polite">
          <span className="text-mute">{TOOLS[tool].name}.</span> {TOOLS[tool].does}
        </p>

        <div className="mt-16 grid gap-10 lg:grid-cols-[1fr_2.1fr] items-start">
          <div className="grid gap-6 lg:sticky lg:top-28">
            <p className="lede">
              Trim mode, sync locks, track targeting, markers, groups, nests, multicam, captions, adjustment layers and
              render previews. About <b>200 effects and transitions</b>, keyframed in Effect Controls.
            </p>
            <p className="lede">
              <b>Edit the transcript, and the timeline follows.</b> Filler words and long pauses come out in one pass.
            </p>
            <p className="fine">
              Several sequences per project, bins, subclips, proxies, autosave with crash recovery, and AAF, XML, EDL and
              ALE to trade timelines with other editors.
            </p>
          </div>
          <Drift amount={40}>
            <Reveal className="wipe shot">
              <Pic
                name="effects"
                widths={[900, 1600]}
                w={1600}
                h={708}
                sizes="(max-width: 1024px) 92vw, 900px"
                alt="Effect Controls with position, scale and opacity keyframes next to the Program monitor showing the runner and the STRIDE title."
              />
            </Reveal>
          </Drift>
        </div>
      </div>
    </section>
  );
}

/* SC 05: color. A wheel you can drag over a still, and the real Color workspace. */
export function Color() {
  const ref = useRef<HTMLElement>(null);
  const reduced = useReducedMotion();
  const { scrollYProgress } = useScroll({ target: ref, offset: ["start end", "end start"] });
  const spin = useTransform(scrollYProgress, [0, 1], [-50, 50]);
  const wheelRef = useRef<HTMLDivElement>(null);
  const [puck, setPuck] = useState({ x: 0.18, y: -0.22 });

  const moveTo = (cx: number, cy: number) => {
    const r = wheelRef.current!.getBoundingClientRect();
    let x = (cx - r.left) / r.width - 0.5;
    let y = (cy - r.top) / r.height - 0.5;
    const d = Math.hypot(x, y);
    if (d > 0.46) {
      x = (x / d) * 0.46;
      y = (y / d) * 0.46;
    }
    setPuck({ x: x * 2, y: y * 2 });
  };
  const hue = ((Math.atan2(puck.y, puck.x) * 180) / Math.PI + 360) % 360;
  const amt = Math.min(1, Math.hypot(puck.x, puck.y) / 0.92);
  // The conic wheel starts red at 3 o'clock and runs clockwise.
  const tint = `hsl(${hue} 90% 55% / ${(amt * 0.55).toFixed(3)})`;

  const onKey = (e: React.KeyboardEvent) => {
    const d = e.shiftKey ? 0.15 : 0.05;
    const m: Record<string, [number, number]> = { ArrowLeft: [-d, 0], ArrowRight: [d, 0], ArrowUp: [0, -d], ArrowDown: [0, d] };
    const v = m[e.key];
    if (!v) return;
    e.preventDefault();
    setPuck((p) => {
      let x = p.x + v[0];
      let y = p.y + v[1];
      const dd = Math.hypot(x, y);
      if (dd > 0.92) {
        x = (x / dd) * 0.92;
        y = (y / dd) * 0.92;
      }
      return { x, y };
    });
  };

  return (
    <section ref={ref} id="color" className="scene overflow-clip" aria-labelledby="color-title">
      <motion.div
        aria-hidden="true"
        className="hidden lg:block absolute -left-[24vw] top-[4%] w-[72vw] max-w-[1000px] aspect-square opacity-60 pointer-events-none"
        style={reduced ? undefined : { rotate: spin }}
      >
        <div className="ring absolute inset-0" />
        <div className="ring-ticks" />
      </motion.div>
      <div className="relative mx-auto max-w-[1400px] grid gap-14 lg:grid-cols-[1fr_1fr] items-center">
        <div>
          <Slate sc={5} label="Color" />
          <h2 id="color-title" className="big mt-6">
            The whole grade, <span className="serif">one</span> LUT.
          </h2>
          <p className="lede mt-8">
            Basic correction, looks and LUTs, curves, wheels, HSL secondaries, vignette, shot matching and scopes collapse
            into <b>one 3D LUT on the GPU</b>. HDR and log footage tone-map to the sequence. Masks track on color and on
            most video effects.
          </p>

          <div className="mt-12 flex items-center gap-8">
            <div
              ref={wheelRef}
              className="wheel relative w-[150px] shrink-0"
              onPointerDown={(e) => {
                (e.target as HTMLElement).setPointerCapture?.(e.pointerId);
                moveTo(e.clientX, e.clientY);
              }}
              onPointerMove={(e) => e.buttons && moveTo(e.clientX, e.clientY)}
              style={{ touchAction: "none" }}
            >
              <span className="wheel-ring" />
              <span
                className="puck"
                role="slider"
                tabIndex={0}
                aria-label="Balance wheel. Arrow keys move it."
                aria-valuetext={`hue ${Math.round(hue)} degrees, amount ${Math.round(amt * 100)} percent`}
                onKeyDown={onKey}
                style={{ left: `${50 + puck.x * 50}%`, top: `${50 + puck.y * 50}%` }}
              />
            </div>
            <p className="fine max-w-[16em]">
              Drag the puck. It's a toy wheel tinting a still. The real ones live in the Color workspace.
            </p>
          </div>
        </div>

        <div className="relative">
          <Reveal className="wipe from-bottom shot relative">
            <Pic name="runner" widths={[800, 1600]} w={1600} h={900} sizes="(max-width: 1024px) 92vw, 680px" alt="A runner in a purple vest on a sunny playing field." />
            <span aria-hidden="true" className="absolute inset-0" style={{ background: tint, mixBlendMode: "color" }} />
            <span className="absolute left-3 bottom-3 mono text-[11px] bg-black/60 px-2 py-1 rounded">
              BALANCE {Math.round(hue)}° · {Math.round(amt * 100)}%
            </span>
          </Reveal>
          <Drift amount={70} className="relative -mt-16 ml-[18%] w-[82%]">
            <Reveal className="wipe shot">
              <Pic
                name="color"
                widths={[900, 1600]}
                w={1600}
                h={1635}
                sizes="(max-width: 1024px) 76vw, 560px"
                alt="The Color workspace: the Program monitor over a row of controls for contrast, exposure, temperature, balance, saturation and color shifts."
              />
            </Reveal>
          </Drift>
        </div>
      </div>
    </section>
  );
}

/* SC 06: AI masking, next release. The one measured number, raced. */
export function Mask() {
  const ref = useRef<HTMLDivElement>(null);
  const seen = useInView(ref, 0.4, true);
  return (
    <section id="mask" className="scene" aria-labelledby="mask-title">
      <div className="mx-auto max-w-[1400px]">
        <div className="flex flex-wrap items-center gap-4">
          <Slate sc={6} label="Mask" />
          <span className="mono text-[11px] px-2.5 py-1.5 rounded-full text-rec shadow-[inset_0_0_0_1px_rgb(255_77_61/0.5)]">
            NEXT RELEASE · NOT IN v0.2.0
          </span>
        </div>
        <h2 id="mask-title" className="mt-8 text-[clamp(48px,9vw,156px)] leading-[0.88] tracking-[-0.05em] font-bold max-w-[10em]">
          Point. It turns <span className="text-rec">red.</span>
          <br />
          <span className="serif">Click.</span> It's masked.
        </h2>

        <div className="mt-16 grid gap-12 lg:grid-cols-[1.25fr_1fr]">
          <div className="relative">
            <Reveal className="wipe shot relative">
              <Pic name="silhouette" widths={[800, 1600]} w={1600} h={900} sizes="(max-width: 1024px) 92vw, 760px" alt="A black-and-white silhouette of a runner against a bright sky." />
            </Reveal>
            <p className="fine mt-4 max-w-[38em]">
              The Object Mask tool previews the object under the pointer and a click masks it. MobileSAM knows objects:
              click a shirt and get the person. Drag a box to mask a group, then fix edges with the Add and Subtract
              brushes. AI Shape tracking finds the outline again on every frame, as one undo step.
            </p>
          </div>

          <div ref={ref} className="flex flex-col gap-10">
            <div>
              <p className="mono text-[12px] text-mute">AI SHAPE TRACKING · 1080p CLIP · RTX 2060 SUPER · PER FRAME</p>
              <div className="mt-5 grid gap-4">
                {[
                  { label: "CPU", ms: 1257, text: "1,257 ms" },
                  { label: "CUDA", ms: 250, text: "≈ 250 ms" },
                ].map((r) => (
                  <div key={r.label} className="grid grid-cols-[52px_1fr] items-center gap-3">
                    <span className="mono text-[12px] text-mute">{r.label}</span>
                    <div className="relative h-11 rounded bg-white/[0.04] overflow-hidden">
                      <div
                        className="absolute inset-y-0 left-0 rounded"
                        style={{
                          width: seen ? `${(r.ms / 1257) * 100}%` : "0%",
                          background: r.label === "CUDA" ? "var(--brand)" : "#2c2c31",
                          transition: `width ${(r.ms / 1257) * 1.6 + 0.3}s cubic-bezier(.2,.8,.2,1)`,
                        }}
                      />
                      <span className="absolute left-3 top-1/2 -translate-y-1/2 mono text-[13px] font-semibold">{r.text}</span>
                    </div>
                  </div>
                ))}
              </div>
              <p className="mt-4 text-[clamp(28px,3vw,44px)] font-bold tracking-tight">
                About <span className="serif font-normal">5×</span> faster on CUDA.
              </p>
            </div>

            <dl className="grid grid-cols-[auto_1fr] gap-x-6 gap-y-3 text-[15px]">
              <dt className="mono text-[12px] text-mute pt-0.5">ANY SUBJECT</dt>
              <dd>BiRefNet-lite</dd>
              <dt className="mono text-[12px] text-mute pt-0.5">PERSON (VIDEO)</dt>
              <dd>Robust Video Matting</dd>
              <dt className="mono text-[12px] text-mute pt-0.5">PERSON (FAST)</dt>
              <dd>MODNet</dd>
              <dt className="mono text-[12px] text-mute pt-0.5">CLICKED OBJECT</dt>
              <dd>MobileSAM</dd>
            </dl>
            <p className="fine">
              Four models behind Remove Background. Each is an optional download checked by SHA-256 and runs locally with
              ONNX Runtime, on NVIDIA GPUs through CUDA. Nothing leaves the machine.
            </p>
          </div>
        </div>
      </div>
    </section>
  );
}

/* SC 07: audio. Meters that move while they're on screen. */
const CHANNELS = ["A1", "A2", "A3", "MIX L", "MIX R"];

function Meters() {
  const ref = useRef<HTMLDivElement>(null);
  const on = useInView(ref, 0.1);
  const reduced = useReducedMotion();
  useEffect(() => {
    const root = ref.current;
    if (!root || !on) return;
    const fills = Array.from(root.querySelectorAll<HTMLElement>(".fill"));
    const peaks = Array.from(root.querySelectorAll<HTMLElement>(".peak"));
    const level = fills.map(() => 0.2);
    const peak = fills.map(() => 0);
    const hold = fills.map(() => 0);
    if (reduced) {
      fills.forEach((f, i) => (f.style.transform = `scaleY(${[0.62, 0.48, 0.35, 0.7, 0.68][i]})`));
      return;
    }
    let raf = 0;
    let t0 = performance.now();
    const tick = (now: number) => {
      const t = (now - t0) / 1000;
      fills.forEach((f, i) => {
        const beat = Math.pow(Math.max(0, Math.sin(t * Math.PI * 2 * 1.05 + i * 0.4)), 6);
        const target = Math.min(0.98, 0.3 + 0.25 * Math.abs(Math.sin(t * (0.9 + i * 0.37))) + 0.35 * beat + Math.random() * 0.08 - (i === 2 ? 0.15 : 0));
        level[i] += (target - level[i]) * (target > level[i] ? 0.55 : 0.12);
        f.style.transform = `scaleY(${level[i].toFixed(3)})`;
        if (level[i] >= peak[i]) {
          peak[i] = level[i];
          hold[i] = now;
        } else if (now - hold[i] > 700) peak[i] = Math.max(level[i], peak[i] - 0.01);
        peaks[i].style.transform = `translateY(${(-peak[i] * root.querySelector<HTMLElement>(".meter")!.clientHeight).toFixed(1)}px)`;
      });
      raf = requestAnimationFrame(tick);
    };
    raf = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(raf);
  }, [on, reduced]);
  return (
    <div ref={ref} className="flex gap-3" aria-hidden="true">
      {CHANNELS.map((c, i) => (
        <div key={c} className={i === 3 ? "ml-4" : ""}>
          <div className="meters" style={{ height: "min(300px, 40vh)" }}>
            <div className="meter">
              <div className="fill" style={{ transform: "scaleY(0.2)" }} />
              <div className="peak" />
            </div>
          </div>
          <div className="meter-lab">{c}</div>
        </div>
      ))}
    </div>
  );
}

const MODES = [
  { id: "Read", text: "Plays the automation back. Hands off." },
  { id: "Latch", text: "Writes once you touch a control and holds the last value." },
  { id: "Touch", text: "Writes while you hold a control, then glides back." },
  { id: "Write", text: "Writes from the moment playback starts." },
];

export function Audio() {
  const [mode, setMode] = useState(0);
  return (
    <section id="audio" className="scene" aria-labelledby="audio-title">
      <div className="mx-auto max-w-[1400px]">
        <div className="grid gap-12 lg:grid-cols-[auto_1fr] items-end">
          <Meters />
          <div className="lg:pl-10">
            <Slate sc={7} label="Audio" />
            <h2 id="audio-title" className="big mt-6">
              Mixed a quarter second <span className="serif">ahead.</span>
            </h2>
            <p className="lede mt-8">
              Audio mixes on its own thread, 250 ms in front of the picture, so a heavy frame never drops a sample. Track
              and clip mixers, submixes, sends, five inserts per track, a Mix track, Essential Sound, loudness matching
              and voice-over recording.
            </p>
          </div>
        </div>

        <div className="mt-14 flex flex-wrap items-center gap-x-6 gap-y-4">
          <span className="mono text-[12px] text-mute">AUTOMATION</span>
          <div className="tabs" role="radiogroup" aria-label="Automation mode">
            {MODES.map((m, i) => (
              <button key={m.id} type="button" role="radio" aria-checked={i === mode} aria-selected={i === mode} className="tab" onClick={() => setMode(i)}>
                {m.id}
              </button>
            ))}
          </div>
          <p className="text-[17px]" aria-live="polite">{MODES[mode].text}</p>
        </div>

        <Drift amount={50} className="mt-14">
          <Reveal className="wipe shot">
            <Pic
              name="audio"
              widths={[900, 1600]}
              w={1600}
              h={551}
              sizes="(max-width: 1440px) 92vw, 1400px"
              alt="The Audio Track Mixer with faders, pan knobs and meters, the Program monitor, and Essential Sound with loudness, duration and ducking controls."
            />
          </Reveal>
        </Drift>
        <p className="fine mt-4">The mixer is stereo today. 5.1 and multichannel mixing aren't built yet.</p>
      </div>
    </section>
  );
}

/* SC 08: graphics and titles. A crawl, because roll and crawl are features. */
const GFX = ["Text", "Shapes", "Images", "Video layers", "Layer groups", "Responsive design", "Text styles", "Roll", "Crawl", "Templates", "Type on the monitor"];

export function Graphics() {
  return (
    <section id="graphics" className="scene !px-0" aria-labelledby="gfx-title">
      <div className="px-[var(--gutter)] mx-auto max-w-[1400px] grid gap-12 lg:grid-cols-[1.6fr_1fr] items-center">
        <Drift amount={50} className="order-2 lg:order-1">
          <Reveal className="wipe shot">
            <Pic
              name="titles"
              widths={[900, 1600]}
              w={1600}
              h={793}
              sizes="(max-width: 1024px) 92vw, 840px"
              alt="A STRIDE title selected on the Program monitor with alignment tools, and Essential Graphics listing its two text layers, colors and sizes."
            />
          </Reveal>
        </Drift>
        <div className="order-1 lg:order-2">
          <Slate sc={8} label="Titles" />
          <h2 id="gfx-title" className="big mt-6">
            Type on the <span className="serif">picture.</span>
          </h2>
          <p className="lede mt-8">
            Click the Program monitor and type. Text, shapes, images and video sit as layers in one graphic, with groups,
            styles and responsive timing that keeps intros and outros intact when you trim.
          </p>
        </div>
      </div>
      <div className="mt-20 overflow-hidden border-y border-[var(--line)] py-6" aria-hidden="true">
        <div className="crawl">
          {[0, 1].map((k) => (
            <div key={k} className="flex shrink-0">
              {GFX.map((g, i) => (
                <span key={g} className={`px-8 text-[clamp(32px,4.5vw,64px)] tracking-tight whitespace-nowrap ${i % 2 ? "serif text-mute" : "font-bold"}`}>
                  {g}
                </span>
              ))}
            </div>
          ))}
        </div>
      </div>
      <p className="sr-only">Graphics features: {GFX.join(", ")}.</p>
    </section>
  );
}
