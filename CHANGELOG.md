# Changelog

All notable changes to A1Edit are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions
follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.0.3-beta] - 2026-12-12

Speed on modest hardware: faster startup, much shorter GPU shader
compiles, lighter GPU exports, and low-end machines found by timing them.

### Breaking

- macOS 13.3 Ventura is now the oldest macOS supported (the bundled
  ONNX Runtime needs it); the app says so on anything older.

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

- Nine more panels (both mixers, Scopes, Essential Sound, Media Browser,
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

## [0.0.2-beta] - 2026-12-11

Hardware support: A1Edit should start and run on far more machines, from
old dual-core laptops and virtual machines to Intel and AMD integrated
graphics, Snapdragon laptops and older Linux distributions.

### Added

- Hardware video encoding with AMD AMF, Intel Quick Sync and Apple
  VideoToolbox, beside NVIDIA NVENC.
- A Windows ARM64 build (installer and portable .zip) for Snapdragon
  laptops, running natively instead of under emulation.
- Help > Save System Report writes a .zip with the report, the GPU and
  encoder checks and the logs, ready to attach to a bug report.

### Changed

- The Linux AppImage and .deb are built on Ubuntu 22.04 (glibc 2.35), so
  they start on Ubuntu 22.04 and Debian 12; ARM64 still needs glibc 2.39.
- The macOS builds bundle an FFmpeg built for macOS 12 instead of
  Homebrew's, which needed macOS 15.
- 17 rarely used panels are created the first time they are shown:
  startup is about 100 ms faster on a two-core machine.
- GPU caches share one budget, a third of the card's memory, across all
  monitors and the export, so 1 GB cards and VMs no longer run out.
- Exports decode the next frame while the GPU draws the current one.

### Fixed

- Startup recovers from a GPU hang after the first frame, and shared
  integrated-GPU memory is counted, so "GPU memory below the minimum" no
  longer appears wrongly.
- SRT live streaming froze after half a second with FFmpeg 7 and later,
  and the receiver got no sound.
- Typing in Effect Controls' Text box ran one-key shortcuts (H, I) instead
  of typing.
- Clip > Merge Clips ran the voice-over merge, a duplicate command id.
- A false "stopped unexpectedly" warning after command-line exports.
- Linked drags mirror across the video/audio divider, as in Premiere.

## [0.0.1-beta] - 2026-12-10

The first public beta of A1Edit, with installers for Linux (AppImage and
.deb, x86_64 and ARM64), Windows x64 (installer and portable .zip) and
macOS (Apple Silicon and Intel). Earlier test builds (0.1.0 to 0.2.0)
have been withdrawn; everything they had is part of this release.

- The installers carry ONNX Runtime, so the AI tools (Object Mask,
  Remove Background, AI Shape tracking) need only their models, which
  download the first time a tool is used.
- The version comes from one place, the VERSION file, and follows
  Semantic Versioning.

### Highlights

- Premiere-style Editing workspace: Source and Program monitors, Effect
  Controls, Project bin, tools, a multitrack timeline and audio meters.
- GPU decoding and compositing, Lumetri-style color, scopes and LUTs.
- Audio Track Mixer with automation (read, latch, touch, write), submixes,
  track effects and Safe During Write.
- Text-based editing with transcripts, filler-word and pause removal.
- Export through FFmpeg, plus XML, AAF, EDL and caption interchange.
- Installers for Linux (AppImage, .deb), Windows and macOS (Apple Silicon
  and Intel).

### Icons

- Every icon is redrawn in one style, closer to Premiere's: one stroke
  weight for all outline icons, the same rounded corners and 18-unit live
  area, and solid shapes for the tools and transport buttons (Snap is a
  solid magnet, the Pen a solid nib, Linked Selection a chain link).
- Rounded corners stay crisp at small sizes: a straight edge after a
  rounded corner no longer leans by a fraction of a pixel. Fills use the
  even-odd rule, so holes in a shape show through.

### AI selection and background removal

- The Object Mask tool shows the object under the pointer in red before
  you click, and a click masks that object (the clip's Opacity mask,
  ready for Mask Path tracking, one undo step). A bar over the picture
  adds Add and Subtract brushes (or hold Shift and Alt) that paint more
  of the object in or take some away, each stroke one undo step; Esc
  clears the selection, then puts the tool down. The tool's clicks no
  longer fall through to the mask path's vertex handles, and Alt-clicks
  no longer edit a vertex.
- With the optional MobileSAM model, the tool knows what objects are:
  a click on a shirt picks the person, on one cat the cat and not the
  sofa. Without it, the color graph cut picks as before (the bar offers
  the 44 MB download).
- Drag a box round an object with the Object Mask tool to mask what is
  inside it (a box picks a whole group or a thin object a click can
  miss); Add and Subtract strokes refine it as after a click.
- AI Shape tracking: the Object Mask bar's Track Backward, Both and
  Forward buttons (and AI Shape in Mask Path's tracking menu, for any
  mask) find the object again on every frame and key the mask's outline
  there, not just a box moved along: a person turning, a car coming
  closer, a hand opening keep a tight mask. Each frame's outline has the
  same 128 points, so shapes blend between keys, and a light pass over
  neighbouring frames calms the edge flicker. It stops where the object
  is lost and says so, Stop keeps what is tracked, and the whole run is
  one undo step. Polygon masks can now change shape over time (a shape
  key per frame); editing a vertex on a tracked frame changes that
  frame's shape.
- Measured: AI Shape tracking runs at about 0.4 s a frame (14 cores,
  all on a worker). On a 900-frame track (1.7 MB of shape keys) a
  frame's mask reads in 0.05 ms, the first read after an edit in 0.3 ms,
  and a vertex edit takes 2.4 ms.
- Remove Background has four AI methods: Any Subject (BiRefNet-lite:
  products, pets, cars, people, fine hair), Person (Video) (Robust Video
  Matting, steady from frame to frame), Person (Fast) (MODNet, light
  enough for older computers) and Clicked Object (MobileSAM, followed
  from the frame clicked through the clip). Like the other methods they
  analyze in the background, keep each frame's cut on disk, take the
  matte controls and bake to ProRes 4444; on stills too.
- AI Models in Preferences > Media Analysis lists the models with their
  size and license and downloads or removes them; ONNX Runtime comes
  with the first one. Downloads are checked against their SHA-256, and
  the models run on this computer. Nothing is linked at build time: the
  runtime is loaded when first needed (or from $A1EDIT_ONNXRUNTIME).
- Measured on a 14-core Linux machine: MobileSAM prepares a frame in
  0.5 s, then follows the pointer at 25 to 38 ms a step off the
  interface thread (0.1 ms on it); a stroke's mask lands in 7 to 11 ms
  of interface time. Remove Background on a 500 x 393 still: MODNet
  0.12 s, Person (Video) 0.2 s, Clicked Object 0.6 s, BiRefNet 11 s.
  BiRefNet peaks at 6.2 GB while it works and gives it back after (runs
  are one at a time); MobileSAM stays under 0.5 GB. Idle sessions are
  let go after two minutes.

### Fixes and speed

- The timeline stays smooth on long sequences. On 720 clips over 20
  tracks with keyframes on every clip: a scroll step costs 2.8 ms instead
  of 7.4, a zoom step 7.5 instead of 24, a track height change 9 instead
  of 34, Select All 6 instead of 19, adding a track 26 instead of 89, and
  a clip drag step half what it did. Clips on rows scrolled out of view
  and clips past the ends of the view no longer do any work.
- SRT streaming works on Windows (it fed ffmpeg through Unix pipes only);
  saving over an export preset works there too (the old file was still
  open), and word lists are written with plain line endings everywhere.
- Rendered files go beside a saved project again, and Replace With
  Clip's toast shows (a helper named `project` hid the project). The
  voice-over Stop square pulses while it records, as it was meant to.
- Track Point no longer freezes the interface on the click: the frame
  decodes on the tracker's thread (60 to 267 ms on 1080p long-GOP media,
  now 0.09 ms). OpenFX plug-ins are scanned in the background instead of
  before the first frame.
