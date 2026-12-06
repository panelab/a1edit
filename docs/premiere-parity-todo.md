# Premiere parity: the small things

Worked through in order; each item is committed with a test (UI script in
`tests/ui/` or a unit test) and, where it touches a hot path, measured
against the perf-guard budgets. `[x]` done, `[ ]` open, `[-]` dropped (why).

## Timeline look
- [x] Default labels as Premiere: Video Iris, Movie (A/V) Violet, Audio Caribbean
- [x] Audio clip channel labels (L / R) at the clip's left edge, as Premiere (already there for stereo clips)
- [x] Audio crossfade drawn as Premiere's box: see-through, light outline, two crossing curves; Constant Power by default
- [x] Track header keyframe navigator (already there when expanded)
- [x] Audio master meter: S (solo) buttons (already there)
- [x] Monitor control tooltips (Select Playback Resolution, Select Zoom Level)

## Masks and Program Monitor
- [x] Live mask drags at frame rate, one undo step
- [x] Ellipse / rectangle vertices; Cmd-click add / delete vertex
- [x] Feather and expansion handles, dashed feather guide
- [x] Mask (1) group in Effect Controls
- [x] Anchor point target, drag to move the anchor
- [x] Drag outside a corner to rotate
- [x] Side handles scale width / height alone when Uniform Scale is off
- [x] Scale about the anchor point (the renderer scales about it)

## Perf sweep (perf-guard)
- [x] Timeline horizontal scroll at 500 clips: 0.81 ms a step
- [x] Timeline zoom at 500 clips: 8 to 2.3 ms a step
- [x] Project panel at 1000 items: import no longer hangs the app; scroll 1.0 ms a step; search debounced
- [x] Effect Controls: resize 4.4 ms a step (ruler fixed)
- [x] Panel resize: Effect Controls ruler 13 to 4.4 ms a step
- [x] Idle CPU with mixer and scopes open: 4.9 % to 0.1 %
- [x] Playback: about 3 ms of QML a frame (30 fps media), no hot spot
- [x] Memory: 432 to 441 MB over 400 edits and seeks, flat at idle

