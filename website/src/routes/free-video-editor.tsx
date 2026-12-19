import { createFileRoute } from "@tanstack/react-router";
import { Landing } from "~/components/Landing";
import { SPONSOR_URL } from "~/lib/links";
import { VERSION_TAG } from "~/lib/version";
import { faqPage, pageHead, webPage } from "~/lib/meta";

const PATH = "/free-video-editor";
const TITLE = "Free Video Editor with No Watermark · A1Edit";
const DESCRIPTION =
  "A1Edit is a free video editor for Linux, Windows and macOS with no watermark, no account and no trial. Multitrack editing, color grading and audio mixing.";
const CRUMB = "Free video editor";

const FAQ: [string, string][] = [
  [
    "Does A1Edit put a watermark on exported videos?",
    "No. Exports from A1Edit never carry a watermark, at any resolution or length, and there is no paid version that removes one.",
  ],
  [
    "Is there a paid version or a trial?",
    "No. There is one version, it is free, and every feature is in it. A1Edit is MIT licensed and funded by sponsors, not by upgrades.",
  ],
  [
    "Do I need to create an account?",
    "No. A1Edit has no accounts, no sign-in and no telemetry. Download it, install it and start editing.",
  ],
  [
    "Can I use A1Edit for commercial work?",
    "Yes. The MIT license lets you use A1Edit for any project, including paid client work and monetized videos.",
  ],
];

export const Route = createFileRoute("/free-video-editor")({
  head: () => pageHead(PATH, TITLE, DESCRIPTION, [...webPage(PATH, TITLE, DESCRIPTION, CRUMB), faqPage(PATH, FAQ)]),
  component: Page,
});

function Page() {
  return (
    <Landing
      path={PATH}
      crumb={CRUMB}
      title="A free video editor with no watermark"
      lede="A1Edit is a complete video editor that costs nothing, for Linux, Windows and macOS. No account, no subscription, no trial period, no export limits and no watermark on what you make."
      shot={{
        src: "/shots/effects.webp?v=3",
        width: 1600,
        height: 975,
        alt: "A1Edit's Effects workspace: the timeline, the Program Monitor and the Effects panel.",
      }}
      faq={FAQ}
    >
      <h2>What "free" means here</h2>
      <ul>
        <li>
          <strong>Free for good.</strong> A1Edit is released under the MIT license. The source code is public on GitHub,
          and nobody can take the free version away.
        </li>
        <li>
          <strong>Every feature.</strong> There is no "Pro" tier. Color grading, the audio mixers, titles, AI background
          removal and every export format are in the one download.
        </li>
        <li>
          <strong>No watermark and no limits.</strong> Export at any resolution and any length, to H.264, H.265, AV1,
          VP9, ProRes or DNxHR.
        </li>
        <li>
          <strong>No account.</strong> The app has no sign-in, no telemetry and no automatic update checks. Your
          projects and footage stay on your computer.
        </li>
      </ul>

      <h2>What you can do with it</h2>
      <ul>
        <li>
          <strong>Edit:</strong> a multitrack timeline with ripple, roll, slip, slide and razor tools, markers, nested
          sequences, multi-camera editing and captions.
        </li>
        <li>
          <strong>Grade color:</strong> Lumetri Color with wheels, curves, HSL Secondary and LUTs, checked on a
          waveform, vectorscope, RGB parade and histogram.
        </li>
        <li>
          <strong>Mix audio:</strong> track and clip mixers with automation, submixes, Essential Sound, loudness
          matching and voice-over recording.
        </li>
        <li>
          <strong>Add titles:</strong> lower thirds, title cards and rolling credits from Essential Graphics, or type
          straight onto the Program Monitor.
        </li>
        <li>
          <strong>Use AI tools offline:</strong> select an object with one click and track it, or remove a
          background. The models run on your own CPU or NVIDIA GPU.
        </li>
        <li>
          <strong>Export fast:</strong> hardware encoders are used where your GPU has them, and the export uses the
          same renderer as the preview.
        </li>
      </ul>

      <h2>Runs on the computer you have</h2>
      <p>
        A1Edit runs on Linux (x86_64 and ARM64), Windows 10 and 11 (x64 and ARM64), and macOS on Apple Silicon and Intel. It
        decodes video on the GPU where it can and falls back to multithreaded software decoding, so it stays usable on
        older machines with few cores.
      </p>

      <h2>How it stays free</h2>
      <p>
        A1Edit has no investors and no ads. Build machines, code signing and development time are paid for by{" "}
        <a href={SPONSOR_URL}>sponsors on GitHub</a>. If A1Edit saves you the cost of a subscription, a sponsorship
        keeps it going.
      </p>
      <p>
        A1Edit is in public beta; the current release is {VERSION_TAG}. Keep backups of important projects, and{" "}
        <a href="https://github.com/panelab/a1edit/issues">report any bugs you find</a>.
      </p>
    </Landing>
  );
}
