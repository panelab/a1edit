import { createFileRoute } from "@tanstack/react-router";
import { getSiteData } from "~/lib/site";
import { PLATFORM_NAME, RELEASES_URL, assetFor, type Platform, type Release } from "~/lib/release";
import { Chrome } from "~/components/Chrome";
import { Hero, type PrimaryDownload } from "~/components/Hero";
import { Idea } from "~/components/Idea";
import { Download } from "~/components/Download";
import { Footer } from "~/components/Footer";
export const Route = createFileRoute("/")({
  loader: () => getSiteData(),
  component: Home,
});

const MAIN: Record<Platform, string> = { linux: "x86_64.AppImage", windows: "windows-x64-setup.exe", mac: "arm64.dmg" };

function primaryFor(detected: Platform | null, release: Release | null): PrimaryDownload {
  const tag = release?.tag ?? "v0.2.0";
  if (!detected) return { label: "Download", href: "#download", note: `${tag} · work in progress · MIT` };
  const a = assetFor(release, MAIN[detected]);
  const what = detected === "mac" ? "Apple Silicon" : detected === "windows" ? "x64 installer" : "x86_64 AppImage";
  return {
    label: `Download for ${PLATFORM_NAME[detected]}`,
    href: a?.url ?? RELEASES_URL,
    note: `${tag} · ${what}${a ? ` · ${Math.round(a.size / 1048576)} MB` : ""} · work in progress`,
  };
}

function Home() {
  const { detected, release } = Route.useLoaderData();
  const primary = primaryFor(detected, release);
  return (
    <>
      <a className="skip" href="#main">
        Skip to content
      </a>
      <Chrome downloadLabel={primary.label} />
      <main id="main">
        <Hero primary={primary} version={release?.tag ?? "v0.2.0"} />
        <Idea version={release?.tag ?? "v0.2.0"} />
        <Download release={release} detected={detected} />
      </main>
      <Footer />
      <div className="grain" aria-hidden="true" />
    </>
  );
}
