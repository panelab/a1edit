# Changelog

All notable changes to A1Edit are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions
follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.0.14-beta] - 2026-12-29

Exact-frame timeline focus, redesigned studio ruler and playhead, Export dialog overflow fix, zero-lag atomic AI/CLI batch engine, and complete first-class CLI/MCP tooling.

### Added

- Atomic **`edit_batch`** command and `Timeline::beginBatch()` / `endBatch()` transaction engine for zero-lag bulk AI/CLI edits in a single undo step and single UI repaint, plus `--args -` stdin JSON support in `a1edit run`.
- Complete first-class MCP/CLI tools for every major editing workflow: `title_add`, `synthetic_add`, full keyframe suite (`keyframe_add` batch + interpolation modes, `keyframe_list`, `keyframe_remove`, `keyframe_clear`, `keyframe_setInterpolation`, `keyframe_setHandles`), clip effect suite (`effect_setParams`, `effect_setEnabled`, `effect_reset`, `effect_reorder`, `effect_copy`), track & 16-slot mixer FX suite (`track_list`, `track_add`, `track_remove`, `track_set`, `track_fx_list`, `track_fx_set`, `track_fx_setParams`, `track_fx_preset`), transitions (`transition_list`, `transition_add`, `transition_remove`), audio (`audio_matchLoudness`, `audio_essentialSound`), playhead & timeline focus (`playhead_get`, `playhead_set`), selection (`selection_get`, `selection_set`), markers, captions (`caption_list`, `caption_set`, `caption_remove`, `caption_upgradeToGraphic`), and `preset_save`.
- Redesigned timeline top ruler and playhead: studio dark-slate ruler with 3-tier crisp ticks, refined upper In/Out range bar, sleek `2 px` render bar, clean shield playhead handle without a top spike, active 1-frame highlight column when zoomed in, hover ghost hairline with live timecode pill, and a **Center Playhead** (`◎`) toolbar button.

### Fixed

- Fixed exact-frame focusing on the timeline ruler: playhead snapping now checks screen pixel distance (`<= 6 px`, `12 px` with Shift) instead of forcing a 1-frame minimum snap radius when zoomed in, clicking inside a frame selects that exact frame (`Math.floor`), and zooming without a cursor anchor centers cleanly around the visible playhead or middle of the timeline.
- Fixed Export dialog body/footer overlap on shorter windows by always clipping `PDialog` bodies, backing the footer with an opaque `z: 10` surface, wrapping the left Destinations/Queue column in a clipped `ScrollView`, and clipping the middle Settings `ScrollView`.
- Eliminated GUI-thread lag during AI/CLI edits via O(changed)-clip fast diffing in `commandregistry.cpp` and coalesced agent action toasts in `AgentBridge`.

## [0.0.13-beta] - 2026-12-29

Premiere-style audio effects, complete factory presets across all audio effects, Essential Sound restoration, 16 track insert slots, and timeline drag/editing reliability fixes.

### Added

- Dedicated Premiere-style Clip/Track Fx Editors for **Hard Limiter** (Peak / True Peak mode, -100 to 0 dB Maximum Amplitude, -100 to +50 dB Input Boost, Look-Ahead, Release, Link Channels, and live Gain Reduction + Output meters) and **DeEsser** (interactive draggable frequency band spectrum graph, Broadband / Multiband mode, Threshold, Center Frequency, Bandwidth, Output Sibilance Only, and segmented LED Gain Reduction meter).
- Up to 16 audio track effect insert slots (auto-expanding as slots fill, with scrollable insert well and wider, sharper mixer strips) plus **Save Effect Chain as Preset…** in the Audio Track Mixer.
- Complete Premiere Pro-parity factory presets across all audio effects — including Parametric Equalizer (`Vocal Enhancer`, `Rap Vocals`, `Acoustic Guitar`, `Beefy Snare`, `Heavy Guitar`, `Kick`, `Loudness Maximizer`, `Old Time Radio`, `Generic Hi-Pass`, `Generic Low-Pass`, `Full Reset`, and more), DeNoise (`Light Noise Reduction`, `Moderate Noise Reduction`, `Heavy Noise Reduction`, `Hiss Reduction`, `Rumble Reduction`), DeEsser, Hard Limiter, Single-band Compressor, Multiband Compressor, Bass, Treble, Amplify, Dynamics, Reverbs, and Restoration effects.
- Direct **Save Preset** and **Delete Preset** buttons in Clip/Track Fx Editor and Essential Sound headers.
- **Rename…**, multi-effect **Save Preset…**, and **Undo** in Effect Controls right-click menu.
- Restored the **Essential Sound** panel name and docked it in the Editing, Effects, Essentials, and Audio workspaces, with clip filename header, Preset selector/save/delete, and Loudness Auto-Match + Reset controls.
- Musical `Frequency` (40–500 Hz) and `Harmonic Warmth` controls on the **Bass** audio effect.