- Reverse streams through a scratch file: an hour-long clip took about
  4 GB of memory, now a few megabytes.
- The Cross Dissolve preview mixes the same on every CPU; binding loops in
  the Color panel and Replace Fonts are gone (the font list is no longer
  built at startup), and the Linux build has no warnings left.

### Interface

- GIFs (KLIPY) is a docked panel now, beside Stock Images and Stock
  Audio (Window > GIFs, or File > Search GIFs), instead of a window of
  its own; its search and choices stack when the panel is narrow.
- A photo or GIF dragged out of Stock Images or GIFs is carried as a
  small picture of its tile held by the middle; it used to be the
  thumbnail at full size, covering what it was being dropped on.
- Panel corners are yours to set: Preferences > Appearance > Panel
  corner radius, 0 (square) to 16 px. The default is a gentle 6 px on
  macOS and 4 on Windows; elsewhere the window manager's rounding until
  it is changed. Buttons and fields are a little rounder on macOS and
  Windows.
- The close cross on sequence tabs is larger and brighter.
- Select All (Cmd/Ctrl+A) in Effect Controls picks every keyframe of the
  clip shown; on the timeline with a band keyframe picked, every
  keyframe of that band.
- Selection Follows Playhead picks the topmost clip under the playhead
  when no targeted track has one there (titles on V2/V3 of a nested
  sequence were never picked).
