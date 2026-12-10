import { Download04Icon } from "@hugeicons/core-free-icons";
import { Icon } from "./Icon";
import { Shot } from "./Shot";

export type PrimaryDownload = { label: string; href: string; note: string; tag: string };

export function Hero({ primary }: { primary: PrimaryDownload }) {
  return (
    <section id="top" className="hero" aria-labelledby="hero-title">
      <p className="eyebrow">Introducing A1Edit {primary.tag}</p>
      <h1 id="hero-title" className="hero-title">
        Video editing, free for everyone.
      </h1>
      <p className="hero-sub">
        A complete, professional video editor for Linux, Windows and macOS. No account, no subscription, no watermark.
      </p>
      <a className="btn btn-primary" href={primary.href}>
        {primary.label}
        <Icon icon={Download04Icon} size={17} />
      </a>
      <p className="hero-note">{primary.note}</p>
      <Shot className="hero-frame">
        <picture>
          <source type="image/webp" srcSet="/shots/hero-1200.webp 1200w, /shots/hero.webp 2000w" sizes="(max-width: 940px) 100vw, 900px" />
          <img
            src="/shots/hero.webp"
            width={2000}
            height={1255}
            alt="A1Edit editing a sequence: the Source and Program monitors, Effect Controls with Motion and Opacity, the Project panel and a timeline with one video and one audio clip."
            fetchPriority="high"
            decoding="async"
          />
        </picture>
      </Shot>
    </section>
  );
}
