import { AiMagicIcon, FavouriteIcon } from "@hugeicons/core-free-icons";
import { SPONSOR_URL } from "~/lib/links";
import { Icon } from "./Icon";
import { Shot } from "./Shot";

const CHAPTERS = [
  {
    title: "Editing",
    body: "Ripple, roll, slip, slide and razor, with track targeting and sync locks right where your hands expect them.",
    points: ["Insert and overwrite with In and Out", "Nested sequences and multicam", "Captions and markers"],
    src: "/shots/effects.webp?v=3",
    alt: "The Effects workspace: the timeline, the Program Monitor and the Effects panel with animation presets and audio chains.",
  },
  {
    title: "Color",
    body: "Color wheels, curves, HSL Secondary and LUTs, plus HDR and log footage that just looks right.",
    points: ["Lumetri-style color, on the GPU", "Color management for log and HDR", "Save a grade as a .cube LUT"],
    src: "/shots/color.webp?v=3",
    alt: "The Color workspace: Color Management, the Program Monitor and Lumetri Color wheels.",
  },
  {
    title: "Scopes",
    body: "Waveform, vectorscope, RGB parade and histogram, updating live beside the Program Monitor.",
    points: ["Luma and RGB waveforms", "Vectorscope with a skin-tone line", "Live while you grade"],
    src: "/shots/scopes.webp?v=3",
    alt: "The Color Scopes workspace: a luma waveform beside the Program Monitor and the Lumetri Color controls.",
  },
  {
    title: "Audio",
    body: "Track and clip mixers with automation, submixes, Essential Sound and loudness matching.",
    points: ["Automation on every fader", "Submixes and audio effects", "Loudness matching for delivery"],
    src: "/shots/audio.webp?v=3",
    alt: "The Audio workspace: the Audio Track Mixer with three tracks and the Mix bus, the Program Monitor and the timeline.",
  },
  {
    title: "Titles and graphics",
    body: "Lower thirds, title cards and banners from Essential Graphics, or type straight onto the Program Monitor.",
    points: ["Templates to start from", "Shapes, strokes and shadows", "Rolls and crawls"],
    src: "/shots/graphics.webp?v=3",
    alt: "The Graphics workspace: Essential Graphics templates beside the Program Monitor and the timeline.",
  },
];

export function Chapters() {
  return (
    <section id="features" className="section prose" aria-labelledby="ch-title">
      <h2 id="ch-title" className="h2">
        What’s inside
      </h2>
      <p>Five workspaces, one editor. Each one is complete on its own, and they all share the same timeline.</p>
      <ol className="chapters">
        {CHAPTERS.map((c, i) => (
          <li key={c.title} className="chapter">
            <p className="chapter-n">Chapter {i + 1}</p>
            <h3 className="chapter-title">{c.title}</h3>
            <p>{c.body}</p>
            <ul className="ticks">
              {c.points.map((p) => (
                <li key={p}>{p}</li>
              ))}
            </ul>
            <Shot>
              <img src={c.src} width={1600} height={975} alt={c.alt} loading="lazy" decoding="async" />
            </Shot>
          </li>
        ))}
      </ol>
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