### Fixed

- Fixed critical timeline drag, trim, and editing stalls: prevented `VisibleClipsModel` from resetting while clips are pinned during drags, committed zoom layout before starting clip/edge drags, fixed edge auto-scroll past the sequence end, and enabled dragging narrow clips directly on `ClipStrip`.
- Fixed **Amplify** (`gain`) silently doing nothing on audio tracks and running out of order after clip limiters — Amplify now runs in exact chain order on clips, tracks, and multichannel buses.
- Upgraded **Hard Limiter** with 4x oversampled True Peak limiting, **DeEsser** with phase-clean dynamic peaking EQ + bandpass sibilance detection, **Single-band Compressor** with live Gain Reduction metering, and smoother **DeNoise** behavior at light reduction amounts.
- Fixed **Parametric Equalizer** graph editing: dragging disabled bands auto-enables them, clicking anywhere on the graph sculpts the nearest band, double-clicking a handle resets gain to 0 dB, and band labels stay visible inside the graph bounds.
- Polished timeline track headers and Mix track row with sharper native typography and Premiere-style layout.

## [0.0.12-beta] - 2026-12-27

Pop the Program Monitor out to another display, edit multiple clips together and keep the picture moving after a seek.

### Added

- Open the Program Monitor in a resizable window with the arrow in its header or Ctrl+Alt+P (Command+Option+P on Mac). Close the window to dock it again.
- Center selected clips, graphics and nests in the frame with Ctrl+Shift+C (Command+Shift+C on Mac). Scale and rotation stay intact.
- Drag a selected edge to trim multiple clips together, or use the razor to split selected clips at the same frame. Hold Alt or Option to edit just one.

### Fixed

- Fixed playback freezes after backward seeks, rapid seeks inside nests and switching from trim preview to playback.
- Selection Follows Playhead prioritizes visible video and leaves unrelated voice-overs unselected.
- Nested clips remain draggable at overview zoom. Snapping uses the nearer edge, and keyboard track moves carry linked sound with the picture.
- Selected clips keep a visible outline when zoomed out. Narrow clips now also appear with software rendering.

## [0.0.11-beta] - 2026-12-27

This beta focuses on smoother timeline editing, more predictable selection and better image pasting.

### Fixed

- Selecting a single clip now narrows a multi-selection. Removing a clip clears stale mask and background-removal controls.
- Pasting respects the current system clipboard and preserves transparent images, including WebP. Text and graphics use the lowest available track above the video.

### Performance

- Reuse waveforms, thumbnails and paused frames while editing. Skip work for hidden timeline controls and covered layers.
- Limit scrub memory and release unused decoders when switching projects. Apple Silicon can use more hardware decoders.
- Avoid repeated autosaves when nothing has changed, reuse media search results and move startup scans off the UI thread.

## [0.0.10-beta] - 2026-12-25

Much faster project opening with cancel support, persistent media probe caching, and full backward and forward project compatibility across versions.

### Added