- A clip edge dragged well past the clip's other end trims nothing;
  it used to leave a one-frame sliver a couple of pixels wide.
- macOS: the row under the title bar is gone. With the menus in the
  system's menu bar it held only the mode tabs and a few buttons; those
  are now in the header of the rightmost top panel group with room for
  them (Undo, Redo, playback volume, Preferences and Export always;
  Search, Maximize, Shortcuts and Quick Export where there is room), and
  the Import / Edit / Color / Export modes are in a new Workspaces menu
  with the workspaces. The row comes back while no such header is on
  show (Home, Import).
- Where a panel divider meets the divider between the top and bottom
  rows, a drag moves both at once under the four-way cursor.
- The status bar along the bottom is off by default (View > Status
  Bar turns it on). Without it, what is running in the background
  (exporting, rendering previews, importing) shows beside the buttons.
- Program Monitor: "Choose direct manipulation" at the left of the
  transport, as Premiere's: Transform, or Crop, which puts a Crop effect
  on the picked clip when it has none and shows its edges on the picture
  to drag. The default button row is Premiere's: Add Marker, In, Out,
  the transport, Lift, Extract, Export Frame, Comparison View and mute.
- Effect Controls: a hairline under every property and one rule under
  each effect's heading; the reset button is a small, dim turning arrow.
  A search field beside the filter shows only the effects and
  properties whose name has the text (an effect found by its own name
  keeps all its properties); Escape clears it.
- A number field resets on a double-click where it has a default
  (effect and transition settings, an audio effect editor's values and
  knobs); a single click still opens it for typing. Sliders in Effect
  Controls reset the same way. A field opened in the last column of a
  narrow panel opens leftwards instead of being cut off at the edge.
- The four-way move cursor is drawn by the app wherever it is used
  (keyframes, panel joints, handles in the monitors): Qt's own is a
  coarse bitmap on macOS.
- Keyframes on a clip's rubber band are smaller, and the line has a
  soft dark edge so it reads over a bright waveform.
- Audio Meters: the bars fill the panel beside a ticked scale down
  their right side, numbered every 6 dB with "dB" at its foot, as
  Premiere's. The master volume fader and the loudness readouts stay,
  and each can be turned off from the meters' right-click menu. The
  panel opens 96 px wide and widens to 260.

### Transitions

- On the timeline a transition is a bar under the clip's name, as in
  Premiere: dark with a light ramp that follows its curve, its name at
  the left, light with a white outline when picked. Audio transitions
  are named too. The fade handle rides the bar's inner corner; dragging
  it or the bar's edge shows how far it moved and the duration, and
  dragged back to nothing, "Transition will be cleared."
- Effect Controls for a transition is laid out as Premiere's: a preview
  that plays, Duration as timecode, Alignment, Show Actual Sources and
  the cut's A / fx / B timeline (drag the transition's ends or slide it
  across the cut), then Transition Timing, Surprise Me, the Visual Curve
  Editor, Type and the transition's own settings, each with a reset.
- Ease In and Ease Out for the classic video transitions, drawn and
  dragged on the Curve Graph. Cross Dissolve eases by 34 on each side
  unless set, as Premiere's does, so dissolves in older projects now
  start and end more gently; set both to 0 for the straight line.
- Cross Dissolve has Focus Amount, Focus Position and Invert Focus: the
  dissolve spreads out from a point, or in towards it.
- An audio transition's panel shows its fade curves.
- Cursors: the red trim bracket on a transition's edge, and the arrow
  with a small two-way arrow on a fade handle.

### Audio

- Every process, generator and analysis of Process Audio is listed in
  the Effects panel's Audio Effects folders, where Audition puts them
  (Normalize, Loudness Normalization and the fades under Amplitude and
  Compression; Truncate Silence, Clip Fix and Repair under Diagnostics;
  the generators under Generate), and found by Audition's and Audacity's
  names for them ("Delete Silence", "DeClipper", "Match Loudness",
  "Speech Volume Leveler", "Hiss Reduction", "Center Channel
  Extractor"). They were in the dialog alone. Applying one opens the
  dialog on it. Clip > Audio Effects lists the same folders.
- New effects, from Audition and Audacity: Chorus (up to twelve
  voices), Full Reverb, Shelf Filter and Graphic Phase Shifter.
- New processes: Gain Envelope and Fade Envelope, Pitch Bender (speed
  and pitch glide), Pitch Curve (the pitch glides, the length stays) and
  Sound Remover (learns the In/Out range and takes that sound out of the
  clip).
- Generate > Speech: text read out by the system's voice (say on macOS,
  espeak-ng on Linux, the speech synthesizer on Windows).
