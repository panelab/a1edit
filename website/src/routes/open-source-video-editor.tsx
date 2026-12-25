import { createFileRoute } from "@tanstack/react-router";
import { Landing } from "~/components/Landing";
import { GITHUB_URL } from "~/lib/links";
import { pageHead, webPage } from "~/lib/meta";

const PATH = "/open-source-video-editor";
const TITLE = "Open-Source Video Editor for Mac, Win & Linux · A1Edit";
const DESCRIPTION =
  "A1Edit is an open-source video editor in C++20, Qt 6 and FFmpeg for Linux, Windows and macOS. Read the code, build it, script it via CLI/MCP or contribute.";
const CRUMB = "Open-source video editor";

const FAQ: [string, string][] = [
  [
    "What license is A1Edit under?",
    "You can choose MIT or GPLv3 only for original A1Edit source code. Combined builds linked with GPL FFmpeg are distributed under GPLv3. Dependencies retain their own terms.",
  ],
  [
    "What is A1Edit written in?",
    "C++20 with Qt Quick for the interface and FFmpeg for decoding and encoding. Rendering goes through Qt's RHI, so it uses Metal, Vulkan, Direct3D 11 or OpenGL depending on the platform.",
  ],
  [
    "How does A1Edit compare to Kdenlive and Shotcut?",
    "Kdenlive and Shotcut are mature open-source editors, licensed under the GPL and built on the MLT multimedia framework. A1Edit is open source, has its own GPU renderer, and supports custom shortcuts. Which suits you best depends on your workflow, and all three are free to try.",
  ],
  [
    "How can I contribute?",
    "Report bugs on GitHub, send fixes as pull requests, or help with translations. The contributing guide explains how to build A1Edit on each platform and run the tests.",
  ],
];

export const Route = createFileRoute("/open-source-video-editor")({
  head: () => pageHead(PATH, TITLE, DESCRIPTION, webPage(PATH, TITLE, DESCRIPTION, CRUMB)),
  component: Page,
});

function Page() {
  return (
    <Landing
      path={PATH}
      crumb={CRUMB}
      title="An open-source video editor"
      lede="A1Edit's full source code is on GitHub. It is a native desktop editor written from scratch in C++ and Qt Quick, with no closed components and nothing to unlock."
      shot={{
        src: "/shots/audio.webp?v=3",
        width: 1600,
        height: 975,
        alt: "A1Edit's Audio workspace: the Audio Track Mixer with three tracks and the Mix bus, the Program Monitor and the timeline.",
      }}
      faq={FAQ}
    >
      <h2>What's in the code</h2>
      <ul>
        <li>
          <strong>Native and GPU-rendered.</strong> C++20, Qt Quick and FFmpeg. The monitors and the export share one
          renderer, on Metal, Vulkan, Direct3D 11 or OpenGL, plus a software renderer that does the same math on the
          CPU.
        </li>
        <li>
          <strong>Tested.</strong> About 600 unit tests cover edits, decoders, both renderers, export and audio, and
          over 450 scripted UI tests run in parallel.
        </li>
        <li>
          <strong>Scriptable.</strong> The <code className="cmd">a1edit</code> command line probes media, builds
          sequences, renders frames and exports without a display. It can also run as an MCP server, so AI agents can
          edit a project or drive the open app.
        </li>
        <li>
          <strong>Extensible.</strong> OpenFX plug-ins load as effects, and keyboard layouts for Classic Editing, Avid
          Media Composer, Final Cut Pro 7 and DaVinci Resolve are included.
        </li>
        <li>
          <strong>Open formats.</strong> Projects move in and out as XML, AAF, EDL and ALE.
        </li>
      </ul>

      <h2>Private by design</h2>
      <p>
        The app has no accounts, no telemetry and a setting to disable automatic update checks. The AI tools (object masks, AI shape
        tracking and background removal) run on your own computer. Models download only when you ask for them, are
        checked against their SHA-256, and are listed with their size and license in Preferences.
      </p>

      <h2>Among open-source editors</h2>
      <p>
        Kdenlive and Shotcut are mature GPL-licensed open-source video editors built on the MLT multimedia framework.
        A1Edit is built from scratch in C++20 with its own Qt RHI GPU compositor, over 200 built-in effects, 600+ unit
        tests, and a headless CLI and MCP server for automation.
      </p>
      <div className="table-wrap">
        <table>
          <thead>
            <tr>
              <th scope="col"></th>
              <th scope="col">A1Edit</th>
              <th scope="col">Kdenlive</th>
              <th scope="col">Shotcut</th>
            </tr>
          </thead>
          <tbody>
            <tr>
              <th scope="row">Core stack</th>
              <td>C++20, Qt Quick, FFmpeg, custom GPU compositor</td>
              <td>C++, Qt/KDE, MLT framework</td>
              <td>C++, Qt, MLT framework</td>
            </tr>
            <tr>
              <th scope="row">GPU backends</th>
              <td>Metal, Vulkan, Direct3D 11, OpenGL + CPU</td>
              <td>Movit (OpenGL) / CPU</td>
              <td>CPU (OpenGL preview)</td>
            </tr>
            <tr>
              <th scope="row">License</th>
              <td>MIT or GPL-3.0-only (source); GPLv3 (combined builds)</td>
              <td>GPLv3</td>
              <td>GPLv3</td>
            </tr>
            <tr>
              <th scope="row">Plug-ins</th>
              <td>OpenFX video, VST3 audio</td>
              <td>frei0r, LADSPA, LV2</td>
              <td>frei0r, LADSPA</td>
            </tr>
            <tr>
              <th scope="row">Automation</th>
              <td>Headless CLI (<code className="cmd">--json</code>) + MCP server</td>
              <td>CLI render scripts</td>
              <td>melt CLI</td>
            </tr>
            <tr>
              <th scope="row">Maturity</th>
              <td>Public beta (keep project backups)</td>
              <td>Long-standing stable release</td>
              <td>Long-standing stable release</td>
            </tr>
          </tbody>
        </table>
      </div>

      <h2>Build it, or help build it</h2>
      <p>
        You need Qt 6.9 or newer, FFmpeg 6 or newer with its development files, and a C++20 compiler. CMake builds it
        on every platform.
      </p>
      <pre>
        <code>{`git clone ${GITHUB_URL}.git
cd a1edit
cmake -S . -B build-cmake -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-cmake`}</code>
      </pre>
      <p>
        Bug reports, fixes and translations are welcome. The interface is already translated into German, Spanish,
        French, Japanese and Nepali. Start with the{" "}
        <a href="https://github.com/panelab/a1edit/blob/master/CONTRIBUTING.md">contributing guide</a> or{" "}
        <a href="https://github.com/panelab/a1edit/issues">the open issues</a>.
      </p>
    </Landing>
  );
}
