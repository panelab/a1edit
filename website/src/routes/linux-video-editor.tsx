import { createFileRoute } from "@tanstack/react-router";
import { Landing } from "~/components/Landing";
import { pageHead, webPage } from "~/lib/meta";

const PATH = "/linux-video-editor";
const TITLE = "Video Editor for Linux: AppImage, .deb and Arch · A1Edit";
const DESCRIPTION =
  "Free, open-source video editor for Linux (x86_64 and ARM64) as AppImage, .deb, AUR and Flatpak. Vulkan rendering, VA-API/NVDEC decode and headless CLI.";
const CRUMB = "Video editor for Linux";

const FAQ: [string, string][] = [
  [
    "Which Linux distributions does A1Edit support?",
    "The AppImage runs on most current x86_64 and ARM64 distributions. Debian and Ubuntu can install the .deb with apt, and Arch Linux can build the package from the included PKGBUILD.",
  ],
  [
    "Does A1Edit use my GPU on Linux?",
    "Yes. The monitors and export render through Vulkan or OpenGL, and video is decoded with NVDEC on NVIDIA cards and VA-API on Intel and AMD. When the hardware refuses a stream, that file falls back to software decoding.",
  ],
  [
    "Can I run the AI tools on Linux?",
    "Yes. Object masking, AI shape tracking and background removal run locally on the CPU, or on an NVIDIA GPU with the optional CUDA pack. Models download only when you ask for them.",
  ],
  [
    "Can I script A1Edit or run it on a server?",
    "Yes. The a1edit command probes media, builds sequences, renders frames and exports without a display, and every command takes --json. It also runs an MCP server so AI agents can edit a project.",
  ],
];

export const Route = createFileRoute("/linux-video-editor")({
  head: () => pageHead(PATH, TITLE, DESCRIPTION, webPage(PATH, TITLE, DESCRIPTION, CRUMB)),
  component: Page,
});

function Page() {
  return (
    <Landing
      path={PATH}
      crumb={CRUMB}
      title="A professional video editor for Linux"
      lede="A1Edit is a free, open-source non-linear editor that treats Linux as a first-class platform: native builds for x86_64 and ARM64, GPU rendering through Vulkan, and hardware decoding through VA-API and NVDEC."
      shot={{
        src: "/shots/color.webp?v=3",
        width: 1600,
        height: 975,
        alt: "A1Edit's Color workspace on Linux: Color Management, the Program Monitor and Color Studio wheels.",
      }}
      faq={FAQ}
    >
      <h2>Install it your way</h2>
      <div className="table-wrap">
        <table>
          <thead>
            <tr>
              <th scope="col">Package</th>
              <th scope="col">Architecture</th>
              <th scope="col">How to install</th>
            </tr>
          </thead>
          <tbody>
            <tr>
              <td>AppImage</td>
              <td>x86_64, ARM64 (aarch64)</td>
              <td>Make it executable and run it. No install needed.</td>
            </tr>
            <tr>
              <td>.deb</td>
              <td>amd64, arm64</td>
              <td>Debian, Ubuntu and derivatives, through apt.</td>
            </tr>
            <tr>
              <td>AUR (<code className="cmd">a1edit-bin</code>)</td>
              <td>x86_64, aarch64</td>
              <td>Arch Linux: <code className="cmd">yay -S a1edit-bin</code> (or build from <code className="cmd">pkgbuild/PKGBUILD</code>).</td>
            </tr>
            <tr>
              <td>Flatpak</td>
              <td>x86_64, aarch64</td>
              <td>Sandboxed desktop bundle (<code className="cmd">io.github.panelab.a1edit</code>).</td>
            </tr>
          </tbody>
        </table>
      </div>
      <pre>
        <code>{`curl -fsSL https://a1edit.app/install.sh | sh        # One-line installer
chmod +x A1Edit-*.AppImage && ./A1Edit-*.AppImage    # AppImage
sudo apt install ./a1edit_*.deb                      # Debian, Ubuntu
yay -S a1edit-bin                                    # Arch Linux (AUR)`}</code>
      </pre>

      <h2>Built to use your hardware</h2>
      <ul>
        <li>
          <strong>Rendering:</strong> the Source and Program monitors draw every layer through Vulkan or OpenGL. Scale,
          rotation, opacity, dissolves, Color Studio, masks and blend modes all run on the GPU.
        </li>
        <li>
          <strong>Decoding:</strong> NVDEC on NVIDIA and VA-API on Intel and AMD, with multithreaded software decoding
          when a stream isn't supported. <code className="cmd">A1EDIT_HWACCEL=off</code> forces software decoding.
        </li>
        <li>
          <strong>Export:</strong> the same renderer as the monitors, offscreen, piped to FFmpeg, with hardware encoders
          where the GPU has them. Without a GPU, a software renderer does the same math across all CPU cores.
        </li>
        <li>
          <strong>Long timelines:</strong> on 720 clips over 20 tracks, a scroll step takes 2.8 ms and a zoom step 7.5
          ms. Clips out of view do no work.
        </li>
      </ul>

      <h2>A command line for scripts and servers</h2>
      <p>
        Every <code className="cmd">a1edit</code> command runs without a display, takes <code className="cmd">--json</code>
        , and exits with code 1 and an error on stderr when it fails, so it fits into shell scripts and CI jobs.
      </p>
      <pre>
        <code>{`a1edit probe clip.mp4
a1edit new cut.a1edit intro.mp4 main.mp4
a1edit export cut.a1edit cut.mp4 --preset h264_nvenc
a1edit mcp cut.a1edit          # MCP server for AI agents`}</code>
      </pre>

      <h2>Open source, built on Linux</h2>
      <p>
        A1Edit is written in C++20 with Qt Quick and FFmpeg, and is open source. Its Linux test suite has about 600
        unit tests and over 450 scripted UI tests that run under Xvfb. To build it yourself you need Qt 6.9 or newer,
        FFmpeg 6 or newer and a C++20 compiler; the{" "}
        <a href="https://github.com/panelab/a1edit/blob/master/CONTRIBUTING.md">contributing guide</a> covers each
        distribution.
      </p>
    </Landing>
  );
}
