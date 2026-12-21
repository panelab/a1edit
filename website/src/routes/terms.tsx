import { createFileRoute } from "@tanstack/react-router";
import { DocPage } from "~/components/DocPage";
import { pageHead } from "~/lib/meta";

export const Route = createFileRoute("/terms")({
  head: () =>
    pageHead("/terms", "Terms · A1Edit", "A1Edit is open source and provided as is. The short terms for the app and this website."),
  component: Terms,
});

function Terms() {
  return (
    <DocPage title="Terms" updated="21 Dec 2026">
      <h2>The software</h2>
      <p>
        Original A1Edit source is available under your choice of <a href="https://github.com/panelab/a1edit/blob/master/LICENSE">MIT or GPLv3 only</a>. Combined builds linked with GPL FFmpeg are distributed under GPLv3. See <a href="/licenses">licenses and source</a> for redistribution terms. These website terms do not limit rights granted by software licenses.
        It is provided "as is", without warranty of any kind.
      </p>

      <h2>This website</h2>
      <p>The website is provided as is. Don't misuse it, for example by attacking it or overloading it.</p>

      <h2>Third-party content and services</h2>
      <p>Some features use content and services from others. You are responsible for following their terms:</p>
      <ul>
        <li>the license of each Openverse media item you use;</li>
        <li>KLIPY's terms, for GIF and sticker search;</li>
        <li>the license of each AI model, as shown in the app.</li>
      </ul>

      <h2>Downloads</h2>
      <p>
        Downloads come from <a href="https://github.com/panelab/a1edit/releases">GitHub Releases</a>.
      </p>

      <h2>Changes</h2>
      <p>These terms may change. The date at the top shows the last update.</p>
    </DocPage>
  );
}
