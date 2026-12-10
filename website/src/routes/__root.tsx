/// <reference types="vite/client" />
import { HeadContent, Scripts, createRootRoute } from "@tanstack/react-router";
import { NuqsAdapter } from "nuqs/adapters/tanstack-router";
import type { ReactNode } from "react";
import appCss from "~/styles/app.css?url";
import { NotFound } from "~/components/NotFound";

const TITLE = "A1Edit: a video editor, cut from scratch";
const DESCRIPTION =
  "A free, MIT-licensed non-linear video editor built in C++ and Qt Quick. GPU decode and compositing, color, audio mixing, titles and a headless CLI. Windows, macOS and Linux.";
const URL = "https://a1edit.app/";

const jsonLd = {
  "@context": "https://schema.org",
  "@type": "SoftwareApplication",
  name: "A1Edit",
  applicationCategory: "MultimediaApplication",
  applicationSubCategory: "Video editor",
  operatingSystem: "Windows 10, Windows 11, macOS, Linux",
  softwareVersion: "0.2.0",
  datePublished: "2026-12-04",
  license: "https://opensource.org/licenses/MIT",
  url: URL,
  downloadUrl: "https://github.com/panelab/a1edit/releases/latest",
  image: "https://a1edit.app/og.jpg",
  description: DESCRIPTION,
  author: { "@type": "Person", name: "broisnischal", url: "https://github.com/broisnischal" },
  offers: { "@type": "Offer", price: "0", priceCurrency: "USD" },
};

export const Route = createRootRoute({
  head: () => ({
    meta: [
      { charSet: "utf-8" },
      { name: "viewport", content: "width=device-width, initial-scale=1, viewport-fit=cover" },
      { title: TITLE },
      { name: "description", content: DESCRIPTION },
      { name: "theme-color", content: "#060607" },
      { name: "color-scheme", content: "dark" },
      { property: "og:type", content: "website" },
      { property: "og:site_name", content: "A1Edit" },
      { property: "og:title", content: TITLE },
      { property: "og:description", content: DESCRIPTION },
      { property: "og:url", content: URL },
      { property: "og:image", content: "https://a1edit.app/og.jpg" },
      { property: "og:image:width", content: "1200" },
      { property: "og:image:height", content: "630" },
      { property: "og:image:alt", content: "The A1Edit Edit workspace with a runner on the Program monitor and a busy timeline." },
      { name: "twitter:card", content: "summary_large_image" },
      { name: "twitter:title", content: TITLE },
      { name: "twitter:description", content: DESCRIPTION },
      { name: "twitter:image", content: "https://a1edit.app/og.jpg" },
    ],
    links: [
      { rel: "stylesheet", href: appCss },
      { rel: "canonical", href: URL },
      { rel: "icon", href: "/favicon.svg", type: "image/svg+xml" },
      { rel: "apple-touch-icon", href: "/apple-touch-icon.png" },
    ],
    scripts: [{ type: "application/ld+json", children: JSON.stringify(jsonLd) }],
  }),
  notFoundComponent: () => <NotFound />,
  shellComponent: RootDocument,
});

function RootDocument({ children }: { children: ReactNode }) {
  return (
    <html lang="en">
      <head>
        <HeadContent />
        <noscript>
          <style>{`.wipe,.rise{clip-path:none!important;opacity:1!important;transform:none!important}`}</style>
        </noscript>
      </head>
      <body>
        <NuqsAdapter>{children}</NuqsAdapter>
        <Scripts />
      </body>
    </html>
  );
}