- Clip > Audio Processing > Crossfade Tracks: two selected audio clips
  on different tracks fade across where they overlap.
- Dynamics has Premiere's ten presets (All Dynamics Active, AutoGate,
  Expand, Hard Compression, Hard Limiting, Limiting, Medium Compression,
  Noise Gate, Soft Clip, Soft Compression).
- Dynamics' Clip Fx Editor is laid out as Premiere's: AutoGate,
  Compressor and Expander side by side with the Limiter and SoftClip
  under the Expander, each with its switch, knobs and a meter that
  shows what that section is doing while it plays. Knobs turn by
  dragging up or down (Shift for fine), by the wheel, or by typing the
  value; double-click for the default.
- An effect editor's Presets box shows the preset the values match,
  and "(Custom)" once one is changed. It used to stay on the last one
  clicked.

### Color

- The Style Browser has 51 style presets (was 12) in eight categories,
  a search across all of them, an All list, counts per category, and
  Up, Down and Enter to try and keep presets from the keyboard. It is
  larger, and says which preset is on show.

### Performance

- Zooming a long timeline no longer slows with its length. Every clip,
  on or off screen, worked out a hidden drop hint's width again on each
  zoom step. On 2,004 clips a zoom step went from 96 to 31 ms zoomed
  out and from 68 to 8 ms zoomed in (off-screen software renderer);
  4,002 clips now cost the same as 600.
- Menus open faster the first time. The Audio Track Mixer's effect slot
  menu is one menu for the whole mixer, its effect list made while the
  app is idle: its first opening went from 27.5 to 5.5 ms. The first
  opening of the Sequence menu went from 15.6 to 10.2 ms, the timeline
  clip menu from 20.2 to 14.8 ms (off-screen, GUI thread, to the first
  frame).

### Fixes

