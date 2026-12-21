import { createFileRoute } from "@tanstack/react-router";
import { DocPage } from "~/components/DocPage";
import { pageHead } from "~/lib/meta";

export const Route = createFileRoute("/trademarks")({
  head: () => pageHead("/trademarks", "Trademarks · A1Edit", "How to identify A1Edit and third-party products."),
  component: () => (
    <DocPage title="Trademarks" updated="21 Dec 2026">
      <p>A1Edit is an independent project. When sharing a modified build, clearly identify the publisher and changes so users can distinguish it from official releases.</p>
      <p>Adobe and Premiere Pro are trademarks of Adobe Inc. A1Edit is not affiliated with, sponsored by or endorsed by Adobe. Other product names belong to their respective owners.</p>
    </DocPage>
  ),
});
