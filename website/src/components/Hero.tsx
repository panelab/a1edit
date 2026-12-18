import type { CSSProperties } from "react";
import { Download04Icon } from "@hugeicons/core-free-icons";
import { Icon } from "./Icon";
import { Stickers } from "./Stickers";
import { CopyCommand } from "./CopyCommand";

export type PrimaryDownload = { label: string; href: string; note: string; tag: string; install?: string };

const step = (i: number) => ({ "--i": i }) as CSSProperties;

export function Hero({ primary }: { primary: PrimaryDownload }) {
  return (
    <section id="top" className="hero" aria-labelledby="hero-title">
      <Stickers />
      <h1 id="hero-title" className="hero-title rise" style={step(2)}>
        Video editing that feels right, free for everyone.
      </h1>
      <p className="hero-sub rise" style={step(3)}>
        A complete editor for Linux, Windows and macOS. No account, no subscription, no watermark.
      </p>
      <div className="hero-actions rise" style={step(4)}>
        <a className="btn btn-primary" href={primary.href}>
          {primary.label}
          <Icon icon={Download04Icon} size={17} />
        </a>
      </div>
      <p className="hero-note rise" style={step(4)}>
        {primary.note}
      </p>
      {primary.install && (
        <div className="rise w-full" style={step(5)}>
          <CopyCommand cmd={primary.install} className="hero-cmd" />
        </div>
      )}
    </section>
  );
}
