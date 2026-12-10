import { useEffect, useRef } from "react";
import { motion, useScroll, useTransform } from "motion/react";
import { useReducedMotion } from "~/lib/hooks";
import { timecode } from "~/lib/timecode";

export type PrimaryDownload = { label: string; href: string; note: string };

export function Hero({ primary, version }: { primary: PrimaryDownload; version: string }) {
  const ref = useRef<HTMLElement>(null);
  const video = useRef<HTMLVideoElement>(null);
  const tc = useRef<HTMLSpanElement>(null);
  const reduced = useReducedMotion();
  const { scrollYProgress: p } = useScroll({ target: ref, offset: ["start start", "end start"] });

  const scale = useTransform(p, [0, 1], [1, 1.22]);
  const dark = useTransform(p, [0, 0.9], [0, 0.85]);
  const yA1 = useTransform(p, [0, 1], ["0%", "-38%"]);
  const yEdit = useTransform(p, [0, 1], ["0%", "-95%"]);
  const ySide = useTransform(p, [0, 1], ["0%", "-60%"]);
  const sideFade = useTransform(p, [0, 0.45], [1, 0]);
  const hudInset = useTransform(p, [0, 1], [0, 40]);
  const hudFade = useTransform(p, [0, 0.7], [1, 0]);

  // The HUD timecode follows the video, frame for frame.
  useEffect(() => {
    const v = video.current;
    if (!v) return;
    if (reduced) v.pause();
    else v.play().catch(() => {});
    let raf = 0;
    const tick = () => {
      if (tc.current) tc.current.textContent = timecode(v.currentTime);
      raf = requestAnimationFrame(tick);
    };
    raf = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(raf);
  }, [reduced]);

  const m = reduced ? undefined : true;
  return (
    <section ref={ref} id="top" className="hero" aria-labelledby="hero-title">
      <motion.div className="hero-media" style={m && { scale }}>
        <video
          ref={video}
          muted
          loop
          playsInline
          autoPlay={!reduced}
          preload="auto"
          poster="/media/poster.webp"
          aria-hidden="true"
          tabIndex={-1}
        >
          <source src="/media/demo-640.mp4" type="video/mp4" media="(max-width: 760px)" />
          <source src="/media/demo.mp4" type="video/mp4" />
        </video>
        <div className="hero-shade" />
      </motion.div>
      <motion.div className="hero-dark" style={{ opacity: m ? dark : 0 }} />

      <div className="letterbox top" />
      <div className="letterbox bottom" />

      <motion.div className="hud mono" aria-hidden="true" style={m && { opacity: hudFade, margin: hudInset }}>
        <span className="c tl" />
        <span className="c tr" />
        <span className="c bl" />
        <span className="c br" />
        <span className="cross" />
        <div className="hud-row t">
          <span className="rec">
            <span className="rec-dot" /> REC
          </span>
          <span className="hide-sm">A1 CAM · SC 01 / TAKE 1</span>
          <span>1920×1080 · 24 FPS</span>
        </div>
        <div className="hud-row b">
          <span>
            TC <span ref={tc}>00:00:00:00</span>
          </span>
          <span className="hide-sm">MORNING MILES / 5 KM</span>
          <span>{version}</span>
        </div>
      </motion.div>

      <h1 id="hero-title" className="hero-type" aria-label="A1Edit">
        <motion.span className="hero-word hero-a1" style={m && { y: yA1 }} aria-hidden="true">
          A1
        </motion.span>
        <motion.span className="hero-word hero-edit" style={m && { y: yEdit }} aria-hidden="true">
          Edit
        </motion.span>
      </h1>

      <motion.div className="hero-side" style={m && { y: ySide, opacity: sideFade }}>
        <p>
          A non-linear video editor, cut from scratch in C++ and Qt Quick. Free, MIT licensed, no account.
        </p>
        <div className="hero-ctas">
          <a className="btn btn-primary" href={primary.href}>
            <span className="bar" aria-hidden="true" />
            {primary.label}
          </a>
          <a className="btn btn-ghost" href="https://github.com/panelab/a1edit">
            Source
          </a>
        </div>
        <p className="meta mono">{primary.note}</p>
      </motion.div>
    </section>
  );
}
