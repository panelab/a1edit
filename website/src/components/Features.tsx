import { useState } from "react";
import {
  AiMagicIcon,
  AudioWave01Icon,
  ColorsIcon,
  DashboardSpeed02Icon,
  FavouriteIcon,
  Scissor01Icon,
  TextFontIcon,
} from "@hugeicons/core-free-icons";
import { SPONSOR_URL } from "~/lib/links";
import { Icon } from "./Icon";
import { Shot } from "./Shot";

const FEATURES = [
  {
    icon: Scissor01Icon,
    title: "A timeline that feels right",
    body: "Ripple, roll, slip, slide and razor, with track targeting and sync locks right where your hands expect them.",
    src: "/shots/effects.webp?v=3",
    alt: "The Effects workspace: the timeline, the Program Monitor and the Effects panel with animation presets and audio chains.",
  },
  {
    icon: ColorsIcon,
    title: "Color grading",
    body: "Lumetri Color with wheels, curves, HSL Secondary and LUTs, plus HDR and log footage that just looks right.",
    src: "/shots/color.webp?v=3",
    alt: "The Color workspace: Color Management, the Program Monitor and Lumetri Color wheels.",
  },
  {
    icon: DashboardSpeed02Icon,
    title: "Scopes you can trust",
    body: "Waveform, vectorscope, RGB parade and histogram, updating live beside the Program Monitor.",
    src: "/shots/scopes.webp?v=3",
    alt: "The Color Scopes workspace: a luma waveform beside the Program Monitor and the Lumetri Color controls.",
  },
  {
    icon: AudioWave01Icon,
    title: "Mix audio properly",
    body: "Track and clip mixers with automation, submixes, Essential Sound and loudness matching.",
    src: "/shots/audio.webp?v=3",
    alt: "The Audio workspace: the Audio Track Mixer with three tracks and the Mix bus, the Program Monitor and the timeline.",
  },
  {
    icon: TextFontIcon,
    title: "Titles and graphics",
    body: "Lower thirds, title cards and banners from Essential Graphics, or type straight onto the Program Monitor.",
    src: "/shots/graphics.webp?v=3",
    alt: "The Graphics workspace: Essential Graphics templates beside the Program Monitor and the timeline.",
  },
];

export function Features() {
  const [active, setActive] = useState(0);
  return (
    <section id="features" className="section" aria-labelledby="why-title">
      <p className="eyebrow eyebrow-rose">Made for editors</p>
      <h2 id="why-title" className="h2">
        What sets A1Edit apart?
      </h2>
      <div className="feat" role="tablist" aria-label="Features" aria-orientation="vertical">
        {FEATURES.map((f, i) => (
          <button
            key={f.title}
            type="button"
            role="tab"
            id={`feat-${i}`}
            aria-selected={active === i}
            aria-controls="feat-panel"
            className="feat-item"
            onClick={() => setActive(i)}
          >
            <span className="feat-title">
              <Icon icon={f.icon} size={17} />
              {f.title}
            </span>
            <span className="feat-body">{f.body}</span>
          </button>
        ))}
      </div>
      <Shot className="mt-6">
        <div id="feat-panel" role="tabpanel" aria-labelledby={`feat-${active}`} className="feat-stack">
          {FEATURES.map((f, i) => (
            <img
              key={f.src}
              src={f.src}
              width={1600}
              height={975}
              alt={active === i ? f.alt : ""}
              aria-hidden={active !== i}
              loading="lazy"
              decoding="async"
              className={active === i ? "is-on" : ""}
            />
          ))}
        </div>
      </Shot>
      <ul className="notes">
        <li className="note">
          <span className="feat-title">
            <Icon icon={AiMagicIcon} size={17} />
            AI that stays on your computer
          </span>
          <span className="feat-body">
            Select an object with one click and track it across frames, or remove a background. Nothing leaves your machine.
          </span>
        </li>
        <li className="note">
          <span className="feat-title">
            <Icon icon={FavouriteIcon} size={17} className="text-rose" />
            Free and open source
          </span>
          <span className="feat-body">
            MIT licensed and built in the open. If A1Edit saves you money,{" "}
            <a className="link" href={SPONSOR_URL}>
              consider sponsoring it
            </a>
            .
          </span>
        </li>
      </ul>
    </section>
  );
}
