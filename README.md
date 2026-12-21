<img src="assets/icon.svg" width="64" height="64" alt="">

# A1Edit

[![build](https://github.com/panelab/a1edit/actions/workflows/build.yml/badge.svg)](https://github.com/panelab/a1edit/actions/workflows/build.yml)
[![release](https://img.shields.io/github/v/release/panelab/a1edit?include_prereleases)](https://github.com/panelab/a1edit/releases/latest)
[![Source license MIT or GPLv3](https://img.shields.io/badge/original_source-MIT_or_GPLv3-blue)](LICENSE)
[![GPL-enabled desktop builds GPLv3](https://img.shields.io/badge/GPL--enabled_desktop_builds-GPLv3-blue)](THIRD-PARTY-NOTICES.md)

**A free, open-source video editor with customizable workspaces.**
A1Edit is built in
C++ and Qt Quick, and runs on Windows, macOS and Linux.

[Website](https://a1edit.app) ·
[Install](#install) ·
[Download](https://github.com/panelab/a1edit/releases/latest) ·
[Changelog](CHANGELOG.md) ·
[Report a bug](https://github.com/panelab/a1edit/issues)

## Install

**macOS** (Homebrew)

```sh
brew install --cask panelab/tap/a1edit
```

**macOS and Linux** (any distribution)

```sh
curl -fsSL https://a1edit.app/install.sh | sh
```

**Windows** (PowerShell)

```powershell
irm https://a1edit.app/install.ps1 | iex
```

**Windows** (Scoop)

```powershell
scoop bucket add a1edit https://github.com/panelab/scoop-bucket
scoop install a1edit/a1edit
```

**Arch Linux** (AUR)

```sh
yay -S a1edit-bin
```

The current version is **0.0.2-beta**, a public beta
([versioning](RELEASING.md)). The install scripts check each download
against the release's SHA-256 checksums. You can also download a package
from [a1edit.app](https://a1edit.app) or the
[Releases page](https://github.com/panelab/a1edit/releases/latest) (below).

- `install.sh` puts A1Edit in /Applications on macOS. On Linux it installs
  the AppImage to `~/.local/share/a1edit`, the `a1edit` command to
  `~/.local/bin`, and a menu entry. `A1EDIT_FORMAT=deb` installs the .deb
  with apt instead, and `sh -s -- --uninstall` removes A1Edit again.
- `install.ps1` installs for your user without asking for administrator
  rights; `$env:A1EDIT_ALL_USERS = "1"` installs for everyone on the PC.
- `A1EDIT_VERSION=0.0.1-beta` picks a version for either script.
- Homebrew and the install scripts leave updates to A1Edit (Help > Check for
  Updates). Scoop and the AUR update A1Edit themselves, so A1Edit turns its
  own update checks off there.

Or download a package:

| Platform | File | Notes |
|---|---|---|
| Windows 10/11 (x64) | `A1Edit-<version>-windows-x64-setup.exe` | Installer. `A1Edit-<version>-windows-x64.zip` is the portable version. |
| Windows 11 (ARM64) | `A1Edit-<version>-windows-arm64-setup.exe` | Snapdragon laptops, native. `A1Edit-<version>-windows-arm64.zip` is the portable version. |
| macOS, Apple Silicon | `A1Edit-<version>-arm64.dmg` | M1 and newer, macOS 13.3 or later. |
| macOS, Intel | `A1Edit-<version>-x86_64.dmg` | macOS 13.3 or later. |
| Linux x86_64 | `A1Edit-<version>-x86_64.AppImage` or `a1edit_<version>_amd64.deb` | |
| Linux ARM64 | `A1Edit-<version>-aarch64.AppImage` or `a1edit_<version>_arm64.deb` | |

- **Windows:** the installer isn't code-signed yet, so SmartScreen may warn
  you. Choose *More info > Run anyway*.
- **macOS:** drag A1Edit to Applications. The app isn't notarized yet, so
  the first time, right-click it and choose *Open*, or run
  `xattr -dr com.apple.quarantine /Applications/A1Edit.app`.
- **AI tools:** every package includes ONNX Runtime; each tool's model
  downloads the first time you use it.
- **Linux AppImage:** `chmod +x A1Edit-*.AppImage`, then run it.
- **Debian and Ubuntu:** `sudo apt install ./a1edit_*.deb`.
- **Arch Linux:** `a1edit-bin` on the AUR installs the release. To build from
  source instead, `bin/install` builds and installs `pkgbuild/PKGBUILD`.

![A1Edit editing a sequence: Source and Program monitors, Effect Controls, the Project panel and the timeline](website/public/shots/hero.webp)

## Features

| | |
|---|---|
| ![Color workspace with color management and grading controls](website/public/shots/color.webp) | ![Effects panel with presets](website/public/shots/effects.webp) |
| Color workspace: color management, exposure, temperature and color shifts | Effects panel with presets, audio and video effects |
| ![Audio Track Mixer and Audio Studio](website/public/shots/audio.webp) | ![Video Scopes waveform and the Clip Grid](website/public/shots/scopes.webp) |
| Audio Track Mixer with automation, and Audio Studio | Video Scopes waveform beside the Clip Grid |

- **Projects:** several sequences per project, bins with list, icon and
  freeform views, subclips, Interpret Footage, proxies, Link Media, Project
  Manager, Productions, watch folders, autosave with crash recovery, and
  AAF, XML, EDL and ALE interchange.
- **Timeline:** editing tools (Selection, Track Select, Ripple, Roll,
  Rate Stretch, Razor, Slip, Slide, Pen, Hand, Zoom, Type), trim mode, sync
  locks, track targeting, markers, groups, nests, multi-camera editing,
  captions, adjustment layers and render previews.
- **Effects:** Motion, Opacity and Time Remapping, about 200 video and audio
  effects and transitions, keyframes with value and speed graphs, masks with
  tracking, effect presets and OpenFX plug-ins.
- **AI tools, all on your computer:** the Object Mask tool selects an object
  with one click and tracks its outline across frames (AI Shape tracking).
  Remove Background has four models, for any subject, people in video, fast
  people and a clicked object. Models download on request from
  Preferences and run on the CPU or an NVIDIA GPU.
- **Color:** the Color Studio panel (Basic, Creative looks and LUTs, curves,
  wheels, HSL Secondary, vignette), Comparison View and Apply Match, Video
  Scopes, and HDR and log footage tone-mapped to the sequence.
- **Graphics:** text, shapes, images and video as layers in one graphic, with
  layer groups, responsive design, text styles, Roll/Crawl, templates, and
  typing straight into the Program Monitor.
- **Audio:** the Audio Track and Audio Clip mixers with automation, submixes,
  sends, inserts and a Mix track, plus Audio Studio, loudness matching,
  voice-over recording and meters with solo.
- **Export:** H.264, H.265, AV1, VP9, ProRes (including 4444 with alpha),
  DNxHR, image sequences and audio formats, on hardware encoders where the
  GPU has them, with captions, markers and metadata. SRT streaming and
  screen recording are built in.
- **Interface:** customizable workspaces and dockable, floating panels;
  remappable shortcuts with Classic Editing, Avid Media Composer, Final Cut Pro 7
  and DaVinci Resolve layouts; monitor overlays, guides, rulers and the
  button editor. Translated into German, Spanish, French, Japanese and Nepali.

## Performance

A1Edit is built to stay smooth on long, heavy sequences and on older
machines with few cores.

- **GPU decoding:** NVDEC on NVIDIA, VAAPI elsewhere on Linux, VideoToolbox
  on macOS and D3D11VA on Windows. If the hardware refuses a stream, that
  file falls back to multithreaded software decoding.
- **GPU compositing:** the monitors draw every layer through Vulkan, Metal,
  Direct3D 11 or OpenGL. Scale, rotation, opacity, dissolves, Color Studio, masks
  and blend modes all run on the GPU. Frames are decoded only as large as
  the monitor shows them.
- **Steady playback:** a render thread keeps six frames ahead while playing,
  and scrubbing always shows the latest frame you asked for. Audio is mixed
  ahead on its own thread, so a slow decode never stalls the interface.
- **Large timelines:** on 720 clips over 20 tracks, a scroll step takes
  2.8 ms and a zoom step 7.5 ms. Clips out of view do no work.
- **Same output as the preview:** export uses the same renderer as the
  monitors, offscreen, and pipes frames to `ffmpeg`. Without a GPU, a
  software renderer does the same math across all CPU cores.

## Keyboard

The default preset is Classic Editing Shortcuts. Press `?` for every shortcut, or switch to
the Avid, Final Cut Pro 7 or DaVinci Resolve layout in Keyboard Shortcuts.

| Key | Action |
| --- | --- |
| `Space` | Play / stop the active monitor |
| `J` `K` `L` | Shuttle back, stop, forward (repeat for 2×, 4×, 8×) |
| `←` `→`, `Shift+←` `→` | Step 1 or 5 frames |
| `↑` `↓` | Previous / next edit point |
| `I` `O`, `Shift+I` `O` | Mark In / Out, go to In / Out |
| `,` `.` | Insert / Overwrite from Source |
| `;` `'` | Lift / Extract In to Out |
| `Ctrl+K` | Add edit at playhead |
| `Q` `W` | Ripple trim previous / next edit to playhead |
| `Delete`, `Shift+Delete` | Clear, ripple delete |
| `Ctrl+D`, `Ctrl+Shift+D`, `Shift+D` | Video, audio, both transitions |
| `M`, `Shift+M` | Marker, next marker |
| `V` `A` `B` `N` `C` `Y` `H` | Selection, Track Select Forward, Ripple, Roll, Razor, Slip, Hand |
| `S` | Toggle snapping |
| `=` `-` `\` | Zoom in, out, to sequence |
| `Ctrl+Z`, `Ctrl+Shift+Z` | Undo, redo |
| `Ctrl+I`, `Ctrl+M` | Import, export |
| `Ctrl+S`, `Ctrl+O`, `Ctrl+N` | Save, open, new |
| `Ctrl+Q` | Quit (asks first if there are unsaved changes) |

On macOS, use `Cmd` in place of `Ctrl`.

## Command line and AI agents

Every command runs without a display, takes `--json`, and exits with code 1
and an error on stderr when it fails.

```sh
a1edit probe clip.mp4
a1edit new cut.a1edit intro.mp4 main.mp4      # put media end to end on V1/A1
a1edit info cut.a1edit
a1edit frame cut.a1edit 00:00:01:00 frame.png
a1edit presets
a1edit export cut.a1edit cut.mp4 --preset h264_nvenc
a1edit run list                               # every editing command
a1edit mcp cut.a1edit                         # MCP server for AI agents
a1edit mcp --attach                           # drive the open app instead
a1edit skill install                          # agent skill for the above
```

`A1EDIT_HWACCEL=off` forces software decoding, and `A1EDIT_HWACCEL=vaapi`
forces VAAPI.

## Build from source

You need Qt 6.9 or newer, FFmpeg 6 or newer with its development files, and
a C++20 compiler. [CONTRIBUTING.md](CONTRIBUTING.md) covers every platform.

```sh
# Any platform, with CMake
cmake -S . -B build-cmake -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-cmake

# Linux shortcuts
bin/build        # build/a1edit
bin/test         # about 600 unit tests: edits, decoders, both renderers, export, audio
bin/uitest-fast  # over 450 scripted UI tests, in parallel under Xvfb
bin/install      # Arch: makepkg -fsi, adds it to the app launcher
```

## Not built yet

What's left mostly needs other hardware, platforms or Adobe services:

- 5.1 and multichannel mixing (the mixer is stereo)
- Several projects open at once
- Wide-gamut working color spaces and HDR monitors
- VST3 audio plug-ins
- A native Windows on ARM build
- Adobe-only formats and cloud features (Team Projects, Frame.io, .mogrt,
  live After Effects compositions)

## Contributing

Bug reports, fixes and translations are welcome. See
[CONTRIBUTING.md](CONTRIBUTING.md) and the [Code of Conduct](CODE_OF_CONDUCT.md).
Report security problems privately, as [SECURITY.md](SECURITY.md) describes.

## License

Choose [MIT](licenses/MIT.txt) or [GPLv3 only](licenses/GPL-3.txt) for
[original A1Edit source](LICENSE) (`MIT OR GPL-3.0-only`). The combined desktop
application linked with GPL-enabled FFmpeg is distributed under [GPLv3](licenses/GPL-3.txt).
Dependencies retain their own licenses. See [component notices and source information](THIRD-PARTY-NOTICES.md).

See also the website's [privacy policy](https://a1edit.app/privacy)
and [terms](https://a1edit.app/terms).
