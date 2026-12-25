import { createFileRoute } from "@tanstack/react-router";
import { Landing } from "~/components/Landing";
import { SPONSOR_URL } from "~/lib/links";
import { VERSION_TAG } from "~/lib/version";
import { pageHead, webPage } from "~/lib/meta";

const PATH = "/free-video-editor";
const TITLE = "Free Video Editor with No Watermark · A1Edit";
const DESCRIPTION =
  "A1Edit is a free, open-source video editor for Linux, Windows and macOS with zero watermarks, no account, 200+ effects and 4K/8K GPU export.";
const CRUMB = "Free video editor";

const FAQ: [string, string][] = [
  [
    "Does A1Edit put a watermark on exported videos?",
    "No. Exports from A1Edit never carry a watermark, at any resolution or length, and there is no paid version that removes one.",
  ],
  [
    "Is there a paid version or a trial?",
    "No. There is one version, it is free, and every feature is in it. A1Edit is open source and funded by sponsors, not by upgrades.",
  ],
  [
    "Do I need to create an account?",
    "No. A1Edit has no accounts, no sign-in and no telemetry. Download it, install it and start editing.",
  ],
  [
    "Can I use A1Edit for commercial work?",
    "Yes. You can use A1Edit for any project, including paid client work and monetized videos.",
  ],
];

export const Route = createFileRoute("/free-video-editor")({
  head: () => pageHead(PATH, TITLE, DESCRIPTION, webPage(PATH, TITLE, DESCRIPTION, CRUMB)),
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
      <p>
        A1Edit costs $0 with no watermark, no resolution cap, no account requirement and no paid "Pro" tier. Every build
        ships with over 200 video and audio effects, 10-bit and HDR color management, 4K and 8K export, and 4 local AI
        masking and background-removal models that run offline on your machine.
      </p>
      <ul>
        <li>
          <strong>Free for good.</strong> A1Edit is open source (MIT or GPL-3.0-only for original code; GPLv3 for
          combined FFmpeg builds). The source code is public on GitHub, and nobody can take the free version away.
        </li>
        <li>
          <strong>Every feature included.</strong> There is no paywall. Color Studio, Video Scopes, Audio Track &amp;
          Clip mixers, VST3 &amp; OpenFX plug-ins, Graphics Studio, local AI masking and every export codec are in the
          one download.
        </li>
        <li>
          <strong>No watermark and no export limits.</strong> Export at 1080p, 4K or 8K at any duration to H.264,
          H.265, AV1, VP9, ProRes (including 4444 with alpha) or DNxHR.
        </li>
        <li>
          <strong>No account and no telemetry.</strong> Download, install and edit immediately. Your projects and media
          never leave your computer.
        </li>
      </ul>

      <h2>How A1Edit compares to other free video editors</h2>
      <div className="table-wrap">
        <table>
          <thead>
            <tr>
              <th scope="col">Feature</th>
              <th scope="col">A1Edit</th>
              <th scope="col">DaVinci Resolve (Free)</th>
              <th scope="col">Freemium editors (CapCut, Clipchamp)</th>
            </tr>
          </thead>
          <tbody>
            <tr>
              <th scope="row">Watermark</th>
              <td>Never</td>
              <td>None (Studio-only FX watermarked)</td>
              <td>Often on templates, effects or 4K</td>
            </tr>
            <tr>
              <th scope="row">Export resolution</th>
              <td>Unlimited (4K, 8K, 10-bit, HDR)</td>
              <td>Up to 4K 60 fps (8-bit H.264/H.265 on Windows/Linux)</td>
              <td>Often capped at 1080p without subscription</td>
            </tr>
            <tr>
              <th scope="row">Account required</th>
              <td>No</td>
              <td>Registration form to download</td>
              <td>Yes</td>
            </tr>
            <tr>
              <th scope="row">Source code</th>
              <td>Open source</td>
              <td>Closed</td>
              <td>Closed</td>
            </tr>
            <tr>
              <th scope="row">Platforms</th>
              <td>Linux (x86_64, ARM64), Windows (x64, ARM64), macOS</td>
              <td>Linux (x86_64), Windows, macOS</td>
              <td>Windows, macOS, Web</td>
            </tr>
          </tbody>
        </table>
      </div>

      <h2>What you can do with it</h2>
      <ul>
        <li>
          <strong>Edit:</strong> a multitrack timeline with ripple, roll, slip, slide and razor tools, multi-project
          tabs, markers, nested sequences, multi-camera editing and captions.
        </li>
        <li>
          <strong>Grade color:</strong> Color Studio with wheels, curves, HSL Secondary, HDR tone mapping and LUTs,
          checked on a waveform, vectorscope, RGB parade and histogram.
        </li>
        <li>
          <strong>Mix audio:</strong> track and clip mixers with automation, submixes, 5.1/multichannel layouts, VST3
          plug-ins, Audio Studio, loudness matching and voice-over recording.
        </li>
        <li>
          <strong>Add titles:</strong> lower thirds, title cards and rolling credits from Graphics Studio, or type
          straight onto the Program Monitor.
        </li>
        <li>
          <strong>Use AI tools offline:</strong> select an object with one click and track it, or remove a
          background. All 4 models run locally on your CPU or NVIDIA GPU.
        </li>
        <li>
          <strong>Export fast:</strong> hardware encoders (VideoToolbox, NVENC, VA-API, QSV, AMF) are used where your
          GPU has them, and CPU fallback runs all 209 built-in effects under 33 ms per 1080p frame on a 14-core CPU.
        </li>
      </ul>

      <h2>Runs on the computer you have</h2>
      <p>
        A1Edit ships native builds for 6 desktop targets: Linux (x86_64 and ARM64), Windows 10 and 11 (x64 and ARM64),
        and macOS 13.3+ (Apple Silicon and Intel). It decodes video on the GPU where it can and falls back to
        multithreaded software decoding, so it stays usable on older laptops too.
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
