import { createFileRoute } from "@tanstack/react-router";
import { DocPage } from "~/components/DocPage";
import { pageHead } from "~/lib/meta";

export const Route = createFileRoute("/privacy")({
  head: () =>
    pageHead(
      "/privacy",
      "Privacy · A1Edit",
      "A1Edit has no accounts, no telemetry and no analytics. What the app and this website send over the network, and when.",
    ),
  component: Privacy,
});

function Privacy() {
  return (
    <DocPage title="Privacy" updated="10 Dec 2026">
      <p>
        A1Edit is a video editor that runs on your computer. This page explains what the app and this website send
        over the network, and when.
      </p>

      <h2>The app</h2>
      <p>
        A1Edit has <strong>no accounts, no telemetry, no analytics and no automatic update checks</strong>. Your
        projects and media stay on your computer.
      </p>
      <p>The app only contacts the network when you use one of these features:</p>
      <ul>
        <li>
          <strong>Downloading optional AI models</strong> and the ONNX Runtime. These come from GitHub, Hugging Face and
          the Python Package Index. The optional NVIDIA GPU pack comes from the Python Package Index and GitHub.
        </li>
        <li>
          <strong>Openverse search.</strong> Your search terms go to api.openverse.org.
        </li>
        <li>
          <strong>KLIPY GIF and sticker search.</strong> It uses an API key you enter, plus a random anonymous ID that
          is created on your computer, as KLIPY asks.
        </li>
      </ul>
      <p>These services have their own privacy policies:</p>
      <ul>
        <li>
          <a href="https://openverse.org/privacy">Openverse</a>
        </li>
        <li>
          <a href="https://klipy.com/support/privacy-policy">KLIPY</a>
        </li>
        <li>
          <a href="https://huggingface.co/privacy">Hugging Face</a>
        </li>
        <li>
          <a href="https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement">GitHub</a>
        </li>
        <li>
          <a href="https://policies.python.org/pypi.org/Privacy-Notice/">Python Package Index</a>
        </li>
      </ul>

      <h2>This website</h2>
      <ul>
        <li>
          The site is hosted on <a href="https://www.cloudflare.com/privacypolicy/">Cloudflare</a>. Cloudflare processes
          request data, such as your IP address and user agent, to serve the site and protect it. Request logs are kept
          for a short time to find and fix errors.
        </li>
        <li>The site sets no cookies and uses no analytics or tracking.</li>
        <li>
          Downloads come from GitHub Releases, so{" "}
          <a href="https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement">
            GitHub's privacy statement
          </a>{" "}
          applies to them.
        </li>
      </ul>

      <h2>Contact</h2>
      <p>
        For questions, open an issue at{" "}
        <a href="https://github.com/panelab/a1edit/issues">github.com/panelab/a1edit/issues</a>. To report a security
        problem, follow <a href="https://github.com/panelab/a1edit/blob/master/SECURITY.md">SECURITY.md</a>.
      </p>
    </DocPage>
  );
}