## From the audit
Timeline clips and bands
- [x] A1 Show Clip Keyframes lists every effect parameter (per clip; wide ranges fit the values in use)
- [x] A2 fx badge click opens the property picker
- [x] A3 Drag a band segment between two keyframes (both move together, one undo step)
- [x] A4 Right-click menu on band keyframes (interpolation, delete)
- [x] A5 Band draws Bezier / ease curves and Hold steps
- [x] A6 Bezier handles on band keyframes (picked Bezier keys; Ctrl breaks the pair)
- [x] A7 Band hover tooltip with the value
- [x] A8 Copy / paste band keyframes in the Timeline (at the playhead on the picked clip)
- [x] A9 Clip marker context menu
- [x] A10 Clip markers: double-click to edit, drag to move
- [x] A11 M with a clip selected adds a clip marker (a linked pair gets one each, one undo step)
- [x] A12 Razor Alt-click cuts one side of a linked pair
- [x] A13 Speed-ramp keyframe halves (drag splits a speed key into a ramp, Alt-drag moves both halves, halves meeting join)
- [x] A14 Open in Source loads the timeline instance (In/Out, matching frame)
- [x] A15 Typed relative timecode (+15) moves / trims the selection (keypad + or -, digits read as timecode)
- [x] A16 Nudge Clip Selection Up / Down (Alt+Up / Down)
- [x] A17 Select Nearest Edit Point as Ripple In / Out, Roll, Trim In / Out
- [x] A18 Toggle Trim Type
- [x] A19 Momentary tools (hold the key) (held longer than a tap: the last tool comes back on release)
Cursors
- [x] A20 Razor blade cursor
- [x] A21 Zoom magnifier cursor (+ / - with Alt)
- [x] A22 Track Select cursors
- [x] A23 Pen cursor
- [x] A24 Rate Stretch cursor
Ruler and markers
- [x] A25 Ruler right-click menu
- [x] A26 Marker menu: Go to Next / Previous Marker
- [x] A27 Marker menu: Ripple Sequence Markers, Copy Paste Including Markers
- [x] A28 Alt-drag a marker to give it a duration
- [x] A29 Marker selection on the ruler (click, Shift/Cmd-click; Delete clears them)
- [x] A30 Marker color submenu (every picked marker, one undo step)
- [x] A31 Cmd-click a timecode to switch to frames
Track headers
- [x] A32 (Panner Balance; Mute is not automated here yet) Audio track keyframes: Panner Balance, Mute
- [x] A33 Video track keyframes: Motion, effect parameters (track header menu; a clip's own pick wins)
Program Monitor
- [x] A34 Click the picture selects the topmost clip under the pointer
- [x] A35 Side handles drive Scale Width / Height when Uniform Scale is off
- [x] A36 Handle cursors per corner and edge
- [x] A37 Rotate cursor outside the corners (curved arc, turned to each corner)
- [x] A38 Crop handles
- [x] A39 Transform effect box and anchor
- [x] A40 Motion path spatial Bezier handles
Masks
- [x] A41 Several masks per effect (Mask (2), (3)); up to four, a still one's coverage cached (4.1 to 0.001 ms a frame)
- [x] A42 Mask buttons add a mask instead of replacing
- [x] A43 Rename a mask
- [x] A44 Mask header menu (Rename, Duplicate, Delete, Copy, Paste)
- [x] A45 Delete key deletes the picked mask
- [x] A46 Copy / paste a mask
- [x] A47 Inverted toggle on the mask header
- [-] A48 (our three methods differ from Premiere's: renaming would misname them) Track Method names as Premiere (Position, Position & Rotation, ...)
- [x] A49 Track Method per mask (kept with the mask, copied with it)
- [x] A50 Rotate a mask in the monitor
- [x] A51 Mask vertex corner / smooth (Alt-click), tangents (pen Bezier handles, Illustrator-style)
- [x] A52 Select several vertices (Shift-click; a drag moves them all, one undo step)
Effect Controls
- [x] A53 Effect header right-click menu
- [x] A54 Cmd / Shift-click selects several effects (Delete and Copy take them all)
- [x] A55 Stopwatch off asks before deleting keyframes
- [x] A56 Spatial Interpolation: Bezier
- [x] A57 Rove Across Time
- [x] A58 Motion: Anti-flicker Filter
- [x] A59 Commands: Next / Previous Keyframe, Add / Remove Keyframe
- [x] A60 Keyframe drag snaps to keys, In / Out, clip edges
- [x] A61 Up / Down arrows step a focused value (Shift x10)
Effects panel
- [x] A62 Accelerated / 32-bit / YUV badges and filters
- [x] A63 Set Selected as Default Transition
- [x] A64 Default transition marked in the list
- [x] A65 Preset Properties (scale / anchor to In or Out)
Monitors
- [x] A66 Wrench: Show Markers
- [x] A67 Wrench: Time Ruler Numbers
- [x] A68 Wrench: Show Audio Time Units (each monitor's wrench)
- [x] A69 Wrench: Closed Captions Display (Program wrench > Enable)
- [x] A70 Wrench: Display Color Management
- [x] A71 Safe Margins in the Source Monitor
- [x] A72 Source: Audio Waveform display mode (Display Mode > Audio Waveform)
- [x] A73 Source mini-ruler shows the media's markers (clips edited in take them)
- [x] A74 M in the Source Monitor adds a clip marker
- [x] A75 Drag In / Out marks on the mini-ruler
- [x] A76 Mini-ruler markers clickable
Trim Mode
- [x] A77 Drag in the Outgoing / Incoming panes trims (a frame per 4 pixels, one undo step)
- [x] A78 Out Shift / In Shift counters
- [x] A79 Apply Default Transitions button
Audio mixers
- [x] A80 Clip Mixer: Write Keyframes
- [x] A81 Clip Mixer: Show Channel Volume
- [x] A82 Clip Mixer: keyframable mute
- [x] A83 Track Mixer: record-enable button (R on each audio strip, the header's arm)
- [x] A84 Track Mixer: Show Audio Time Units (panel menu)
- [x] A85 Track Mixer: rename a track from the strip
Graphics / Lumetri / Project
- [x] A86 Shape layer: Mask with Shape (and Invert; inverted Mask with Text fixed too)
- [x] A87 Type tool drag makes a paragraph text box (lines wrap at the box, flush left)
- [x] A88 Properties panel: Text / Align / Appearance for graphics (font, size, B/I/U, text align; layer align; fill, stroke, shadow)
- [x] A89 Lumetri Vignette: Roundness
- [x] A90 Lumetri Look preview with arrows (arrows apply the previous/next look; the Program Monitor previews it)
- [x] A91 I / O while hover-scrubbing a thumbnail (already there, project-panel.json)
Follow-ups
- [x] A92 Ruler marker menu: Add / Edit for range markers (Add Range Marker from In to Out; right-click the bar edits it)
- [-] A93 (Premiere's gap menu has only Ripple Delete) Gap menu: Paste
- [x] A94 Effect Controls keyframe drag constrain (Shift snaps to the playhead, edges, marks and keys even with Snap off)
- [x] A95 Band keyframe drag Shift constrain (in time or level, whichever went further)
- [x] A96 Clip menu: Add Clip Marker / Clear Clip Markers
- [x] A97 Cmd+L Link
- [x] A98 Shift-drag scales the whole mask (about its center)
- [x] A99 Mask tracking wrench (Track Method) (wrench menu on Mask Path)
- [x] A100 Reorder effects by dragging in Effect Controls
- [x] A101 Source Monitor guides, rulers, grid (on the clip's frame, guides per clip)
- [x] A102 Wrench: Snap Graphics (titles and shapes snap to the frame and other clips; on by default)
- [x] A103 Clip marker hover tooltip
- [x] A104 Band keyframe glyphs for ease and hold (Effect Controls' shapes)
