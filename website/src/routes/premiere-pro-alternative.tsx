import { createFileRoute } from "@tanstack/react-router";
import { Landing } from "~/components/Landing";
import { faqPage, pageHead, webPage } from "~/lib/meta";

const PATH = "/premiere-pro-alternative";
const TITLE = "Free Premiere Pro Alternative for Linux, Windows and Mac · A1Edit";
const DESCRIPTION =
  "A free, open-source Premiere Pro alternative with the same panels, tools and shortcuts. Runs on Linux, Windows and macOS and imports XML and AAF.";
const CRUMB = "Premiere Pro alternative";

const FAQ: [string, string][] = [
  [
    "Can A1Edit open Premiere Pro projects?",
    "A1Edit can't open .prproj files directly, but it imports and exports XML, AAF and EDL, so a timeline exported from Premiere Pro can be brought in, and sent back out the same way.",
  ],
  [
    "Are the keyboard shortcuts the same as Premiere Pro?",
    "Yes, the default shortcuts match Premiere Pro, from J, K and L to Q and W ripple trims. You can remap them, or switch to the Avid, Final Cut Pro 7 or DaVinci Resolve layouts.",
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
  head: () => pageHead(PATH, TITLE, DESCRIPTION, [...webPage(PATH, TITLE, DESCRIPTION, CRUMB), faqPage(PATH, FAQ)]),
  component: Page,
});

function Page() {
  return (
    <Landing
      path={PATH}
      crumb={CRUMB}
      eyebrow="For Premiere Pro editors"
      title="A free alternative to Premiere Pro"
      lede="If you know Premiere Pro, you already know A1Edit. It has the same panels, tools, menus and keyboard shortcuts, it runs on Linux as well as Windows and macOS, and it costs nothing."
      shot={{
        src: "/shots/graphics.webp?v=3",
        width: 1600,
        height: 975,
        alt: "A1Edit's Graphics workspace: Essential Graphics templates beside the Program Monitor and the timeline.",
      }}
      faq={FAQ}
    >
      <h2>The workflow you already know</h2>
      <p>
        A1Edit's feature list follows Premiere Pro's menus, panels, shortcuts, preferences, effects and export settings
        item by item. By the project's own checklist, 1,486 of its 1,487 items are done.
      </p>
      <ul>
        <li>
          <strong>Panels:</strong> Project, Source and Program monitors, Timeline, Effect Controls, Lumetri Color and
          Scopes, Essential Graphics, Essential Sound, and the Audio Track and Clip mixers, in dockable workspaces.
        </li>
        <li>
          <strong>Tools:</strong> Selection, Track Select, Ripple, Roll, Rate Stretch, Razor, Slip, Slide, Pen, Hand,
          Zoom and Type, with trim mode, sync locks and track targeting.
        </li>
        <li>
          <strong>Effects:</strong> Motion, Opacity and Time Remapping, about 200 video and audio effects and
          transitions, keyframes with value and speed graphs, and masks with tracking.
        </li>
        <li>
          <strong>Projects:</strong> bins, subclips, proxies, Interpret Footage, Link Media, Project Manager,
          Productions, multi-camera editing and adjustment layers.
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
              <td>Free</td>
              <td>Paid subscription</td>
            </tr>
            <tr>
              <th scope="row">Platforms</th>
              <td>Linux, Windows, macOS</td>
              <td>Windows, macOS</td>
            </tr>
            <tr>
              <th scope="row">Source code</th>
              <td>Open, MIT license</td>
              <td>Closed</td>
            </tr>
            <tr>
              <th scope="row">Account</th>
              <td>None</td>
              <td>Adobe account</td>
            </tr>
            <tr>
              <th scope="row">Interchange</th>
              <td>XML, AAF, EDL, ALE</td>
              <td>XML, AAF, EDL and more</td>
            </tr>
          </tbody>
        </table>
      </div>

      <h2>What isn't there</h2>
      <p>To be clear about the gaps, these Premiere Pro features are not in A1Edit, mostly because they depend on Adobe services or other hardware:</p>
      <ul>
        <li>Team Projects, Frame.io and other Adobe cloud features</li>
        <li>.mogrt Motion Graphics templates and live After Effects compositions (Dynamic Link)</li>
        <li>5.1 and multichannel audio mixing (the mixer is stereo for now)</li>
        <li>VST3 audio plug-ins and wide-gamut HDR monitoring</li>
        <li>Several projects open at the same time</li>
      </ul>

      <h2>Other options worth knowing</h2>
      <p>
        DaVinci Resolve also has a free version and runs on Linux, but it is closed source and some features need the
        paid Studio version. Kdenlive and Shotcut are free and open source, with their own interfaces. A1Edit is the one
        to pick if you want Premiere Pro's layout and shortcuts, an open-source license, and the same app on all three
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
