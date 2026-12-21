// PostHog, loaded after the page is idle and sent through our own /ph proxy
// (see server.ts) so ad blockers don't drop it. The project key is public by design.

export const POSTHOG_KEY: string = import.meta.env.VITE_POSTHOG_KEY ?? "";
export const POSTHOG_REGION: "us" | "eu" = import.meta.env.VITE_POSTHOG_REGION === "eu" ? "eu" : "us";
export const POSTHOG_PROXY = "/ph";

export function analyticsAllowed() {
  try {
    return navigator.doNotTrack !== "1" && localStorage.getItem("a1edit.analytics") === "yes";
  } catch {
    return false;
  }
}

let started = false;

/** Starts PostHog once, in the browser, when there is a key. */
export function startAnalytics() {
  if (started || !POSTHOG_KEY || typeof window === "undefined") return;
  if (!analyticsAllowed()) return;
  started = true;
  const run = () =>
    import("posthog-js").then(({ default: posthog }) => {
      posthog.init(POSTHOG_KEY, {
        api_host: POSTHOG_PROXY,
        ui_host: `https://${POSTHOG_REGION}.posthog.com`,
        person_profiles: "identified_only",
        capture_pageview: "history_change",
        capture_pageleave: true,
        autocapture: true,
        // What the privacy page promises: no recordings, and a browser's
        // Do Not Track setting turns analytics off.
        respect_dnt: true,
        disable_session_recording: true,
      });
    });
  if ("requestIdleCallback" in window) window.requestIdleCallback(run, { timeout: 3000 });
  else setTimeout(run, 1500);
}
