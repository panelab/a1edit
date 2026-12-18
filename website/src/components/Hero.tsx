import { Download04Icon, GithubIcon } from "@hugeicons/core-free-icons";
import { GITHUB_URL } from "~/lib/links";
import { Icon } from "./Icon";
import { Shot } from "./Shot";
import { CopyCommand } from "./CopyCommand";

export type PrimaryDownload = { label: string; href: string; note: string; tag: string; install?: string };

export function Hero({ primary }: { primary: PrimaryDownload }) {
  return (
    <div className="hero-wrap">
    <section id="top" className="hero" aria-labelledby="hero-title">
      <p className="hero-badge rise">
        <i aria-hidden="true" />
        A1Edit {primary.tag} is out
      </p>
      <h1 id="hero-title" className="hero-title rise" style={{ "--i": 1 } as React.CSSProperties}>
        Video editing, free for everyone.
      </h1>
      <p className="hero-sub rise" style={{ "--i": 2 } as React.CSSProperties}>
        A complete, professional video editor for Linux, Windows and macOS. No account, no subscription, no watermark.
      </p>
      <div className="hero-actions rise" style={{ "--i": 3 } as React.CSSProperties}>
        <a className="btn btn-primary" href={primary.href}>
          {primary.label}
          <Icon icon={Download04Icon} size={17} />
        </a>
        <a className="btn btn-ghost" href={GITHUB_URL}>
          <Icon icon={GithubIcon} size={17} />
          View on GitHub
        </a>
      </div>
      <p className="hero-note rise" style={{ "--i": 3 } as React.CSSProperties}>{primary.note}</p>
      {primary.install && (
        <>
          <p className="hero-note mt-6">Or install from a terminal</p>
          <CopyCommand cmd={primary.install} className="hero-cmd" />
        </>
      )}
      <Shot className="hero-frame rise" style={{ "--i": 4 } as React.CSSProperties}>
        <img
            src="/shots/hero-1200.webp?v=3"
            srcSet="/shots/hero-1200.webp?v=3 1200w, /shots/hero.webp?v=3 2000w"
            sizes="(max-width: 1020px) 100vw, 980px"
            width={2000}
            height={1255}
            alt="A1Edit editing a sequence: the Source and Program monitors, Effect Controls with Motion and Opacity, the Project panel and a timeline with one video and one audio clip."
            fetchPriority="high"
          />
      </Shot>
    </section>
    </div>
  );
}