- Cancel button and Escape shortcut on the project opening overlay so opening a slow or unreachable project can be cancelled immediately.
- Persistent disk probe cache (`media-probes.json` in the media cache) and embedded media probe metadata in `.a1edit` project files so reopening projects resolves unchanged media without re-probing through FFmpeg.
- Project version metadata (`appVersion`, `minVersion`, `schemaVersion`) with forward-compatible loading and round-trip preservation of unknown top-level, project settings, organization, and media keys from newer versions.
- Backward compatibility for legacy `.pcro` (`premiercro`) projects alongside `.a1edit` v1 and v2 projects.

### Fixed

- Stop reading 8 MB per video synchronously for camera log detection while opening a project; defer log sniffing to background workers.
- Add per-file probe timeouts and immediate FFmpeg I/O interrupt cancellation so slow network/cloud drives or malformed streams can no longer stall project opening.
- Run project-open media probes on a dedicated I/O pool instead of contending with startup tasks on the global thread pool, skip `avformat_find_stream_info` when container headers are already complete, and fast-path standard 8-bit still image headers.
- Preserve custom audio channel maps (`channelMaps`) when relinking, moving, or collecting project media.

## [0.0.9-beta] - 2026-12-23

### Changed

- Import media in the background when dropping files on the timeline. Generate bin thumbnails and audio waveforms with less decoding.
- Press Shift+Enter to enter a nested sequence or cycle open sequence tabs. Tabs keep their width when selected.
- Highlight matching gaps across linked tracks and use square corners throughout the timeline.

### Fixed

- Improve Pen tool placement and keep mask feathering, inversion and opacity consistent between preview and export.
- Bundle Qt's offscreen plugin for Linux command-line use without a display.
- Skip duplicate winget submissions when a release job runs again.

## [0.0.8-beta] - 2026-12-23

Themes, colors and an interface font of your own, readable on any accent.

### Added

- Preferences > Appearance: pick any primary color, and the colors of the
  panels, background, text, focus outline, timeline, playhead, clips and
  selected clip, each with an eyedropper. Themes can be saved, imported and
  exported.
- Themes that look like Premiere Pro, Final Cut Pro and DaVinci Resolve,
  their colors, clip colors, corners and font included.
- The interface font can be chosen. Inter, Source Sans 3 and Open Sans come
  with A1Edit.

### Changed

- Windows and Linux use Inter for the interface instead of whatever font the
  system had. "System Font" in Preferences > Appearance brings that back.

### Fixed

- Menus, dropdowns, buttons and badges were unreadable with a pale accent
  (white text on it). Their text now turns dark on pale colors, and an accent
  used as text or an outline stays visible on any panel color.

### Performance

- A step of the Brightness slider on a 720-clip project: 6.8 to 5.8 ms.
- First start to the first frame on Linux: 1.4 to 1.2 s, as the interface no
  longer asks the desktop for its font unless that font is chosen.

## [0.0.7-beta] - 2026-12-22

A steady timeline while zooming, and much faster effects and exports.

### Fixed

- Zooming the timeline, also during playback, no longer shifts things about.
  Clip names stay whole at the left edge and narrow smoothly with their clip,
  waveforms reach the end of the view at every step, and nothing jumps when
  the zoom settles. While playing, the playhead stays in view.
- The box shown when resting on a clip closes when the view moves instead of
  being dragged along, and keeps its size while its text loads.
- Bokeh Blur at 100 % threshold: pure white blooms, on the GPU and the CPU.
  Projects that use a threshold of 99.9 % or more look different.

### Performance

- Effects drawn on the CPU: all 209 now take under 33 ms on a 1080p frame
  (14 cores). Glow 1,046 to 31 ms, Camera Blur 1,076 to 30 ms, Radial Blur
  233 to 30 ms, Volumetric Rays 215 to 27 ms.
- Exports on the CPU: 4K HDR10 20.7 to 6.3 s, HDR to SDR 14.3 to 5.3 s,
  720p 2.7 to 1.8 s, H.264 4.9 to 4.0 s, and an 8K clip with heavy effects
  334 to 17 s.
- A zoom step on 360 clips while playing: 11.4 to 6.6 ms (M3 Pro).

### Known issues

- A CPU export with several effects uses more memory than before
  (ProRes: 494 MB, up from 320 MB).

## [0.0.6-beta] - 2026-12-21

