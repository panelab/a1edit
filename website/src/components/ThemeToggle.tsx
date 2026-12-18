import { Moon02Icon, Sun03Icon } from "@hugeicons/core-free-icons";
import { Icon } from "./Icon";

/**
 * Flips between light and dark. CSS picks which icon shows, so the server render and the
 * first paint agree. Picking the system's own scheme clears the saved choice, so the site
 * follows the system again from then on.
 */
export function ThemeToggle() {
  function toggle() {
    const root = document.documentElement;
    const systemDark = matchMedia("(prefers-color-scheme: dark)").matches;
    const dark = root.dataset.theme ? root.dataset.theme === "dark" : systemDark;
    const next = dark ? "light" : "dark";
    root.classList.add("theme-switching");
    if ((next === "dark") === systemDark) {
      delete root.dataset.theme;
      try { localStorage.removeItem("theme"); } catch {}
    } else {
      root.dataset.theme = next;
      try { localStorage.setItem("theme", next); } catch {}
    }
    // Two frames: the new colors paint with transitions off, then transitions come back.
    requestAnimationFrame(() => requestAnimationFrame(() => root.classList.remove("theme-switching")));
  }
  return (
    <button type="button" className="nav-icon theme-btn" onClick={toggle} aria-label="Switch between light and dark mode">
      <Icon icon={Moon02Icon} size={17} className="i-moon" />
      <Icon icon={Sun03Icon} size={18} className="i-sun" />
    </button>
  );
}
