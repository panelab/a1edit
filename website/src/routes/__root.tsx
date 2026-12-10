/// <reference types="vite/client" />
import { HeadContent, Scripts, createRootRoute } from "@tanstack/react-router";
import { NuqsAdapter } from "nuqs/adapters/tanstack-router";
import { useEffect, type ReactNode } from "react";
import appCss from "~/styles/app.css?url";
import { NotFound } from "~/components/NotFound";
import { startAnalytics } from "~/lib/analytics";
import { OG_IMAGE, SITE_DESCRIPTION, ldJson, siteGraph } from "~/lib/meta";

const TITLE = "A1Edit: free, open-source video editor for Linux, Windows and macOS";
const DESCRIPTION = SITE_DESCRIPTION;

export const Route = createRootRoute({
  head: () => ({
    meta: [
      { charSet: "utf-8" },
      { name: "viewport", content: "width=device-width, initial-scale=1, viewport-fit=cover" },
      { title: TITLE },
      { name: "description", content: DESCRIPTION },
      { name: "robots", content: "index, follow, max-image-preview:large, max-snippet:-1" },
      { name: "theme-color", content: "#171717" },
      { name: "color-scheme", content: "dark" },
      { name: "application-name", content: "A1Edit" },
      { property: "og:type", content: "website" },
      { property: "og:site_name", content: "A1Edit" },
      { property: "og:locale", content: "en_US" },
      { property: "og:title", content: TITLE },
      { property: "og:description", content: DESCRIPTION },
      { property: "og:image", content: OG_IMAGE },
      { property: "og:image:width", content: "1200" },
      { property: "og:image:height", content: "630" },
      { property: "og:image:alt", content: "A1Edit, a free video editor, editing a sequence on macOS." },
      { name: "twitter:card", content: "summary_large_image" },
      { name: "twitter:title", content: TITLE },
      { name: "twitter:description", content: DESCRIPTION },
      { name: "twitter:image", content: OG_IMAGE },
      { name: "twitter:image:alt", content: "A1Edit, a free video editor, editing a sequence on macOS." },
    ],
    links: [
      { rel: "stylesheet", href: appCss },
      { rel: "icon", href: "/favicon.svg", type: "image/svg+xml" },
      { rel: "icon", href: "/favicon-32.png", type: "image/png", sizes: "32x32" },
      { rel: "apple-touch-icon", href: "/apple-touch-icon.png" },
      { rel: "sitemap", type: "application/xml", href: "/sitemap.xml" },
      { rel: "alternate", type: "text/markdown", href: "/llms.txt", title: "A1Edit for AI agents" },
      { rel: "alternate", type: "text/markdown", href: "/llms-full.txt", title: "A1Edit, full description for AI agents" },
    ],
    scripts: [ldJson(siteGraph)],
  }),
  notFoundComponent: () => <NotFound />,
  shellComponent: RootDocument,
});

function RootDocument({ children }: { children: ReactNode }) {
  useEffect(startAnalytics, []);
  return (
    <html lang="en">
      <head>
        <HeadContent />
      </head>
      <body>
        <NuqsAdapter>{children}</NuqsAdapter>
        <Scripts />
      </body>
    </html>
  );
}
