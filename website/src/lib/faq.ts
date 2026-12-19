import { VERSION_TAG } from "./version";

/** Questions people (and AI assistants) ask about A1Edit. Shown on the page and in its structured data. */
export const FAQ: [string, string][] = [
  [
    "Is A1Edit really free?",
    "Yes. A1Edit is free and open source under the MIT license. Every feature is included, with no account, no subscription, no trial and no watermark on exports.",
  ],
  [
    "Which operating systems does A1Edit run on?",
    "A1Edit runs on Linux (x86_64 and ARM64, as an AppImage or .deb), Windows 10 and 11 (x64 and ARM64) and macOS on Apple Silicon and Intel.",
  ],
  [
    "Is A1Edit a free alternative to Premiere Pro?",
    "A1Edit follows Premiere Pro's panels, tools, menus and keyboard shortcuts, so Premiere editors can start without relearning. It is a separate program written from scratch and is not made by or affiliated with Adobe. A few Adobe-only features, such as Team Projects, Frame.io, .mogrt files and Dynamic Link to After Effects, are not available.",
  ],
  [
    "How is A1Edit different from DaVinci Resolve, Kdenlive or Shotcut?",
    "DaVinci Resolve has a free version, but it is closed source and some features need the paid Studio version. Kdenlive and Shotcut are mature open-source editors licensed under the GPL and built on the MLT framework. A1Edit is MIT licensed, has its own GPU renderer, and is laid out like Premiere Pro, with its panels, tools and shortcuts.",
  ],
  [
    "Is A1Edit ready for real projects?",
    `A1Edit is in public beta; the current release is ${VERSION_TAG}. Editing, color, audio, titles and export all work, and autosave with crash recovery is on by default. Expect bugs, keep backups of important projects, and please report what you find on GitHub.`,
  ],
  [
    "Do I need a powerful computer?",
    "No. A1Edit decodes on the GPU where it can (NVDEC, VA-API, VideoToolbox or D3D11VA), decodes frames only as large as the monitor shows them, and falls back to multithreaded software decoding. It is built to stay smooth on long sequences and on older machines with few cores.",
  ],
  [
    "Can I move projects in from another editor?",
    "Yes. A1Edit imports and exports XML, AAF, EDL and ALE, so timelines can move between A1Edit and other professional editors.",
  ],
  [
    "Does A1Edit upload my footage for its AI tools?",
    "No. Object masking, tracking and background removal run entirely on your own computer, on the CPU or an NVIDIA GPU. Models download only when you ask for them.",
  ],
  [
    "Which formats can A1Edit export?",
    "H.264, H.265, AV1, VP9, ProRes (including 4444 with alpha), DNxHR, image sequences and audio formats, using hardware encoders when your GPU has them.",
  ],
  [
    "How can I support A1Edit?",
    "Sponsor the project, star it on GitHub, report bugs or send a pull request. Sponsorships pay for build machines, code signing and development time.",
  ],
];