This release includes the timeline, recovery and export fixes from the unpublished 0.0.5-beta build.

### Fixed

- Timeline zoom preserves clip labels and thumbnails. Background saves and recovery protect newer edits across project tabs.
- Exports stage output and roll back failed replacements.
- Release publishing verifies uploaded assets before making downloads public.

### Changed

- Color Studio, Video Scopes, Graphics Studio and Audio Studio have new names. Classic Editing retains the existing shortcuts and project identifiers.
- Added the A1 Ocean accent, a link to licensing information in About and expanded package notices.

- Original A1Edit source is now available under MIT or GPL-3.0-only.
  Combined GPL-enabled FFmpeg builds remain under GPLv3.

## [0.0.5-beta] - 2026-12-21

### Fixed

- Clip names, badges, thumbnails, markers, keyframes and fade handles keep
  their proportions while zooming the timeline.
- Each project tab keeps its own Undo and Redo history and recovery file.
  Quitting checks for unsaved edits in background tabs.
- Background saves keep newer edits marked as unsaved. Recovery write
  failures show a warning, and same-named projects have separate backup histories.
- Exports stage files before replacing prior output. Failed replacements
  roll back, and missing caption or XMP files are reported.

### Performance

- Continuous thumbnails request fewer frames during zoom. Timeline cleanup
  waits for clip items to finish loading.

### Known issues

- On macOS, 4K playback can pause or drop frames at startup. Moving the
  editor between displays with different scaling can return it to the first screen.

## [0.0.4-beta] - 2026-12-19

Two speed fixes for clips with many effects.

### Performance

- Effect Controls: selecting another clip after one with many effects no
  longer stalls. Its blocks are taken down a few rows at a time: the select
  12 to 6 ms, the gap before the next frame 50 to 17 ms.
- Selecting a clip with many effects right after editing is back to 28 ms
  (35 ms in 0.0.3-beta): the script heap is now cleaned up while idle after
  an edit, not during the next click.
- Zooming the Effect Controls lanes no longer moves the keyframes of blocks
  off screen.

## [0.0.3-beta] - 2026-12-18

Several projects open at once, productions, mask path keyframes, color
management and a long list of speed work on big timelines and heavy clips.

### Added

- Projects open in tabs. Drag items onto another project's tab to copy them,
  and Reveal in Project finds a source in another open or production project.
- Productions: folders in the Project panel are folders on disk, projects
  share Color and Scratch Disks settings, and scratch disks can follow the
  Production folder.
- Masks: Mask Path keyframes with a stopwatch, navigator and lane; Perspective
  (4-Corner) mask tracking; masks can be edited with the graphics Pen.
- Color management and 16-bit exports, output gamut compression, and
  8-channel audio.
- Timeline: Close All Gaps and Close Gaps on Track, select all on a track or
  of a kind, Selection Follows Playhead picks gaps, the playhead can go past
  the sequence end, rectified and High-Contrast audio waveforms.
- Source Monitor: Insert and Overwrite video only or audio only.
- Export: the render bar shows which ranges will smart render, and why the
  rest re-encode.
- Audio: a Request Layout dialog, custom channel labels and layout presets,
  custom source channel maps in Modify Clip, and devices that switch live.
- Audio Plug-in Manager finds VST3 effects, each probed in its own process.
- Paste images and files from the clipboard, Copy Frame, Insert Emoji, a
  background box behind titles, "No Color" fills and strokes and an HSV
  picker.
- Project panel: sort by Date Imported, Date Modified and Type, and
  Ctrl+scroll or pinch to zoom thumbnails. Media Browser: Downloads first,
  favourite folders and newest-first sorting.
- Docks collapse to a slim rail when squeezed narrow.
- A new silver Shutter app icon.

### Changed

- Commands act on the focused, visible panel, panels take the keyboard when
  activated, and hovering a monitor points the transport keys at it.
- Gaussian Blur is 2.5-3.6x faster in software and software motion blur 4x
  faster, with the same picture.

### Performance

- Startup: the first frame comes about 0.4 s sooner; the Effects catalog and
  menu parts are made when first needed.
