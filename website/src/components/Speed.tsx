import { useRef } from "react";
import { motion, useScroll, useTransform } from "motion/react";
import { Slate } from "./Slate";
import { useReducedMotion } from "~/lib/hooks";

const STAGES = [
  {
    n: "4", unit: "decoders", title: "Decode", color: "#4a2fd6",
    body: "NVDEC on NVIDIA, VAAPI on Linux, VideoToolbox on macOS, D3D11VA on Windows. When the hardware refuses a stream, that one file falls back to multithreaded software decoding.",
  },
  {
    n: "16", unit: "-bit", title: "Upload", color: "#2f6fd6",
    body: "Frames upload as YUV and convert in shaders, decoded only as large as the monitor shows them. 10-bit and HDR ride in 16-bit textures.",
  },
  {
    n: "4", unit: "graphics APIs", title: "Composite", color: "#1f8f8a",
    body: "Scale, rotation, opacity, dissolves, color, effect passes, masks and blend modes, through Qt's RHI on Vulkan, Metal, Direct3D 11 or OpenGL.",
  },
  {
    n: "6", unit: "frames ahead", title: "Prefetch", color: "#9a4a16",
    body: "While it plays, a render thread stays six frames in front. While you scrub, it renders the latest request and drops the rest.",
  },
  {
    n: "1", unit: "renderer", title: "Export", color: "#7a2f8f",
    body: "Export runs the same renderer offscreen and pipes frames to FFmpeg, so what plays is what renders. No GPU? A software renderer runs the same math across every CPU core.",
  },
];

export function Speed() {
  const ref = useRef<HTMLElement>(null);
  const reduced = useReducedMotion();
  const { scrollYProgress: p } = useScroll({ target: ref, offset: ["start start", "end end"] });
  const head = useTransform(p, [0.05, 0.95], [0, 1]);
  // The track slides by its own width minus one viewport.
  const tx = useTransform(head, (v) => `calc(${(-v * 100).toFixed(3)}% + ${(v * 100).toFixed(3)}vw)`);
  const headLeft = useTransform(head, (h) => `${h * 100}%`);

  return (
    <section ref={ref} id="speed" className="speed" aria-labelledby="speed-title">
      <div className="speed-pin">
        <div className="px-[var(--gutter)] mb-10 flex flex-wrap items-end justify-between gap-6">
          <div>
            <Slate sc={9} label="Speed" />
            <h2 id="speed-title" className="mt-5 text-[clamp(36px,5vw,76px)] leading-[0.92] tracking-[-0.045em] font-bold">
              One frame, <span className="serif font-normal">five</span> stops.
            </h2>
          </div>
          <p className="fine max-w-[22em]">Every frame you see takes this route. Scroll to follow one through.</p>
        </div>
        <div className="speed-ruler" aria-hidden="true">
          <motion.div className="head" style={reduced ? { display: "none" } : { left: headLeft }} />
        </div>
        <motion.ol className="speed-track px-[var(--gutter)]" style={reduced ? { flexWrap: "wrap", width: "auto", rowGap: 64 } : { x: tx }}>
          {STAGES.map((s, i) => (
            <li key={s.title} className="stage">
              <div className="clipbar" style={{ background: s.color }}>
                {String(i + 1).padStart(2, "0")} {s.title.toUpperCase()}
              </div>
              <p className="num" aria-hidden="true">
                {s.n}
                <span className="serif text-[0.32em] tracking-[-0.02em] ml-2">{s.unit}</span>
              </p>
              <h3>
                {s.title}
                <span className="sr-only">: {s.n} {s.unit}</span>
              </h3>
              <p className="lede max-w-[30em]">{s.body}</p>
            </li>
          ))}
        </motion.ol>
      </div>
    </section>
  );
}
