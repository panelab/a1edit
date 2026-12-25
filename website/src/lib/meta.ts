import { GITHUB_URL } from "./links";
import { RELEASE_DATE, VERSION, VERSION_TAG } from "./version";

export const SITE = "https://a1edit.app";
export const OG_IMAGE = `${SITE}/og.jpg`;

const ORG_ID = `${SITE}/#org`;
const WEBSITE_ID = `${SITE}/#website`;
const APP_ID = `${SITE}/#app`;

type JsonLd = Record<string, unknown>;

export const SITE_DESCRIPTION =
  "Free, open-source video editor for Linux, Windows and macOS. Multitrack editing, color grading, audio mixing and GPU acceleration. No account, no watermark.";

/** The organization, the website and the app. Every page carries these. */
export const siteGraph: JsonLd[] = [
  {
    "@type": "Organization",
    "@id": ORG_ID,
    name: "A1Edit",
    url: `${SITE}/`,
    logo: { "@type": "ImageObject", url: `${SITE}/brand/a1edit-icon-1024.png`, width: 1024, height: 1024 },
    sameAs: [GITHUB_URL, "https://github.com/panelab"],
  },
  {
    "@type": "WebSite",
    "@id": WEBSITE_ID,
    name: "A1Edit",
    url: `${SITE}/`,
    description: SITE_DESCRIPTION,
    publisher: { "@id": ORG_ID },
    inLanguage: "en",
  },
  {
    "@type": "SoftwareApplication",
    "@id": APP_ID,
    name: "A1Edit",
    applicationCategory: "MultimediaApplication",
    applicationSubCategory: "Video editor",
    operatingSystem: "Linux (x86_64, ARM64), Windows 10, Windows 11 (x64, ARM64), macOS 13.3+ (Apple Silicon, Intel)",
    softwareVersion: VERSION,
    datePublished: RELEASE_DATE,
    dateModified: RELEASE_DATE,
    releaseNotes: `${GITHUB_URL}/releases/tag/${VERSION_TAG}`,
    softwareRequirements: "64-bit desktop OS; Metal, Vulkan, Direct3D 11, OpenGL, or CPU software renderer",
    license: "https://a1edit.app/licenses",
    isAccessibleForFree: true,
    url: `${SITE}/`,
    downloadUrl: `${GITHUB_URL}/releases/latest`,
    installUrl: `${SITE}/#download`,
    image: OG_IMAGE,
    screenshot: `${SITE}/shots/hero.webp`,
    description: SITE_DESCRIPTION,
    featureList: [
      "Multitrack timeline with ripple, roll, slip, slide and razor tools",
      "Color Studio grading with wheels, curves, HSL Secondary and LUTs",
      "Video Scopes: waveform, vectorscope, RGB parade and histogram",
      "Audio Track and Clip mixers with automation and loudness matching",
      "Graphics Studio titles and templates",
      "On-device AI object masking, tracking and background removal",
      "GPU rendering with Metal, Vulkan, Direct3D 11 and OpenGL",
      "Hardware decoding with VideoToolbox, NVDEC, VA-API and D3D11VA",
      "XML, AAF, EDL and ALE project interchange",
      "Export to H.264, H.265, AV1, VP9, ProRes and DNxHR",
    ],
    offers: { "@type": "Offer", price: "0", priceCurrency: "USD", availability: "https://schema.org/InStock" },
    author: { "@id": ORG_ID },
    publisher: { "@id": ORG_ID },
  },
];

/** A FAQPage node for questions that are visible on the same page. */
export function faqPage(path: string, items: [string, string][]): JsonLd {
  return {
    "@type": "FAQPage",
    "@id": `${SITE}${path}#faq`,
    mainEntity: items.map(([q, a]) => ({ "@type": "Question", name: q, acceptedAnswer: { "@type": "Answer", text: a } })),
  };
}

/** A WebPage node with its breadcrumb trail, Home first. */
export function webPage(path: string, title: string, description: string, crumb: string): JsonLd[] {
  const url = `${SITE}${path}`;
  return [
    {
      "@type": "WebPage",
      "@id": `${url}#page`,
      url,
      name: title,
      description,
      isPartOf: { "@id": WEBSITE_ID },
      about: { "@id": APP_ID },
      breadcrumb: { "@id": `${url}#breadcrumb` },
      primaryImageOfPage: OG_IMAGE,
      inLanguage: "en",
      dateModified: RELEASE_DATE,
    },
    {
      "@type": "BreadcrumbList",
      "@id": `${url}#breadcrumb`,
      itemListElement: [
        { "@type": "ListItem", position: 1, name: "Home", item: `${SITE}/` },
        { "@type": "ListItem", position: 2, name: crumb, item: url },
      ],
    },
  ];
}

/** One JSON-LD script tag holding a graph, with "<" escaped so it can't close the tag. */
export const ldJson = (graph: JsonLd[]) => ({
  type: "application/ld+json",
  children: JSON.stringify({ "@context": "https://schema.org", "@graph": graph }).replace(/</g, "\\u003c"),
});

/** Title, description, canonical, Open Graph and Twitter tags for one page, plus optional JSON-LD. */
export function pageHead(path: string, title: string, description: string, graph?: JsonLd[]) {
  const url = `${SITE}${path}`;
  return {
    meta: [
      { title },
      { name: "description", content: description },
      { property: "og:title", content: title },
      { property: "og:description", content: description },
      { property: "og:url", content: url },
      { name: "twitter:title", content: title },
      { name: "twitter:description", content: description },
    ],
    links: [{ rel: "canonical", href: url }],
    scripts: graph ? [ldJson(graph)] : [],
  };
}
