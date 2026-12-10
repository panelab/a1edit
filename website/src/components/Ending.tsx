import { useRef } from "react";
import { motion, useScroll, useTransform } from "motion/react";
import { Slate } from "./Slate";
import { Pic } from "./Pic";
import { useReducedMotion } from "~/lib/hooks";

const FAQ: { q: string; a: React.ReactNode }[] = [
  { q: "Is it really free?", a: "Yes. MIT licensed, no account, no sign-in. The source is on GitHub." },
  {
    q: "What doesn't it do yet?",
    a: "The mixer is stereo, so 5.1 and multichannel mixing aren't built yet, and there are no cloud-only services. AI masking lands in the next release. About 1,300 of the 1,423 editing features I track work today.",
  },
  {
    q: "Can I bring a timeline from another editor?",
    a: "AAF, XML, EDL and ALE come in and go out. Shortcuts are remappable, with layout presets that will feel familiar.",
  },
  {
    q: "Does the AI send my footage anywhere?",
    a: "No. The models are optional downloads checked by SHA-256 and run locally with ONNX Runtime, on NVIDIA GPUs through CUDA.",
  },
  {
    q: "What does it export?",
    a: "H.264, H.265, AV1, VP9, ProRes, DNxHR, image sequences and audio formats, with hardware encoders, captions, markers and metadata.",
  },
  {
    q: "Which languages?",
    a: "English, German, Spanish, French, Japanese and Nepali. Panels and workspaces rearrange however you like.",
  },
  {
    q: "Who makes it?",
    a: (
      <>
        One developer,{" "}
        <a className="underline underline-offset-4" href="https://github.com/broisnischal">
          broisnischal
        </a>
        , writing C++ and Qt Quick from scratch, with over 1,000 automated unit and UI tests keeping it honest.
      </>
    ),
  },
];

export function Faq() {
  return (
    <section id="faq" className="scene" aria-labelledby="faq-title">
      <div className="mx-auto max-w-[1240px] grid gap-12 lg:grid-cols-[1fr_2fr]">
        <div>
          <Slate sc={13} label="Notes" />
          <h2 id="faq-title" className="big mt-6">
            Notes from <span className="serif">dailies.</span>
          </h2>
        </div>
        <div className="faq">
          {FAQ.map((f, i) => (
            <details key={f.q} name="faq">
              <summary>
                <span className="mono">NOTE {String(i + 1).padStart(2, "0")}</span>
                <span>{f.q}</span>
                <span className="pm" aria-hidden="true" />
              </summary>
              <p className="a">{f.a}</p>
            </details>
          ))}
        </div>
      </div>
    </section>
  );
}

const CREDITS: [string, React.ReactNode][] = [
  ["Directed by", <span className="serif text-[1.3em]">you</span>],
  ["Edited in", "A1Edit"],
  ["Written in", "C++ and Qt Quick"],
  ["Made by", "broisnischal"],
  ["Rendered on", "Vulkan, Metal, Direct3D 11, OpenGL"],
  ["Decoded by", "NVDEC, VAAPI, VideoToolbox, D3D11VA"],
  ["Exported through", "FFmpeg"],
  ["Audio mixed", "a quarter second ahead"],
  ["Tested by", "over 1,000 automated tests"],
  ["Subtitled in", "English, Deutsch, Español, Français, 日本語, नेपाली"],
  ["Footage", "Pexels"],
  ["License", "MIT"],
];

export function Credits({ downloadHref, downloadLabel }: { downloadHref: string; downloadLabel: string }) {
  const ref = useRef<HTMLElement>(null);
  const reduced = useReducedMotion();
  const { scrollYProgress } = useScroll({ target: ref, offset: ["start start", "end end"] });
  const y = useTransform(scrollYProgress, [0, 0.78], ["100vh", "-100%"]);
  const card = useTransform(scrollYProgress, [0.72, 0.86], [0, 1]);
  const cardY = useTransform(scrollYProgress, [0.72, 0.86], [30, 0]);

  return (
    <section ref={ref} id="end" className="credits" aria-labelledby="end-title">
      <div className="credits-pin">
        <div className="credits-bg" aria-hidden="true">
          <Pic name="skyline-runner" widths={[800, 1600]} w={1600} h={900} sizes="100vw" alt="" />
        </div>
        <div className="letterbox top" />
        <div className="letterbox bottom" />
        <motion.div className="credits-roll" style={reduced ? { position: "relative", paddingTop: "18vh" } : { y }}>
          <p className="mono text-[12px] text-mute mb-6">SC 14 / TAKE 1 · END CREDITS</p>
          <h2 id="end-title" className="text-[clamp(56px,10vw,150px)] leading-[0.85] tracking-[-0.06em] font-extrabold mb-24">
            A1<span className="serif font-normal tracking-[-0.03em]">Edit</span>
          </h2>
          <dl>
            {CREDITS.map(([k, v]) => (
              <div key={k} className="credit">
                <dt>{k.toUpperCase()}</dt>
                <dd>{v}</dd>
              </div>
            ))}
          </dl>
        </motion.div>
        <motion.div
          className="absolute inset-0 grid place-items-center text-center px-[var(--gutter)]"
          style={reduced ? { position: "relative", padding: "12vh var(--gutter) 18vh" } : { opacity: card, y: cardY }}
        >
          <div className="flex flex-col items-center gap-7">
            <p className="text-[clamp(40px,7vw,104px)] leading-[0.9] tracking-[-0.045em] font-bold">
              Your cut <span className="serif font-normal">next.</span>
            </p>
            <div className="flex flex-wrap justify-center gap-3">
              <a className="btn btn-primary" href={downloadHref}>
                <span className="bar" aria-hidden="true" />
                {downloadLabel}
              </a>
              <a className="btn btn-ghost" href="https://github.com/panelab/a1edit">
                Read the source
              </a>
            </div>
          </div>
        </motion.div>
      </div>
    </section>
  );
}

export function Footer() {
  const links: [string, string][] = [
    ["GitHub", "https://github.com/panelab/a1edit"],
    ["Releases", "https://github.com/panelab/a1edit/releases"],
    ["Changelog", "https://github.com/panelab/a1edit/blob/master/CHANGELOG.md"],
    ["Contributing", "https://github.com/panelab/a1edit/blob/master/CONTRIBUTING.md"],
    ["Security", "https://github.com/panelab/a1edit/blob/master/SECURITY.md"],
  ];
  return (
    <footer className="px-[var(--gutter)] pt-16 pb-24 md:pb-20 border-t border-[var(--line)]">
      <div className="mx-auto max-w-[1400px] flex flex-col md:flex-row gap-10 md:items-end justify-between">
        <div className="flex items-center gap-3">
          <img src="/icon.svg" width={40} height={40} alt="" />
          <div>
            <p className="font-semibold tracking-tight">A1Edit</p>
            <p className="fine">
              MIT License · Made by{" "}
              <a className="underline underline-offset-4 hover:text-ink" href="https://github.com/broisnischal">
                broisnischal
              </a>{" "}
              · Demo footage from Pexels
            </p>
          </div>
        </div>
        <nav aria-label="Project links">
          <ul className="flex flex-wrap gap-x-6 gap-y-2 text-[14px]">
            {links.map(([t, h]) => (
              <li key={t}>
                <a className="text-mute hover:text-ink" href={h}>
                  {t}
                </a>
              </li>
            ))}
          </ul>
        </nav>
      </div>
    </footer>
  );
}