- Presets saved from an audio effect's editor were gone after a
  restart: they were written to the preferences file and never read
  back. The same held for about twenty other remembered choices (audio
  macros, the Clip Mixer's write mode, effect editor sizes, the Source
  Monitor's rulers and guides, the last import folder); all of them now
  come back.
- While a mask path (or a Pen shape) was being drawn, Undo reached past
  it and took back whatever was done before. Undo now gives back the
  path's last point and Redo puts it down again; with no points left it
  puts the pen down.
- Apply Video Transition (Cmd+D) and Apply Audio Transition
  (Cmd+Shift+D) ignored the selection and put one transition on the cut
  at the playhead. With clips selected they now go on every cut of the
  selection, video or audio alone, as one undo step; with nothing
  selected, on the playhead's cut as before.
- Playback held the first time it reached a transition: the graphics
  driver compiled the transition shader right then (2.3 s on Metal the
  first time after an install). It is compiled on the second frame
  drawn instead, before anything plays.
- A clip's tooltip opened over the track headers once the clip's start
  had scrolled out of view. Tooltips on anything wide (clips, bars along
  a ruler) now open beside the pointer, and every tooltip stays inside
  the window.
- Trimming a clip's edge while the sequence played stopped playback
  (the trim's preview parked the monitor on the edit point). Playback
  now carries on through a trim, as it does through a move.
- A voice-over take starts where the playhead is. With In and Out
  marked it used to jump back to In every time; that punch-in now needs
  the playhead at or before In. A punch-in whose In is the sequence's
  start is placed (it was kept on disk and not placed).
- A record track armed in one sequence could be a video track's number
  in another: the take showed on a video row and was never placed. The
  take goes to an audio track of the sequence on show, and a stale armed
  track is let go.
- The red dot on a take as it records is steady; pulsing, it read as
  the clip flickering.
- With In and Out marked, dragging in the lower half of the timeline
  ruler moved the In/Out range instead of the playhead. The ruler now
  always moves the playhead; the range moves from the grip in its
  middle, and In or Out from its ends. The range is shaded over the
  ruler's height instead of sharing the render bar's line.

### Windows and macOS packages

- Windows and macOS: the ffmpeg and ffprobe shipped with A1Edit are
  found beside the app, so the start-up check no longer asks you to
  install them; the Windows installer adds the Visual C++ runtime the
  app needs.
- The interface tries Vulkan before falling back to drawing on the CPU.
- macOS: Quit works after a dialog has been open; packages carry their
  own ffmpeg and ffprobe.

### Audio overhaul

- Rebuilt so they sound right: Multiband Compressor, DeNoise,
  Dynamics Processing, Hard Limiter, DeEsser, Pitch Shifter (a
  phase-locked phase vocoder) and Studio Reverb (a feedback delay
  network). Every audio effect is now a node in one real-time rack.
  It allocates nothing while playing and stays in sync with the
  picture by compensating for each effect's delay.
- New effects:
  - Dynamics: Upward Compressor, Expander, Transient Shaper, Leveler,
    Clipper, Loudness Maximizer, Noise Gate, sidechain keys, and Auto
    Duck.
  - Repair: Noise Reduction with Get Noise Profile, DeHiss, Wind Noise
    Reduction, DePlosive, DeBreath, DeCrackle, Mouth De-click, Click
    Remover with an AR-model detector, DeHummer with drift tracking,
    and DeReverb.
  - Space: Plate, Spring, Gated, Shimmer and Reverse Reverb.
  - Delay: Stereo, Multitap, Ducking and Analog Delay.
  - Modulation: Chorus, Flanger with through-zero flanging, Phaser,
    Rotary Speaker, Ensemble, Tremolo, Wahwah and Auto Filter.
  - Character: Distortion with Audacity's eleven types, Tape, Exciter,
    Formant Shifter, Pitch Correction and Doppler.
  - EQ: Filter Curve EQ, Linear Phase and dynamic bands in the
    Parametric Equalizer, Match EQ, Auto EQ for Speech, and Graphic EQ
    Matched mode.
- Audacity's Effect, Analyze and Generate menus for clip audio:
  - Edit: Change Speed, Tempo and Pitch, Sliding Stretch, Paulstretch,
    Spectral Edit and Remove Silences.
  - Track tools: Align Tracks, Trim Audio, Duplicate to New Track,
    Crossfade Clips and Tracks, and Mix and Render.
  - Macros and Repeat Last.
  - Envelope Follower: one clip's loudness becomes volume keys that
    duck the others or make them follow it.
  - DeHummer Learn Hum: 50 or 60 Hz and the harmonics, from the
    selection.
  - Plot Spectrum, Contrast and Statistics, with CSV export.
- Seeing the sound:
  - Spectrogram and Multi-view for clips, and clipping drawn in red.
  - Meters: VU, PPM, K-14 and K-20 ballistics, an RMS core, short-term
    LUFS and true peak, and a phase correlation meter.
  - Loudness Meter history, plus Sequence > Analyze Loudness with a
    dialogue-gated reading.
  - Effect editors draw what each effect does: EQ and filter curves,
    dynamics transfer curves, the waveshaper, delay taps, reverb decay
    with RT60, the noise print, the Phaser's swept notches, the gain
    each band gets in spectral repair, and a goniometer with a mono-sum
    check for stereo and modulation effects.
- Effect editors: presets, A/B compare, double-click to reset a
  slider, Shift to drag ten times finer, and remembered window sizes.
- Playback: gapless loop seams and Play at Speed. Keyframed effect
  parameters update every 64 samples.
- Breaking change: the audio Echo, Invert and Channel Mixer have their
  own effect types now, so they no longer load the video effects'
  settings. Older projects are converted when opened.

### Playback and stability

- macOS: smoother playback and scrubbing; stepping backward reuses the
  frames decoded on the way instead of seeking again.
- macOS: opened from the Finder or the Dock, A1Edit finds Homebrew's
  ffmpeg and ffprobe.
- Smooth playback on weak and GPU-less machines: Playback Resolution
  Auto, a software interface renderer where the only GPU is a CPU
  rasterizer, background work that leaves a core free for playback.
- GPU safety: a GPU that crashes or hangs A1Edit is remembered and
  skipped; GPU exports have a time limit and fall back to the CPU.
- Ripple Delete closes a gap on its own track when sync-locked tracks
  have clips across it; trim cursors on the timeline.
- Importing a clip no longer decodes all of it looking for captions it
  doesn't carry.
- Floating panel windows keep their panels when they are rebuilt.

[Unreleased]: https://github.com/panelab/a1edit/compare/v0.0.3-beta...HEAD
[0.0.3-beta]: https://github.com/panelab/a1edit/compare/v0.0.2-beta...v0.0.3-beta
[0.0.2-beta]: https://github.com/panelab/a1edit/compare/v0.0.1-beta...v0.0.2-beta
[0.0.1-beta]: https://github.com/panelab/a1edit/releases/tag/v0.0.1-beta
