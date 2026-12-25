import { createFileRoute } from "@tanstack/react-router";
import { Landing } from "~/components/Landing";
import { pageHead, webPage } from "~/lib/meta";

const PATH = "/premiere-pro-alternative";
const TITLE = "Free Premiere Pro Alternative (Linux, Win, Mac) · A1Edit";
const DESCRIPTION =
  "Free, open-source Premiere Pro alternative with dockable panels, familiar shortcuts, XML/AAF/EDL interchange and VST3/OpenFX on Linux, Windows and macOS.";
const CRUMB = "Premiere Pro alternative";

const FAQ: [string, string][] = [
  [
    "Can A1Edit open Premiere Pro projects?",
    "A1Edit can't open .prproj files directly, but it imports and exports XML, AAF and EDL, so a timeline exported from Premiere Pro can be brought in, and sent back out the same way.",
  ],
  [
    "Are the keyboard shortcuts the same as Premiere Pro?",
    "Many familiar keys work, including J, K and L to Q and W ripple trims. You can remap them, or switch to the Avid, Final Cut Pro 7 or DaVinci Resolve layouts.",
  ],
  [
    "Is A1Edit made by Adobe?",
    "No. A1Edit is an independent open-source project, written from scratch, and is not affiliated with or endorsed by Adobe. Premiere Pro is a trademark of Adobe.",
  ],
  [
    "Does A1Edit run on Linux, where Premiere Pro doesn't?",
    "Yes. Premiere Pro is available for Windows and macOS. A1Edit runs on those and on Linux, on x86_64 and ARM64.",
  ],
];

export const Route = createFileRoute("/premiere-pro-alternative")({
  head: () => pageHead(PATH, TITLE, DESCRIPTION, webPage(PATH, TITLE, DESCRIPTION, CRUMB)),
  component: Page,
});

function Page() {
  return (
    <Landing
      path={PATH}
      crumb={CRUMB}
      title="A free alternative to Premiere Pro"
      lede="Edit multitrack video, mix audio and grade color in one free, independent editor for Linux, Windows and macOS."
      shot={{
        src: "/shots/graphics.webp?v=3",
        width: 1600,
        height: 975,
        alt: "A1Edit's Graphics workspace: Graphics Studio templates beside the Program Monitor and the timeline.",
      }}
      faq={FAQ}
    >
      <h2>The workflow you already know</h2>
      <p>
        A1Edit gives editors who know Premiere Pro a free, open-source desktop editor with dockable panels, J/K/L
        transport, Q/W ripple trims, over 200 built-in effects, VST3 and OpenFX plug-ins, and native Linux, Windows and
        macOS builds. A1Edit is independent and is not affiliated with or endorsed by Adobe Inc. Adobe and Premiere Pro
        are trademarks of Adobe Inc.
      </p>
      <ul>
        <li>
          <strong>Panels:</strong> Project, Source and Program monitors, Timeline, Effect Controls, Color Studio and
          Scopes, Graphics Studio, Audio Studio, and the Audio Track and Clip mixers, in dockable workspaces with themes
          inspired by Premiere Pro, Final Cut Pro and DaVinci Resolve.
        </li>
        <li>
          <strong>Tools:</strong> Selection, Track Select, Ripple, Roll, Rate Stretch, Razor, Slip, Slide, Pen, Hand,
          Zoom and Type, with trim mode, sync locks and track targeting.
        </li>
        <li>
          <strong>Effects &amp; plug-ins:</strong> Motion, Opacity and Time Remapping, over 200 video and audio effects
          and transitions, keyframes with value and speed graphs, masks with tracking, plus OpenFX video and VST3 audio
          plug-ins.
        </li>
        <li>
          <strong>Projects &amp; collaboration:</strong> multi-project tabs, bins, subclips, proxies, Interpret Footage,
          Link Media, Project Manager, Productions, folder-based Team Projects, multi-camera editing and adjustment
          layers.
        </li>
      </ul>

      <h2>A1Edit and Premiere Pro side by side</h2>
      <div className="table-wrap">
        <table>
          <thead>
            <tr>
              <th scope="col"></th>
              <th scope="col">A1Edit</th>
              <th scope="col">Premiere Pro</th>
            </tr>
          </thead>
          <tbody>
            <tr>
              <th scope="row">Price</th>
              <td>$0 (free, open source)</td>
              <td>Paid subscription</td>
            </tr>
            <tr>
              <th scope="row">Platforms</th>
              <td>Linux (x86_64, ARM64), Windows (x64, ARM64), macOS</td>
              <td>Windows, macOS</td>
            </tr>
            <tr>
              <th scope="row">Source code</th>
              <td>Open source (MIT / GPL-3.0-only)</td>
              <td>Closed</td>
            </tr>
            <tr>
              <th scope="row">Account</th>
              <td>None</td>
              <td>Adobe account</td>
            </tr>
            <tr>
              <th scope="row">Plug-ins</th>
              <td>OpenFX video, VST3 audio</td>
              <td>Premiere SDK, VST3, AU</td>
            </tr>
            <tr>
              <th scope="row">Interchange</th>
              <td>XML, AAF, EDL, ALE</td>
              <td>XML, AAF, EDL, .prproj and more</td>
            </tr>
          </tbody>
        </table>
      </div>

      <h2>What isn't there</h2>
      <p>
        A1Edit is in public beta and does not replace every part of the Adobe ecosystem. These Premiere Pro features are
        not in A1Edit:
      </p>
      <ul>
        <li>Direct <code className="cmd">.prproj</code> project file opening (use XML, AAF or EDL export to move timelines over)</li>
        <li>Adobe cloud services, Frame.io integration and Adobe Stock libraries</li>
        <li><code className="cmd">.mogrt</code> Motion Graphics templates and live After Effects compositions (Dynamic Link)</li>
        <li>Dedicated SDI/HDMI reference-monitor capture cards (Blackmagic/AJA)</li>
      </ul>

      <h2>Other options worth knowing</h2>
      <p>
        DaVinci Resolve also has a free version and runs on Linux, but it is closed source and some features need the
        paid Studio version. Kdenlive and Shotcut are free and open source, with their own interfaces. A1Edit is the one
        to pick if you want dockable panels and familiar shortcuts, an open-source license, and the same app on all three
        platforms.
      </p>

      <h2>Moving a project over</h2>
      <p>
        In Premiere Pro, choose File &gt; Export &gt; Final Cut Pro XML (or AAF). In A1Edit, import that file: the
        sequence comes across with its clips and cuts, linked to your media, and you can keep editing with the same
        shortcuts.
      </p>
    </Landing>
  );
}
