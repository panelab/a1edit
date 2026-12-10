/// <reference types="vite/client" />
import { HeadContent, Scripts, createRootRoute } from "@tanstack/react-router";
import { NuqsAdapter } from "nuqs/adapters/tanstack-router";
import { useEffect, type ReactNode } from "react";
import appCss from "~/styles/app.css?url";
import { NotFound } from "~/components/NotFound";
import { FAQ } from "~/lib/faq";
import { startAnalytics } from "~/lib/analytics";
import { GITHUB_URL } from "~/lib/links";

const TITLE = "A1Edit: free, open-source video editor for Linux, Windows and macOS";
const DESCRIPTION =
  "A1Edit is a free, open-source video editor for Linux, Windows and macOS. Multitrack editing, color grading, audio mixing, titles and GPU acceleration. No account, no subscription, no watermark.";
const URL = "https://a1edit.app/";
const OG_IMAGE = "https://a1edit.app/og.jpg";

const jsonLd = {
  "@context": "https://schema.org",
  "@graph": [
    {
      "@type": "Organization",
      "@id": `${URL}#org`,
      name: "A1Edit",
      url: URL,
      logo: "https://a1edit.app/brand/a1edit-icon-1024.png",
      sameAs: [GITHUB_URL],
    },
    {
      "@type": "WebSite",
      "@id": `${URL}#website`,
      name: "A1Edit",
      url: URL,
      publisher: { "@id": `${URL}#org` },
      inLanguage: "en",
    },
    {
      "@type": "SoftwareApplication",
      "@id": `${URL}#app`,
      name: "A1Edit",
      applicationCategory: "MultimediaApplication",
      applicationSubCategory: "Video editor",
      operatingSystem: "Linux, Windows 10, Windows 11, macOS",
      softwareVersion: "0.2.0",
      datePublished: "2026-12-04",
      license: "https://opensource.org/licenses/MIT",
      isAccessibleForFree: true,
      url: URL,
      downloadUrl: `${GITHUB_URL}/releases/latest`,
      codeRepository: GITHUB_URL,
      image: OG_IMAGE,
      screenshot: "https://a1edit.app/shots/hero.webp",
      description: DESCRIPTION,
      featureList: [
        "Multitrack timeline with ripple, roll, slip, slide and razor tools",
        "Lumetri Color grading with wheels, curves, HSL Secondary and LUTs",
        "Lumetri Scopes: waveform, vectorscope, RGB parade and histogram",
        "Audio Track and Clip mixers with automation and loudness matching",
        "Essential Graphics titles and templates",
        "On-device AI object masking, tracking and background removal",
        "GPU rendering with Metal, Vulkan, Direct3D 11 and OpenGL",
        "Hardware decoding with VideoToolbox, NVDEC, VA-API and D3D11VA",
      ],
      offers: { "@type": "Offer", price: "0", priceCurrency: "USD" },
      publisher: { "@id": `${URL}#org` },
    },
    {
      "@type": "FAQPage",
      "@id": `${URL}#faq`,
      mainEntity: FAQ.map(([q, a]) => ({ "@type": "Question", name: q, acceptedAnswer: { "@type": "Answer", text: a } })),
    },
  ],
};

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
    ],
    links: [
      { rel: "stylesheet", href: appCss },
      { rel: "icon", href: "/favicon.svg", type: "image/svg+xml" },
      { rel: "icon", href: "/favicon-32.png", type: "image/png", sizes: "32x32" },
      { rel: "apple-touch-icon", href: "/apple-touch-icon.png" },
      { rel: "sitemap", type: "application/xml", href: "/sitemap.xml" },
      { rel: "alternate", type: "text/markdown", href: "/llms.txt", title: "A1Edit for AI agents" },
      { rel: "preload", as: "image", href: "/shots/hero-1200.webp", imageSrcSet: "/shots/hero-1200.webp 1200w, /shots/hero.webp 2000w", imageSizes: "(max-width: 940px) 100vw, 900px" },
    ],
    scripts: [{ type: "application/ld+json", children: JSON.stringify(jsonLd) }],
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