- Effect Controls on a clip with many effects: selecting it 35 to 3 ms,
  removing an effect from the middle 13 to 6 ms, a slider drag step and a
  playhead step over keyframes about twice as fast, and blocks below the
  first screen made a few rows at a time.
- The Properties panel reuses its cards: selecting a heavy clip 44 to 9 ms.
- An open History panel no longer costs about 100 ms per edit.
- Timeline: switching sequences and Add Track about 5x faster, zooming
  without stalls, only clips in view get items.
- Splitter drags and window resizes do less layout per frame.

### Fixed

- Quitting no longer hangs or crashes on macOS.
- Linux: Wayland no longer flags A1Edit as unresponsive at startup,
  dropdowns open inside the window, and right-click menus stay open.
- Timeline: edits made while playing aren't dropped mid-drag, Ripple Delete
  on a gap closes it, and zoomed-out clips leave no stale marks.
- Program Monitor: Fit keeps fitting after a resize, and masks and Pen
  points stay on the picture when zooming.
- Text fields keep Ctrl+A, copy, paste and Delete, and dragging selects text.
- Projects stay writable after clearing Project Read-Only.
- A missing sprite, image or impulse file is named in Effect Controls and
  stops an export.
- SRT streaming works with FFmpeg 8, short AV1 one-pass VBR exports keep
  their bitrate, and Wiggle Paths moves in Program and in exports.
- Motion tracking lands on its sequence and works under parented layers.

## [0.0.2-beta] - 2026-12-13

A fix for macOS and easier ways to install.

### Fixed

- macOS: A1Edit no longer crashes as it quits once its AI tools have
  loaded ONNX Runtime. Its environment is now released before the process
  exits; left to the runtime's own teardown, it locked a mutex that was
  already gone and ended in abort().

### Added

- One-line installs: `curl -fsSL https://a1edit.app/install.sh | sh` for
  macOS and Linux, `irm https://a1edit.app/install.ps1 | iex` for Windows,
  the Homebrew cask `panelab/tap/a1edit`, the Scoop bucket
  `panelab/scoop-bucket`, and `a1edit-bin` on the AUR. The scripts check
  each download against the release's SHA-256 checksums.
- A `no-update-check` file beside the program turns off A1Edit's own update
  checks, for package managers that update A1Edit themselves (Scoop, AUR).

## [0.0.1-beta] - 2026-12-12

The first public beta, for Windows, macOS and Linux, with updates built
in: later versions install from Help > Check for Updates. It runs on
macOS 13.3 Ventura or later (what the bundled ONNX Runtime needs), Windows
10 and 11, and Linux with glibc 2.35 or later (Ubuntu 22.04, Debian 12).
The changes below are since the earlier test builds.

### Added

- A first-start benchmark: half a minute after the first start, two short
  HD clips are decoded in the background. A processor too slow for HD is
  rated low-end, and the low-end settings are offered. The System Report
  shows the result.
- Updates: Help > Check for Updates, and a daily check (Preferences >
  General). macOS updates through Sparkle and Windows through WinSparkle,
  each with its own window, downloading the new .dmg or installer and
  restarting A1Edit. The Linux AppImage downloads its successor, checks
  its SHA-256 and replaces itself; a .deb is pointed at the release page.
  Every update is signed (EdDSA) and only signed ones install.
- The pointer over a mask's bounding box now says what a drag does, as
  in Premiere: two-way arrows on the side and corner handles (turned with
  the mask), the curved rotate arrow just past a corner, the move arrow on
  a vertex or inside.

### Changed

- Nine more panels (both mixers, Scopes, Audio Studio, Media Browser,
  Properties, Motion, Stock Images, GIFs) are created when first shown:
  startup is about 100 ms faster again on a two-core machine.
- Transition and effect shaders are split by family, so the GPU compiles
  only what is used: a first transition's pipeline compiles 3 to 10 times
  faster, and every composite draw uses a much smaller shader.
- Exports through a GPU encoder get their frames converted on the GPU,
  so FFmpeg does less work per frame.
