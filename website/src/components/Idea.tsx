import { useRef, useState } from "react";
import { motion, useMotionValueEvent, useScroll, useTransform } from "motion/react";
import { useReducedMotion } from "~/lib/hooks";
import { timecode } from "~/lib/timecode";
import { Slate } from "./Slate";

type Beat = { name: string; line: React.ReactNode; text: string };

const LEN = 6; // seconds per clip on this little timeline

/**
 * The idea, told as a four-clip sequence. Scrolling moves the playhead and
 * the monitor shows whichever clip sits under it, with a short dissolve.
 */
export function Idea({ version }: { version: string }) {
  const BEATS: Beat[] = [
    {
      name: "01_WHAT",
      text: "A non-linear video editor, written from scratch.",
      line: (
        <>
          A non-linear video editor, <span className="serif">written from scratch.</span>
        </>
      ),
    },
    {
      name: "02_HOW",
      text: "C++ and Qt, native on Linux, Windows and macOS.",
      line: (
        <>
          C++ and Qt. <span className="serif">Native</span> on Linux, Windows and macOS.
        </>
      ),
    },
    {
      name: "03_TERMS",
      text: "Free of cost and free of lock-in. MIT, no account, no subscription.",
      line: (
        <>
          Free of cost, <span className="serif">free of lock-in.</span> MIT, no account, no subscription.
        </>
      ),
    },
    {
      name: "04_STATUS",
      text: `A work in progress. ${version} is the current cut.`,
      line: (
        <>
          A work in progress. <span className="serif">{version}</span> is the current cut.
        </>
      ),
    },
  ];
  const DUR = BEATS.length * LEN;

  const ref = useRef<HTMLElement>(null);
  const reduced = useReducedMotion();
  const { scrollYProgress: p } = useScroll({ target: ref, offset: ["start start", "end end"] });
  const t = useTransform(p, [0.04, 0.96], [0, DUR], { clamp: true });
  const left = useTransform(t, (v) => `${(v / DUR) * 100}%`);
  const tcRef = useRef<HTMLSpanElement>(null);
  const [beat, setBeat] = useState(0);

  useMotionValueEvent(t, "change", (v) => {
    if (tcRef.current) tcRef.current.textContent = timecode(v);
    const b = Math.min(BEATS.length - 1, Math.floor(v / LEN));
    setBeat((cur) => (cur === b ? cur : b));
  });

  if (reduced) {
    return (
      <section id="idea" className="scene" aria-labelledby="idea-title">
        <div className="mx-auto max-w-[1100px]">
          <Slate sc={2} label="The idea" />
          <h2 id="idea-title" className="sr-only">
            The idea
          </h2>
          <ol className="mt-10 grid gap-8">
            {BEATS.map((b) => (
              <li key={b.name} className="idea-line">
                {b.line}
              </li>
            ))}
          </ol>
        </div>
      </section>
    );
  }

  return (
    <section ref={ref} id="idea" className="idea" aria-labelledby="idea-title">
      <div className="idea-pin">
        <div className="idea-inner">
          <div className="flex items-end justify-between gap-6">
            <Slate sc={2} label="The idea" />
            <p className="mono text-[12px] text-mute" aria-hidden="true">
              <span className="hidden sm:inline">PROGRAM · </span><span ref={tcRef}>00:00:00:00</span>
            </p>
          </div>
          <h2 id="idea-title" className="sr-only">
            The idea
          </h2>

          <div className="monitor" aria-hidden="true">
            <span className="c tl" />
            <span className="c tr" />
            <span className="c bl" />
            <span className="c br" />
            <span className="safe" />
            {BEATS.map((b, i) => (
              <p key={b.name} className={`idea-line ${i === beat ? "on" : ""}`}>
                {b.line}
              </p>
            ))}
          </div>
          <ol className="sr-only">
            {BEATS.map((b) => (
              <li key={b.name}>{b.text}</li>
            ))}
          </ol>

          <div className="mini-tl" aria-hidden="true">
            <div className="mini-ruler">
              {Array.from({ length: DUR + 1 }, (_, i) => (
                <i key={i} className={i % LEN === 0 ? "M" : ""} style={{ left: `${(i / DUR) * 100}%` }} />
              ))}
              <span className="mini-io" />
            </div>
            <div className="mini-lane">
              {BEATS.map((b, i) => (
                <div key={b.name} className={`mclip ${i === beat ? "on" : ""}`} style={{ left: `${(i / BEATS.length) * 100}%`, width: `calc(${100 / BEATS.length}% - 3px)` }}>
                  {b.name}
                </div>
              ))}
            </div>
            <motion.div className="mini-head" style={{ left }} />
          </div>
        </div>
      </div>
    </section>
  );
}
