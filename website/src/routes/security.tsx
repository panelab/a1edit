import { createFileRoute } from "@tanstack/react-router";
import { DocPage } from "~/components/DocPage";
import { pageHead } from "~/lib/meta";

export const Route = createFileRoute("/security")({
  head: () => pageHead("/security", "Security · A1Edit", "Report security problems privately."),
  component: () => (
    <DocPage title="Security" updated="21 Dec 2026">
      <p>Report suspected vulnerabilities through <a href="https://github.com/panelab/a1edit/security/advisories/new">GitHub’s private reporting form</a>. Include the version, operating system, impact and steps to reproduce. Remove personal media and secrets from examples.</p>
      <p>Fixes target the latest release and the main development branch. Read the <a href="https://github.com/panelab/a1edit/blob/master/SECURITY.md">security policy</a>.</p>
    </DocPage>
  ),
});
