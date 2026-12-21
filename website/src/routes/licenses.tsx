import { createFileRoute } from "@tanstack/react-router";
import { DocPage } from "~/components/DocPage";
import { pageHead } from "~/lib/meta";

export const Route = createFileRoute("/licenses")({
  head: () => pageHead("/licenses", "Licenses and source · A1Edit", "How to use, modify and redistribute A1Edit."),
  component: () => (
    <DocPage title="Licenses and source" updated="21 Dec 2026">
      <h2>Editor source</h2>
      <p>Choose either the <a href="https://github.com/panelab/a1edit/blob/master/licenses/MIT.txt">MIT license</a> or <a href="https://github.com/panelab/a1edit/blob/master/licenses/GPL-3.txt">GPLv3 only</a> for original A1Edit source code. Keep existing copyright and permission notices.</p>
      <p>The <a href="https://github.com/panelab/a1edit/blob/master/LICENSE">source license</a> is <code>MIT OR GPL-3.0-only</code>. Third-party components keep their own terms.</p>
      <h2>Desktop downloads</h2>
      <p>Combined builds linked with GPL-enabled FFmpeg are distributed under <a href="https://www.gnu.org/licenses/gpl-3.0.html">GPLv3</a>. You can use the editor for paid work. If you distribute these builds, preserve notices and provide the corresponding source under the applicable terms.</p>
      <p>Find your version in <a href="https://github.com/panelab/a1edit/releases">GitHub Releases</a>. For missing source or notices, <a href="https://github.com/panelab/a1edit/issues/new">report the version and platform</a>.</p>
      <h2>Third-party software</h2>
      <p>Qt, FFmpeg, x264, x265, ONNX Runtime and platform updaters have their own license terms. Read the <a href="https://github.com/panelab/a1edit/blob/master/THIRD-PARTY-NOTICES.md">component notices</a> and the files in your package. Optional models and downloaded media have separate terms.</p>
    </DocPage>
  ),
});
