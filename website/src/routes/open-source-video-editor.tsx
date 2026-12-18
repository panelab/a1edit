import { createFileRoute } from "@tanstack/react-router";
import { Landing } from "~/components/Landing";
import { GITHUB_URL } from "~/lib/links";
import { faqPage, pageHead, webPage } from "~/lib/meta";

const PATH = "/open-source-video-editor";
const TITLE = "Open-Source Video Editor, MIT Licensed · A1Edit";
const DESCRIPTION =
  "A1Edit is an open-source video editor in C++ and Qt, MIT licensed, for Linux, Windows and macOS. Read the code, build it, script it or contribute.";
const CRUMB = "Open-source video editor";

const FAQ: [string, string][] = [
  [
    "What license is A1Edit under?",
    "The MIT license. You can use, copy, modify and redistribute A1Edit, including in commercial products, as long as the copyright notice stays with it.",
  ],
  [
    "What is A1Edit written in?",
    "C++20 with Qt Quick for the interface and FFmpeg for decoding and encoding. Rendering goes through Qt's RHI, so it uses Metal, Vulkan, Direct3D 11 or OpenGL depending on the platform.",
  ],
  [
    "How does A1Edit compare to Kdenlive and Shotcut?",
    "Kdenlive and Shotcut are mature open-source editors, licensed under the GPL and built on the MLT multimedia framework. A1Edit is MIT licensed, has its own GPU renderer, and follows Premiere Pro's layout, tools and shortcuts. Which suits you best depends on your workflow, and all three are free to try.",
  ],
  [
    "How can I contribute?",
    "Report bugs on GitHub, send fixes as pull requests, or help with translations. The contributing guide explains how to build A1Edit on each platform and run the tests.",
  ],
];

export const Route = createFileRoute("/open-source-video-editor")({
  head: () => pageHead(PATH, TITLE, DESCRIPTION, [...webPage(PATH, TITLE, DESCRIPTION, CRUMB), faqPage(PATH, FAQ)]),
  component: Page,
});

function Page() {
  return (
    <Landing
      path={PATH}
      crumb={CRUMB}
      eyebrow="Open source"
      title="An open-source video editor, MIT licensed"
      lede="A1Edit's full source code is on GitHub under the MIT license. It is a native desktop editor written from scratch in C++ and Qt Quick, with no closed components and nothing to unlock."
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
          <strong>Extensible.</strong> OpenFX plug-ins load as effects, and keyboard layouts for Premiere Pro, Avid
          Media Composer, Final Cut Pro 7 and DaVinci Resolve are included.
        </li>
        <li>
          <strong>Open formats.</strong> Projects move in and out as XML, AAF, EDL and ALE.
        </li>
      </ul>

      <h2>Private by design</h2>
      <p>
        The app has no accounts, no telemetry and no automatic update checks. The AI tools (object masks, AI shape
        tracking and background removal) run on your own computer. Models download only when you ask for them, are
        checked against their SHA-256, and are listed with their size and license in Preferences.
      </p>

      <h2>Among open-source editors</h2>
      <p>
        There are several good open-source video editors. Kdenlive and Shotcut are long-standing, GPL-licensed
        projects built on the MLT framework. A1Edit takes a different path: an MIT license, its own GPU renderer, and
        an interface that follows Premiere Pro's panels, tools and shortcuts, so editors coming from Premiere can work
        the way they already do.
      </p>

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
