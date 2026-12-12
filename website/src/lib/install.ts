import type { Platform } from "./release";

// One-line installs; each checks the download against the release's SHA-256 sums.
const RAW = "https://a1edit.app";  // the worker serves master's scripts (src/server.ts)
export const INSTALL_SH = `curl -fsSL ${RAW}/install.sh | sh`;
export const INSTALL_PS1 = `irm ${RAW}/install.ps1 | iex`;

export const COMMANDS: Record<Platform, { label: string; cmd: string }[]> = {
  linux: [
    { label: "Any distribution", cmd: INSTALL_SH },
    { label: "Arch Linux (AUR)", cmd: "yay -S a1edit-bin" },
  ],
  windows: [
    { label: "PowerShell", cmd: INSTALL_PS1 },
    { label: "Scoop", cmd: "scoop bucket add a1edit https://github.com/panelab/scoop-bucket; scoop install a1edit/a1edit" },
  ],
  mac: [
    { label: "Homebrew", cmd: "brew install --cask panelab/tap/a1edit" },
    { label: "Terminal", cmd: INSTALL_SH },
  ],
};