- Heavy effects (camera blur, glow, bokeh) draw in bands, so one frame
  never holds the GPU long enough to trip a driver reset.
- A clip opened while paused waits for playback before opening a GPU
  decoder.
- CoreML (`A1EDIT_AI_PROVIDER=coreml`) uses ML Program on the processor
  and GPU with a model cache; it was slower than the processor before.
- On the timeline the trim bracket faces the pointer's side of the edit
  point, as in Premiere: inward over the clip, outward in the empty track
  past its edge.
- Hardware-decoded frames are copied off the GPU only when shown, not for
  every frame skipped on the way to one.
- Playback that falls behind skips ahead to where the clock will be,
  instead of making each late frame and falling further behind: 4K HEVC
  10-bit on a Ryzen 7 3700U laptop plays at 24-26 fps (0.6 fps before).
- `A1EDIT_PERF=1` logs which decoder (GPU or CPU) each file opened.
- The mask tools in the toolbar mask the clip's Opacity when no effect is
  picked in Effect Controls, so the picture is cut out at once and the mask
  shows under Opacity; with an effect picked (Gaussian Blur, say) they draw
  on it, as before. Unassigned masks were easy to mistake for broken ones.
- The line between Effect Controls' properties and its keyframe lanes can
  be dragged; the width is kept. Double-click puts it back.

### Fixed

- The modern Slide transition moved with its Elastic style on the GPU,
  whatever its setting.
- On macOS, a process that had used CoreML crashed when it quit.
- Building with CMake given Qt's folder as a prefix path linked the wrong
  FFmpeg and decoded wrongly.
- On Windows laptops with a Ryzen Vega iGPU (Ryzen 2000-5000 U and G
  series) exports rendered on the CPU after waiting 60 s for a Direct3D 11
  frame that never came, and after three such exports the GPU was turned
  off for exports. They render through Vulkan now, as the interface does.
- Those Ryzen Vega chips read as 2 GB graphics cards when the firmware
  gives them 2 GB of their own: the compatibility report called them short
  of GPU memory. They count as integrated graphics, with the system's
  memory behind them.
- A mask's outline and handles in the Program Monitor stayed where they
  were drawn when the monitor zoomed or panned, away from the picture.
- The packaged Windows build had no Vulkan headers, so it skipped the
  Vulkan check the interface makes before falling back to the CPU.

[Unreleased]: https://github.com/panelab/a1edit/compare/v0.0.14-beta...HEAD
[0.0.14-beta]: https://github.com/panelab/a1edit/compare/v0.0.13-beta...v0.0.14-beta
[0.0.13-beta]: https://github.com/panelab/a1edit/compare/v0.0.12-beta...v0.0.13-beta
[0.0.12-beta]: https://github.com/panelab/a1edit/compare/v0.0.11-beta...v0.0.12-beta
[0.0.11-beta]: https://github.com/panelab/a1edit/compare/v0.0.10-beta...v0.0.11-beta
[0.0.10-beta]: https://github.com/panelab/a1edit/compare/v0.0.9-beta...v0.0.10-beta
[0.0.9-beta]: https://github.com/panelab/a1edit/compare/v0.0.8-beta...v0.0.9-beta
[0.0.8-beta]: https://github.com/panelab/a1edit/compare/v0.0.7-beta...v0.0.8-beta
[0.0.7-beta]: https://github.com/panelab/a1edit/compare/v0.0.6-beta...v0.0.7-beta
[0.0.6-beta]: https://github.com/panelab/a1edit/releases/tag/v0.0.6-beta
[0.0.5-beta]: https://github.com/panelab/a1edit/compare/v0.0.4-beta...v0.0.5-beta
[0.0.4-beta]: https://github.com/panelab/a1edit/compare/v0.0.3-beta...v0.0.4-beta
[0.0.3-beta]: https://github.com/panelab/a1edit/compare/v0.0.2-beta...v0.0.3-beta
[0.0.2-beta]: https://github.com/panelab/a1edit/compare/v0.0.1-beta...v0.0.2-beta
[0.0.1-beta]: https://github.com/panelab/a1edit/releases/tag/v0.0.1-beta
