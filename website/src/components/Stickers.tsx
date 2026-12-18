import type { CSSProperties } from "react";
import {
  AudioWave01Icon,
  ColorsIcon,
  KeyframesDoubleIcon,
  PlayIcon,
  Scissor01Icon,
  TextFontIcon,
} from "@hugeicons/core-free-icons";
import { Icon } from "./Icon";

/** A closed path around (50, 50): radius r, rippled k times by amp. Built once at module load. */
function wavy(r: number, k: number, amp: number, steps = 96): string {
  let d = "";
  for (let i = 0; i < steps; i++) {
    const t = (i / steps) * Math.PI * 2;
    const rr = r + amp * Math.sin(k * t);
    d += `${i ? "L" : "M"}${(50 + rr * Math.cos(t)).toFixed(2)} ${(50 + rr * Math.sin(t)).toFixed(2)}`;
  }
  return d + "Z";
}

const BURST = wavy(40, 9, 7);
const FLOWER = wavy(41, 6, 5);
const BLOB = wavy(42, 3, 3.5);
const CLOUD =
  "M30 78a20 20 0 0 1-4-39.6A24 24 0 0 1 72 34a20 20 0 0 1 4 44Z M18 92a5 5 0 1 0 0.01 0Z M9 99a2.6 2.6 0 1 0 0.01 0Z";
const BUBBLE = "M50 10c23 0 41 15 41 34s-18 34-41 34c-5 0-10-.7-14-2L18 88l5-17C14 64 9 55 9 44 9 25 27 10 50 10Z";
const SQUIRCLE =
  "M50 8C82 8 92 18 92 50S82 92 50 92 8 82 8 50 18 8 50 8Z";

type Sticker = { shape: string; icon: Parameters<typeof Icon>[0]["icon"]; x: number; y: number; size: number; tilt: number; tone: number };

/* Positions are percentages of the cluster; size is a percentage of its width. */
const STICKERS: Sticker[] = [
  { shape: BURST, icon: Scissor01Icon, x: 4, y: 40, size: 21, tilt: -8, tone: 0 },
  { shape: FLOWER, icon: KeyframesDoubleIcon, x: 31, y: 4, size: 15, tilt: 6, tone: 1 },
  { shape: CLOUD, icon: PlayIcon, x: 27, y: 38, size: 27, tilt: 0, tone: 0 },
  { shape: BLOB, icon: ColorsIcon, x: 59, y: 0, size: 18, tilt: -4, tone: 1 },
  { shape: BUBBLE, icon: AudioWave01Icon, x: 72, y: 30, size: 26, tilt: 4, tone: 0 },
  { shape: SQUIRCLE, icon: TextFontIcon, x: 56, y: 60, size: 15, tilt: -10, tone: 1 },
];

/** The hero's grayscale stickers: the editing tools, each on its own soft shape. */
export function Stickers() {
  return (
    <div className="stickers" aria-hidden="true">
      {STICKERS.map((s, i) => (
        <span
          key={i}
          className="sticker"
          style={{ left: `${s.x}%`, top: `${s.y}%`, width: `${s.size}%`, "--tilt": `${s.tilt}deg`, "--i": i } as CSSProperties}
        >
          <svg viewBox="0 0 100 100">
            <path d={s.shape} className={s.tone ? "sticker-shape alt" : "sticker-shape"} />
          </svg>
          <Icon icon={s.icon} size={48} stroke={2} className="sticker-icon" />
        </span>
      ))}
    </div>
  );
}
