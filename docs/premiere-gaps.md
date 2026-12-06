# Premiere features A1Edit is missing

This is my second TODO. `TODO.md` and `docs/todo.md` track what A1Edit already does against Premiere 24.x and 25.x; this file lists what Premiere has that A1Edit still lacks, up to Premiere 27.0 (November 2026). It has 1003 items in 11 macro sections.

I built it on 2026-12-04 from 768 pages of Adobe's Premiere help (helpx.adobe.com, the Premiere user guide table of contents), the 26.x and 27.0 "What's new" and release notes, and the Film Impact effect and transition lists. I then checked every item against `docs/todo.md` and the `src` tree and dropped the ones A1Edit already has. Where A1Edit has part of a feature, the item says what is missing.

**Legend.** `[ ]` not built, `[~]` partly built, `[x]` done, `[-]` dropped or skipped (search "skipped for now" for the cloud / AI / stock items). Items are numbered once across the whole file so I can refer to them by number.

| Section | Items |
|---|---|
| P1. Video effects | 101 |
| P2. Transitions | 114 |
| P3. Color Mode | 176 |
| P4. Color management, masks, Properties panel and speed | 136 |
| P5. Text-based editing, captions, graphics and templates | 87 |
| P6. Audio | 54 |
| P7. AI Assistant, generative media and search | 110 |
| P8. Collaboration and round trips | 77 |
| P9. Export, streaming and output | 60 |
| P10. Formats, cameras and hardware | 46 |
| P11. Projects, timeline, touch and accessibility | 42 |
| **Total** | **1003** |

## P1. Video effects (101)

The modern GPU effects Premiere added from 25.5 to 27.0 (most built with Film Impact), plus the Effects panel changes.

### P1.1 Modern video effects: Blur & Sharpen (25.5 to 27.0)

*Source: Adobe "Modern effects in Premiere" (Nov 2026), "List of effects and transitions"*

- [x] 1. **Bokeh Blur** effect under that name in Blur & Sharpen (Camera Blur already gives round bokeh) — done: Blur & Sharpen > Bokeh Blur, polygon irises (3 to 8 sides) or round, highlight boost, or the iris taken from another video track (fx_modern.cpp, GPU modernfx.frag + matching CPU)
- [x] 2. Bokeh Blur iris shapes: circle, hexagon and other polygon shapes — done: Blur & Sharpen > Bokeh Blur, polygon irises (3 to 8 sides) or round, highlight boost, or the iris taken from another video track (fx_modern.cpp, GPU modernfx.frag + matching CPU)
- [x] 3. Bokeh Blur custom shape taken from a layer or image — done: Blur & Sharpen > Bokeh Blur, polygon irises (3 to 8 sides) or round, highlight boost, or the iris taken from another video track (fx_modern.cpp, GPU modernfx.frag + matching CPU)
- [x] 4. **Channel Blur** (modern): blur each channel on its own, alpha included — done: modern Channel Blur, a Gaussian per channel incl. alpha, in RGB, HSV or YUV; the old one is Legacy > Channel Blur (Legacy), old projects keep it
- [x] 5. Channel Blur color modes: RGB, HSV and YUV — done: modern Channel Blur, a Gaussian per channel incl. alpha, in RGB, HSV or YUV; the old one is Legacy > Channel Blur (Legacy), old projects keep it
- [x] 6. Channel Blur uses a Gaussian kernel and replaces the legacy Channel Blur in place — done: modern Channel Blur, a Gaussian per channel incl. alpha, in RGB, HSV or YUV; the old one is Legacy > Channel Blur (Legacy), old projects keep it
- [x] 7. **Compound Blur** (modern) that takes any timeline layer (depth map, matte or clip) as the blur source — done: modern Compound Blur reads any video track's brightness (or the clip's own), with Invert
- [x] 8. **Directional Blur** (modern, GPU) with the legacy one moved to the Legacy folder — done: Directional Blur already runs on the GPU (the renderer's directional blur pass), so it stays in Blur & Sharpen
- [x] 9. **Focus Blur** effect: blur the frame edges to fake depth — done: Focus Blur with center, width, height, angle, feather; Rectangle, Round or Tilt Shift
- [x] 10. Focus Blur width and height of the sharp area — done: Focus Blur with center, width, height, angle, feather; Rectangle, Round or Tilt Shift
- [x] 11. Focus Blur point type (round focus area) — done: Focus Blur with center, width, height, angle, feather; Rectangle, Round or Tilt Shift
- [x] 12. Focus Blur Tilt Shift mode (a sharp band across the frame) — done: Focus Blur with center, width, height, angle, feather; Rectangle, Round or Tilt Shift
- [x] 13. **Gaussian Blur** (modern) with horizontal, vertical or custom-angle direction — done: Gaussian Blur > Blur Dimensions: both, horizontal, vertical or a custom Blur Angle
- [x] 14. **Radial Blur** effect: rotational blur around a center point — done: Radial Blur (spin) with center handle, sharp radius, feather and Slices that alternate direction
- [x] 15. Radial Blur anchor point — done: Radial Blur (spin) with center handle, sharp radius, feather and Slices that alternate direction
- [x] 16. Radial Blur feathering — done: Radial Blur (spin) with center handle, sharp radius, feather and Slices that alternate direction
- [x] 17. Radial Blur Slices option for a segmented look — done: Radial Blur (spin) with center handle, sharp radius, feather and Slices that alternate direction
- [x] 18. **Zoom Blur** effect: blur toward a point — done: Zoom Blur with center handle, sharp radius, feather, In/Out/Both
- [x] 19. Zoom Blur anchor and feathering — done: Zoom Blur with center handle, sharp radius, feather, In/Out/Both
- [x] 20. **Sharpen** (modern) edge contrast control in the new category — done: modern Sharpen (amount, radius, edge threshold); old one is Sharpen (Legacy)

### P1.2 Modern video effects: Color Correction

- [x] 21. **Color Mixer** effect (27.0 rename of Channel Mix): remix channels — done: Channel Mixer is now Color Mixer in Color Correction (same type, so old projects open with it), with Color Space RGB, HSV or YUV; folded into the clip's color table
- [x] 22. Color Mixer works in RGB, HSV or YUV space — done: Channel Mixer is now Color Mixer in Color Correction (same type, so old projects open with it), with Color Space RGB, HSV or YUV; folded into the clip's color table
- [x] 23. **Gradient Tint** effect: tint the clip through a gradient — done: Gradient Tint: Linear, Radial or Luma, two colors, angle, length, feather, 8 blend modes, amount
- [x] 24. Gradient Tint colors, angle and feathering — done: Gradient Tint: Linear, Radial or Luma, two colors, angle, length, feather, 8 blend modes, amount
- [x] 25. Gradient Tint type: Linear, Radial or Luma — done: Gradient Tint: Linear, Radial or Luma, two colors, angle, length, feather, 8 blend modes, amount
- [x] 26. **Hue/Saturation** effect: hue, saturation and lightness — done: Hue/Saturation (hue, saturation, lightness) with Colorize (hue, saturation at the picture's own lightness), in the color table
- [x] 27. Hue/Saturation Colorize option for a single-color tint — done: Hue/Saturation (hue, saturation, lightness) with Colorize (hue, saturation at the picture's own lightness), in the color table
- [x] 28. Color Correction category order and names as in Premiere 26+ (ASC CDL, Alpha Adjust, Black & White, Brightness & Contrast, Color Mixer, Color Pass, Color Replace, Gamma Correction, Gradient Tint, Hue/Saturation, Invert, Levels, Lumetri Color, ProcAmp, Tint, Video Limiter, Vignette) — done: ASC CDL, Alpha Adjust, Black & White, Brightness & Contrast, Color Mixer, Color Pass, Color Replace, Gamma Correction, Gradient Tint, Hue/Saturation, Invert, Levels, Lumetri Color, ProcAmp, Tint, Video Limiter and Vignette in Color Correction (the panel sorts by name); this app's Color Mode, Color Balance and Broadcast Colors stay too

### P1.3 Modern video effects: Distort and Generate

- [x] 29. **Magnify** (26.3 modern version): lens size control — done: modern Magnify (Distort): size, magnification, edge softness, border width and color, drop shadow, Center handle in the Program Monitor; old one is Magnify (Legacy)
- [x] 30. Magnify magnification amount — done: modern Magnify (Distort): size, magnification, edge softness, border width and color, drop shadow, Center handle in the Program Monitor; old one is Magnify (Legacy)
- [x] 31. Magnify edge softness — done: modern Magnify (Distort): size, magnification, edge softness, border width and color, drop shadow, Center handle in the Program Monitor; old one is Magnify (Legacy)
- [x] 32. Magnify border (width and color) — done: modern Magnify (Distort): size, magnification, edge softness, border width and color, drop shadow, Center handle in the Program Monitor; old one is Magnify (Legacy)
- [x] 33. Magnify drop shadow — done: modern Magnify (Distort): size, magnification, edge softness, border width and color, drop shadow, Center handle in the Program Monitor; old one is Magnify (Legacy)
- [x] 34. Magnify position handle in the Program Monitor — done: modern Magnify (Distort): size, magnification, edge softness, border width and color, drop shadow, Center handle in the Program Monitor; old one is Magnify (Legacy)
- [x] 35. **Fill** effect: solid color that keeps alpha — done: Fill: color, opacity, Invert fills the transparent part
- [x] 36. Fill color, opacity and invert — done: Fill: color, opacity, Invert fills the transparent part
- [x] 37. **Gradient** effect (26.2): linear or radial — done: Gradient: Linear or Radial, tone and ambient colors, repeats (mirrored or not), feather, grain, 8-bit or dithered, blend with original
- [x] 38. Gradient tone color and ambient color — done: Gradient: Linear or Radial, tone and ambient colors, repeats (mirrored or not), feather, grain, 8-bit or dithered, blend with original
- [x] 39. Gradient repeats — done: Gradient: Linear or Radial, tone and ambient colors, repeats (mirrored or not), feather, grain, 8-bit or dithered, blend with original
- [x] 40. Gradient feathering — done: Gradient: Linear or Radial, tone and ambient colors, repeats (mirrored or not), feather, grain, 8-bit or dithered, blend with original
- [x] 41. Gradient grain and texture to stop banding — done: Gradient: Linear or Radial, tone and ambient colors, repeats (mirrored or not), feather, grain, 8-bit or dithered, blend with original
- [x] 42. Gradient color depth option — done: Gradient: Linear or Radial, tone and ambient colors, repeats (mirrored or not), feather, grain, 8-bit or dithered, blend with original
- [x] 43. Generate category shows only 4-Color Gradient, Fill and Gradient (others move to Legacy) — done: Ramp, Lens Flare (old) and Lightning moved to Legacy; Generate keeps 4-Color Gradient, Fill, Gradient plus this app's extras (Fractal Noise, Particles, Audiogram, Progress Bar, Roll/Crawl)

### P1.4 Modern video effects: Lights & Glows

- [x] 44. **Echo Glow** effect: glow with echoing light trails — done: Lights & Glows folder: Echo Glow, Edge Glow, Glint, Lens Flare (Classic, Anamorphic, Starburst, Ring; streak intensity and angle; color), Light Leaks (drifting, with an occasional flare), RGB Split (directional or radial), Volumetric Rays, Wonder Glow
- [x] 45. **Edge Glow** effect: glow on outlines and contours — done: Lights & Glows folder: Echo Glow, Edge Glow, Glint, Lens Flare (Classic, Anamorphic, Starburst, Ring; streak intensity and angle; color), Light Leaks (drifting, with an occasional flare), RGB Split (directional or radial), Volumetric Rays, Wonder Glow
- [x] 46. **Glint** effect: short sparkles on highlights — done: Lights & Glows folder: Echo Glow, Edge Glow, Glint, Lens Flare (Classic, Anamorphic, Starburst, Ring; streak intensity and angle; color), Light Leaks (drifting, with an occasional flare), RGB Split (directional or radial), Volumetric Rays, Wonder Glow
- [x] 47. **Lens Flare** (26.5): flare shape choice — done: Lights & Glows folder: Echo Glow, Edge Glow, Glint, Lens Flare (Classic, Anamorphic, Starburst, Ring; streak intensity and angle; color), Light Leaks (drifting, with an occasional flare), RGB Split (directional or radial), Volumetric Rays, Wonder Glow
- [x] 48. Lens Flare streak intensity — done: Lights & Glows folder: Echo Glow, Edge Glow, Glint, Lens Flare (Classic, Anamorphic, Starburst, Ring; streak intensity and angle; color), Light Leaks (drifting, with an occasional flare), RGB Split (directional or radial), Volumetric Rays, Wonder Glow
- [x] 49. Lens Flare color — done: Lights & Glows folder: Echo Glow, Edge Glow, Glint, Lens Flare (Classic, Anamorphic, Starburst, Ring; streak intensity and angle; color), Light Leaks (drifting, with an occasional flare), RGB Split (directional or radial), Volumetric Rays, Wonder Glow
- [x] 50. **Light Leaks** effect (Lights & Glows, modern) with occasional flare — done: Lights & Glows folder: Echo Glow, Edge Glow, Glint, Lens Flare (Classic, Anamorphic, Starburst, Ring; streak intensity and angle; color), Light Leaks (drifting, with an occasional flare), RGB Split (directional or radial), Volumetric Rays, Wonder Glow
- [x] 51. **RGB Split** effect: channel offset for chromatic distortion — done: Lights & Glows folder: Echo Glow, Edge Glow, Glint, Lens Flare (Classic, Anamorphic, Starburst, Ring; streak intensity and angle; color), Light Leaks (drifting, with an occasional flare), RGB Split (directional or radial), Volumetric Rays, Wonder Glow
- [x] 52. **Volumetric Rays** effect: light rays from bright areas — done: Lights & Glows folder: Echo Glow, Edge Glow, Glint, Lens Flare (Classic, Anamorphic, Starburst, Ring; streak intensity and angle; color), Light Leaks (drifting, with an occasional flare), RGB Split (directional or radial), Volumetric Rays, Wonder Glow
- [x] 53. **Wonder Glow** effect: bright radiant glow — done: Lights & Glows folder: Echo Glow, Edge Glow, Glint, Lens Flare (Classic, Anamorphic, Starburst, Ring; streak intensity and angle; color), Light Leaks (drifting, with an occasional flare), RGB Split (directional or radial), Volumetric Rays, Wonder Glow

### P1.5 Modern video effects: Noise, Perspective, Stylize, Time

- [x] 54. **Bevel Alpha** back as a current GPU effect (27.0), out of Obsolete — done: Bevel Alpha back in Stylize as a GPU effect; the old one is Bevel Alpha (Legacy)
- [x] 55. **Long Shadow** effect: long flat shadow behind graphics — done: Long Shadow: angle, length, opacity, fade, color
- [x] 56. **Mosaic** (modern): polygonal and grid segmentation — done: modern Mosaic: Grid, Hexagon or Polygon cells, Softness, seed
- [x] 57. Mosaic Softness control (26.5) — done: modern Mosaic: Grid, Hexagon or Polygon cells, Softness, seed
- [x] 58. **Posterize** (27.0 modern): step intervals — done: modern Posterize: steps, phase shift per channel, saturation, exposure, amount (blend), Posterize Alpha Steps
- [x] 59. Posterize amount and phase shift for color splits — done: modern Posterize: steps, phase shift per channel, saturation, exposure, amount (blend), Posterize Alpha Steps
- [x] 60. Posterize built-in saturation and exposure — done: modern Posterize: steps, phase shift per channel, saturation, exposure, amount (blend), Posterize Alpha Steps
- [x] 61. Posterize blend with original — done: modern Posterize: steps, phase shift per channel, saturation, exposure, amount (blend), Posterize Alpha Steps
- [x] 62. **Posterize Alpha** option for stepped transparency — done: modern Posterize: steps, phase shift per channel, saturation, exposure, amount (blend), Posterize Alpha Steps
- [x] 63. **Strobe Light** (modern): duration, gap and easing per flash — done: modern Strobe Light: flash duration, gap, easing, intensity, base color, variation and hue variation per flash (seeded), Color or Transparent
- [x] 64. Strobe Light intensity and base color — done: modern Strobe Light: flash duration, gap, easing, intensity, base color, variation and hue variation per flash (seeded), Color or Transparent
- [x] 65. Strobe Light variation and hue variation for random colors — done: modern Strobe Light: flash duration, gap, easing, intensity, base color, variation and hue variation per flash (seeded), Color or Transparent
- [x] 66. **Emboss** (27.0 modern): amount, edge lighting and angle — done: modern Emboss: amount, light angle, softness, refraction, custom color with colorize, 8 blend modes
- [x] 67. Emboss refraction and distortion for surface warp — done: modern Emboss: amount, light angle, softness, refraction, custom color with colorize, 8 blend modes
- [x] 68. Emboss softness, custom color and built-in blend modes — done: modern Emboss: amount, light angle, softness, refraction, custom color with colorize, 8 blend modes
- [x] 69. **Bevel & Emboss** effect (27.0) — done: Bevel & Emboss: Inner, Outer, Emboss, Pillow; size, depth, angle, soften, highlight and shadow colors and opacities

### P1.6 Modern video effects: Transform and animation

- [x] 70. **3D Rotate** effect: full 3D rotation of the clip — done: 3D Rotate: X, Y, Z rotation, perspective, Show Back (a true projective warp)
- [x] 71. **Spin** effect: continuous rotation — done: Spin (the Spin behavior, now in Transform)
- [x] 72. **Spacer** effect: deliberate spacing between elements — done: Video Effects > Transform > Spacer lays a graphic's text and shape layers out in a column or a row with an even Spacing between their boxes, aligned at start, center or end; the group keeps its center, keyframed moves are carried along, pinned layers keep their pins (it acts on a graphic's layers; on a plain clip there is nothing to space)
- [x] 73. **Shrink** effect: animate the element smaller over time — done: Shrink, Move, Grow, Wiggle, Camera Shake in Transform: timed blocks like the behaviors, eased, seeded smooth noise, Camera Shake zooms to hide edges
- [x] 74. **Move** effect: smooth motion across the frame — done: Shrink, Move, Grow, Wiggle, Camera Shake in Transform: timed blocks like the behaviors, eased, seeded smooth noise, Camera Shake zooms to hide edges
- [x] 75. **Grow** effect: animate the element larger — done: Shrink, Move, Grow, Wiggle, Camera Shake in Transform: timed blocks like the behaviors, eased, seeded smooth noise, Camera Shake zooms to hide edges
- [x] 76. **Wiggle** effect: random lively motion — done: Shrink, Move, Grow, Wiggle, Camera Shake in Transform: timed blocks like the behaviors, eased, seeded smooth noise, Camera Shake zooms to hide edges
- [x] 77. **Camera Shake** effect: handheld shake on a locked shot — done: Shrink, Move, Grow, Wiggle, Camera Shake in Transform: timed blocks like the behaviors, eased, seeded smooth noise, Camera Shake zooms to hide edges
- [x] 78. **Auto Align** effect: place titles or logos in the layout automatically — done: Video Effects > Transform > Auto Align moves the clip's content (a graphic's layer bounds, or the cropped, scaled picture) to one of nine positions with horizontal and vertical margins, both axes or one; follows Motion and the effects above it, so a title or logo stays put when its text or size changes
- [x] 79. **Motion Tile** effect (27.0 rename of Clone To Transform): duplicate and animate copies with offset timing — done: Motion Tile tiles the picture with tile size, mirror edges and phase shift, and its Copies (up to 16) draw the layer again behind itself, each where Motion, Transform and the Behaviors had it Copy Delay frames earlier, moved by Copy Offset X/Y and fading by Copy Fade
- [x] 80. **Rounded Crop** effect: crop with rounded corners — done: Rounded Crop: four edges, corner radius, feather
- [x] 81. **Stroke** effect: outline text, shapes or footage — done: Stroke: width, Outside/Center/Inside, color, opacity, on the layer's alpha
- [x] 82. Animation presets bin from 25.5 (grow, pop, wiggle and light sweep on titles) — done: Effects panel > Animation Presets: Grow In, Pop In, Shrink Out, Slide In, Wiggle, Light Sweep, Pop and Sweep, Fade In and Out, built from the timed Transform effects and the new Light Sweep (Lights & Glows; Manual, Once or Repeat; GPU and CPU), so they fit any clip length

### P1.7 Effect workflow added in 25.5 to 27.0

- [x] 83. **Surprise Me** button on every modern effect and transition: random new look per click — done: Surprise Me on all 31 modern effects and 66 modern transitions: each setting picked near its good-looking range, one undo step per click
- [x] 84. Surprise Me in the Effect Controls header of the applied effect — done: a dice button in the effect's Effect Controls header, and a Surprise Me button by the transition's name in its Effect Controls
- [x] 85. **Film Impact Dashboard** style panel: live previews of all modern effects (Window > Extensions) — done: Window > Extensions > Dashboard: every modern effect (31) and transition (66) as a live tile by category, with search; resting on one plays it, a double-click or Apply puts it on the selected clips or at the playhead's edit
- [x] 86. Effects panel **thumbnail images** for every video effect and transition (27.0) — done: the grid button turns on a thumbnail in every effect and transition row, rendered off the GUI thread (image://fxpreview) only for rows in view; the hover card plays it larger
- [x] 87. Effects panel **preview videos** on hover (27.0) — done: hovering a row for 450 ms opens a preview card; transitions and animated effects loop in 110 ms steps only while the card is visible; previews cached in a 6 MB QCache
- [x] 88. **Preview from source**: see an effect on my own footage before applying it (27.0) — done: the film button in the Effects panel renders the preview on the selected clip's frame at the playhead instead of bars
- [x] 89. Improved Effects panel search with synonyms and fuzzy matching (27.0) — done: synonyms on effects and transitions (Bloom finds the glows, Pixelate finds Mosaic, Fade to Black finds Dip to Black) and, when nothing matches as typed, one-letter typos forgiven per word
- [x] 90. **Legacy** folder in the Effects panel holding replaced effects, each named "(Legacy)" — done: Video Effects/Legacy holds the replaced effects, each named (Legacy) (and Video Transitions/Legacy the transitions)
- [x] 91. Removed effects (26.0 list) shown as "will not render" with a warning on old projects — done: effects a project uses that this version lacks (removed, a plug-in, a newer release) are kept with their settings, draw nothing, show in Effect Controls and Properties as "… (will not render)" with a warning, and opening the project says which
- [x] 92. Effects panel categories reorganized by task (26.0 layout) — done: the list button in the Effects panel groups video effects by task: Correct Color, Blur and Sharpen, Stylize and Looks, Lights and Glows, Move and Animate, Distort and Warp, Key and Composite, Fix and Stabilize, Text and Overlays, Time and Utility, Immersive Video, Legacy (Obsolete folded in); transitions and audio keep their folders; remembered in the preferences
- [x] 93. Effect and transition renames carried in projects (Channel Mix to Color Mixer, Clone To Transform to Motion Tile) — done: renames keep the stored type: Channel Mixer saved in old projects opens as Color Mixer; Motion Tile is a new effect (there was no Clone To Transform here)
- [~] 94. Accelerated, 32-bit and YUV badges on each effect, with a filter for each — partly: an Accelerated (GPU) badge on each effect and transition and a GPU filter by the search; no 32-bit or YUV badges, since the GPU renderer passes 8-bit RGBA textures between effects and never works in YUV, so no effect would honestly earn them
- [~] 95. List of accelerated, 32-bit and YUV effects kept in the app — partly: effects::accelerated() keeps the list (every video effect but the ones drawn on the CPU: Fractal Noise, Audiogram, Progress Bar, Lightning, Particles, Remove Background); no 32-bit or YUV lists (see 94)
- [x] 96. Effect cards in the Properties panel: video effects, audio effects and masks as cards (27.0) — done: the Properties Effects tab shows Video Effects, Audio Effects (the linked sound) and Masks (Opacity's) as cards; each card folds open to its values, and an effect's own masks sit inside it as mask cards
- [x] 97. Drag effect cards to reorder processing order in Properties — done: drag a card's header up or down; an accent line shows where it lands and it moves in the processing order (one undo step)
- [x] 98. Enable, disable and reset from the effect card header — done: each card's header has on/off, Reset and Remove; mask cards have Delete
- [x] 99. Show or hide source-clip effects in Project panel thumbnails — done: Project panel tiles show the media with its master clip (source) effects, rendered off the GUI thread; the panel menu's Show Source Clip Effects in Thumbnails turns it off
- [x] 100. Effect Controls: keyframe on the last frame stays on the clip (no jump to the next clip) — done: keyframes set on or past the cut clamp to the clip's last frame; Next Keyframe stops there (keyframeOnLastFrameStaysOnClip)
- [x] 101. Manage incompatible plug-ins: list, disable and re-enable plug-ins that crash — done: Preferences > Graphics > Video Plug-in Manager lists every OpenFX plug-in with a switch; one that crashes A1Edit while loading or on its first frame is found on the next launch (a guard mark in a state file), switched off, marked and reported; switching it on loads it at once

## P2. Transitions (114)

The modern transition sets and the on-clip transition workflow.

### P2.1 Modern transitions: Motion

*Source: Adobe "Modern transitions in Premiere on desktop" (Nov 2026)*

- [x] 102. **Block Motion**: the frame breaks into a rotating 3D block between shots — done: Video Transitions/Motion, one GLSL source for GPU and CPU (transition_modern.glsl)
- [x] 103. **Flip Motion**: flip A into B vertically or horizontally — done: Video Transitions/Motion, one GLSL source for GPU and CPU (transition_modern.glsl)
- [x] 104. Flip Motion direction choice (vertical or horizontal axis) — done: Video Transitions/Motion, one GLSL source for GPU and CPU (transition_modern.glsl)
- [x] 105. **Fold Motion**: fold and unfold the clips like paper layers — done: Video Transitions/Motion, one GLSL source for GPU and CPU (transition_modern.glsl)
- [x] 106. **Pop Motion**: snap pop in or out between clips — done: Video Transitions/Motion, one GLSL source for GPU and CPU (transition_modern.glsl)
- [x] 107. **Pull Motion**: zoom pull of one scene into the next — done: Video Transitions/Motion, one GLSL source for GPU and CPU (transition_modern.glsl)
- [x] 108. **Spin Motion**: spin across the cut with momentum — done: Video Transitions/Motion, one GLSL source for GPU and CPU (transition_modern.glsl)
- [x] 109. **Spring Motion**: bouncy spring movement across the cut — done: Video Transitions/Motion, one GLSL source for GPU and CPU (transition_modern.glsl)
- [x] 110. **Travel Motion**: slide out and push in from any direction — done: Video Transitions/Motion, one GLSL source for GPU and CPU (transition_modern.glsl)
- [x] 111. Travel Motion direction choice — done: Video Transitions/Motion, one GLSL source for GPU and CPU (transition_modern.glsl)

### P2.2 Modern transitions: Dissolve

- [x] 112. **Blur Dissolve**: blur while dissolving — done: Video Transitions/Dissolve, modern GPU kinds
- [x] 113. Blur Dissolve blur amount — done: Video Transitions/Dissolve, modern GPU kinds
- [x] 114. **Burn Alpha**: parts of A burn away to reveal B — done: Video Transitions/Dissolve, modern GPU kinds
- [x] 115. **Dip To Color**: fade A to a chosen color, then to B — done: Video Transitions/Dissolve, modern GPU kinds
- [x] 116. Dip To Color color picker — done: Video Transitions/Dissolve, modern GPU kinds
- [x] 117. Dip To Color optional blur (blur-to-color look) — done: Video Transitions/Dissolve, modern GPU kinds
- [x] 118. **Luma Fade**: fade by brightness, light to dark or dark to light — done: Video Transitions/Dissolve, modern GPU kinds
- [x] 119. Luma Fade direction (light first or dark first) — done: Video Transitions/Dissolve, modern GPU kinds
- [x] 120. **Mosaic** transition: geometric tiles bridging the cut — done: Video Transitions/Dissolve, modern GPU kinds
- [x] 121. Modern Cross Dissolve, Dip To Black, Dip To White, Film Dissolve, Additive Dissolve as GPU versions with the old ones under Legacy — done: Cross Dissolve, Dip to Black/White, Film and Additive Dissolve already draw on the GPU (per-clip opacity and transition.frag kinds 41/42); no separate Legacy copies needed

### P2.3 Modern transitions: Grunge & Distort

- [x] 122. **Chaos**: random distortion that collapses or explodes into B — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 123. **Earthquake**: heavy camera shudder across the cut — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 124. Earthquake shake strength — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 125. **Flicker** transition: light flashes and exposure pulses — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 126. Flicker transformation, distortion and color controls — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 127. **Glass**: grid of refracting glass blocks — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 128. Glass block count and refraction amount — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 129. **Glitch** transition: digital artifacts, RGB split and signal tears — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 130. **Grunge**: film scratches, distressed textures and strobing — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 131. **Kaleidoscope**: rotating radial symmetry and mirrored facets — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 132. Kaleidoscope segment count — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 133. **Liquid Distortion**: fluid displacement that smears A into B — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 134. Liquid Distortion amount and scale — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 135. **TV Power**: CRT bright-line flash and tube distortion — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 136. **VHS Damage**: rolling frame slip, magnetic snow and tape color loss — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed
- [x] 137. VHS Damage noise and color-loss amounts — done: Video Transitions/Grunge & Distort, modern GPU kinds with Random Seed

### P2.4 Modern transitions: Lights & Blurs

- [x] 138. **Burn Chroma**: colorful burned edges with chromatic distortion — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 139. **Chroma Leaks** transition (non-VR): colored light leaks between shots — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 140. **Directional Blur** transition: blur along horizontal, vertical or custom angle — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 141. Directional Blur transition angle — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 142. **Flare** transition: lens flare hides the cut — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 143. **Flash** transition: bright burst over the cut — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 144. Flash color and brightness — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 145. **Glow** transition: brightening glow into B — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 146. **Lens Blur** transition: optical depth-of-field blur with bokeh shapes — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 147. Lens Blur bokeh pattern choice — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 148. **Light Leak** transition (non-VR): film burn and leak — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 149. **Light Sweep**: a beam sweeps across and reveals B — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 150. Light Sweep angle and width — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 151. **Phosphor**: phosphor glow fade with light trails — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 152. **Radial Blur** transition: spin blur toward or away from center — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 153. **Ray** transition: light rays burst across the cut — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 154. **Solarize** transition: solarized high-contrast pass — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 155. **Stripe**: bands of light across the cut — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 156. **Zoom Blur** transition: warp-speed zoom blur — done: Video Transitions/Lights & Blurs, modern GPU kinds
- [x] 157. Modern Cross Zoom (GPU) alongside the Legacy one — done: modern Cross Zoom (zoom blur, GPU); the old one is Cross Zoom (Legacy)

### P2.5 Modern transitions: Slide and Transformers

- [x] 158. **3D Roll**: roll the frame in 3D perspective — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 159. **Film Roll**: film rolling through a projector — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 160. **Roll** transition: rolling spin from A to B — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 161. Modern **Push** with any direction and easing — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 162. Modern **Slide**: motion style choice — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 163. Modern Slide speed control — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 164. Modern Slide bounce control — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 165. Modern Slide direction — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 166. Modern **Split** with sliding sections — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 167. **Stretch** transition: pull and warp into B — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 168. Modern **Whip** with high-quality motion blur — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 169. **3D Spin**: spin the clip in 3D into B — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 170. **3D Spinback** (26.2): stylized 3D spin with motion blur — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 171. 3D Spinback adjustable easing — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 172. **Frame** transition: an animated border slides or scales between clips — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 173. **Louver**: horizontal or vertical blinds — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 174. Louver orientation and blade count — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 175. **Mirror** transition: mirrored reflections during the cut — done: Video Transitions/Slide and Transformers; the replaced Push, Slide, Split and Whip moved to Video Transitions/Legacy
- [x] 176. Modern **Page Peel** (GPU) — done: Page Peel already draws on the GPU (transition.frag)
- [x] 177. **Slice**: slices slide, stagger or shift away — done: Transformers
- [x] 178. Slice count and stagger — done: Transformers
- [x] 179. **Wave** transition: rippling wave distortion — done: Transformers

### P2.6 Modern transitions: Wipe and Smart Tools

- [x] 180. Modern **Clock Wipe** (GPU) — done: Clock Wipe already draws on the GPU (transition.frag)
- [x] 181. Modern **Linear Wipe** with horizontal, vertical or diagonal angle — done: Video Transitions/Wipe, modern GPU kinds; the old Radial Wipe is Radial Wipe (Legacy)
- [x] 182. **Neon Wipe**: wipe with a glowing neon edge — done: Video Transitions/Wipe, modern GPU kinds; the old Radial Wipe is Radial Wipe (Legacy)
- [x] 183. Neon Wipe edge color and glow — done: Video Transitions/Wipe, modern GPU kinds; the old Radial Wipe is Radial Wipe (Legacy)
- [x] 184. **Panel Wipe**: sliding glass panels — done: Video Transitions/Wipe, modern GPU kinds; the old Radial Wipe is Radial Wipe (Legacy)
- [x] 185. **Plateau Wipe**: frames become tilting 3D planes — done: Video Transitions/Wipe, modern GPU kinds; the old Radial Wipe is Radial Wipe (Legacy)
- [x] 186. Modern **Radial Wipe** with polygon or round reveal — done: Video Transitions/Wipe, modern GPU kinds; the old Radial Wipe is Radial Wipe (Legacy)
- [x] 187. **Soft Wipe**: lens-style soft out-of-focus wipe — done: Video Transitions/Wipe, modern GPU kinds; the old Radial Wipe is Radial Wipe (Legacy)
- [x] 188. **Star Wipe**: star-shaped reveal — done: Video Transitions/Wipe, modern GPU kinds; the old Radial Wipe is Radial Wipe (Legacy)
- [x] 189. Star Wipe point count — done: Video Transitions/Wipe, modern GPU kinds; the old Radial Wipe is Radial Wipe (Legacy)
- [x] 190. **Stretch Wipe**: elastic stretch wipe — done: Video Transitions/Wipe, modern GPU kinds; the old Radial Wipe is Radial Wipe (Legacy)
- [x] 191. **Motion Camera**: camera-move transition pulling one scene into the next — done: Video Transitions/Smart Tools
- [x] 192. **Motion Tween**: automatic in-between animation for position, scale and rotation. Done: Video Transitions > Smart Tools > Motion Tween carries the picture from the outgoing clip's Motion (position, scale, rotation, read at each side of the cut) to the incoming one's, with a Crossfade amount; same shader on GPU and CPU
- [x] 193. **Shape Dissolve** (26.3): patterned dissolve — done: Smart Tools > Shape Dissolve: six shapes, direction, rotation, feather, timing spread
- [x] 194. Shape Dissolve shape choice — done: Smart Tools > Shape Dissolve: six shapes, direction, rotation, feather, timing spread
- [x] 195. Shape Dissolve direction — done: Smart Tools > Shape Dissolve: six shapes, direction, rotation, feather, timing spread
- [x] 196. Shape Dissolve motion — done: Smart Tools > Shape Dissolve: six shapes, direction, rotation, feather, timing spread
- [x] 197. Shape Dissolve feathering — done: Smart Tools > Shape Dissolve: six shapes, direction, rotation, feather, timing spread
- [x] 198. Shape Dissolve timing — done: Smart Tools > Shape Dissolve: six shapes, direction, rotation, feather, timing spread
- [x] 199. **Shape Flow**: flowing shape animation for transitions, backgrounds or accents — done: Video Transitions > Smart Tools > Shape Flow: circles, squares, diamonds or hexagons stream in along the angle and grow into place, lanes staggered, with a band of colored shapes (Color Lead, Color) running ahead of the reveal; Flow, Timing Spread, Random Seed, Surprise Me; the same shader on GPU and CPU. As a background or accent it works over a color matte or transparent video (the transition between them)
- [x] 200. **Text Animator**: preset text animations with alpha-based character isolation — done: besides the Text Animator and its Typewriter preset on text layers, Video Effects > Transform > Typewriter finds a graphic's characters from its alpha alone (lines by clear rows, characters by clear columns, accents and i-dots kept with their letter, Join Gaps Under for kerned pairs) and shows them one at a time: Characters per Second or a keyframable Progress, Start, Type Out at the End, a blinking Cursor; works on anything in a graphic (text, shapes, a logo or a video placed as an image layer), not on bare media clips, which reach the renderer as decoded frames
- [x] 201. **Typewriter**: reveal text or visuals one character at a time — done: besides the Text Animator and its Typewriter preset on text layers, Video Effects > Transform > Typewriter finds a graphic's characters from its alpha alone (lines by clear rows, characters by clear columns, accents and i-dots kept with their letter, Join Gaps Under for kerned pairs) and shows them one at a time: Characters per Second or a keyframable Progress, Start, Type Out at the End, a blinking Cursor; works on anything in a graphic (text, shapes, a logo or a video placed as an image layer), not on bare media clips, which reach the renderer as decoded frames
- [x] 202. Typewriter speed — done: besides the Text Animator and its Typewriter preset on text layers, Video Effects > Transform > Typewriter finds a graphic's characters from its alpha alone (lines by clear rows, characters by clear columns, accents and i-dots kept with their letter, Join Gaps Under for kerned pairs) and shows them one at a time: Characters per Second or a keyframable Progress, Start, Type Out at the End, a blinking Cursor; works on anything in a graphic (text, shapes, a logo or a video placed as an image layer), not on bare media clips, which reach the renderer as decoded frames
- [x] 203. Obsolete transitions folder for Checker Wipe, Checkerboard, Paint Splatter, Pinwheel, Random Blocks, Random Wipe, Spiral Boxes, Venetian Blinds, Wedge Wipe, Zig-Zag Blocks, Page Turn, Band Wipe, Band Slide, Page Peel — done: Video Transitions/Obsolete holds the 13 (Page Peel stays current: ours is the GPU one)

### P2.7 Transition workflow

- [x] 204. **Transition handles on clips** (26.0): create a transition by dragging a handle on the clip edge — done: the fade handles at a clip's top corners make a transition when dragged in (Premiere 24.5/26), and the transition's far edge drags its length
- [x] 205. Adjust transition length by dragging its on-clip handle — done: the fade handles at a clip's top corners make a transition when dragged in (Premiere 24.5/26), and the transition's far edge drags its length
- [x] 206. Timeline Display Settings toggle to show or hide video transition handles — done: Timeline Display Settings > Show Video / Audio Fade Handles
- [x] 207. Timeline Display Settings toggle to show or hide audio transition handles — done: Timeline Display Settings > Show Video / Audio Fade Handles
- [x] 208. Keyboard shortcuts to show or hide transition handles — done: Show Video / Audio Transition Handles commands, assignable in Keyboard Shortcuts (no default key, as in Premiere)
- [x] 209. Add or adjust fades on many selected clips at once by dragging one fade handle (25.5) — done: dragging one fade handle on a clip in a multi-selection fades every selected clip by the same length; where two selected clips meet, the cut cross-fades; one undo step per drag
- [x] 210. Cross-fade several selected edit points at once from the fade handles — done: dragging one fade handle on a clip in a multi-selection fades every selected clip by the same length; where two selected clips meet, the cut cross-fades; one undo step per drag
- [-] 211. Generative frames for a transition that needs more handle than the clip has (27.0) — skipped for now (cloud / AI / stock)
- [x] 212. Clip handle diagram in the "insufficient media" warning (shows how many frames are repeated) — done: Effect Controls draws A/B handle bars with repeated frames in the warning color, and replacing a transition on short media shows the Insufficient Media toast
- [x] 213. Move a cut and its transition together with one drag — done: dragging a transition's box between two clips moves the cut and the transition with it (a rolling edit, one undo step)
- [x] 214. Replace a transition by dropping another on it, keeping alignment and duration — done: a transition dropped on one already at the cut replaces it, keeping its duration and alignment
- [x] 215. Reposition the center of a transition (Center X/Y handle in the A/B preview) — done: a Center handle on the A and B previews in Effect Controls sets Center X and Y of transitions that have a center (one undo step)

## P3. Color Mode (176)

Premiere 27.0's Color Mode, which replaced the Lumetri panel workflow: the Clip Grid, Color Controls, Style modules, Custom Groups, the Color Monitor and its HUDs.

### P3.1 Color Mode: the mode and its workspace (27.0)

*Source: Adobe "Color Mode in Premiere", "Work in Color Mode", "Color Mode workflow"*

- [x] 216. **Edit / Color mode tabs** in the app header to switch the whole UI into Color Mode
- [x] 217. Color Mode workspace layout: Color Management, Color Controls, Clip Grid, toolbar and Color Monitor
- [x] 218. Workspaces kept per mode: each mode has its own workspace list
- [x] 219. Selecting the active mode tab again opens that mode's workspace menu
- [x] 220. Mode workspace menu: Reset to Saved Layout, Save Changes to this Workspace, Save as New Workspace, Edit Workspaces
- [x] 221. Clip Grid, Color Controls and Video Scopes panels each have horizontal and vertical orientations
- [x] 222. Color Mode keeps the sequence playhead and selection in step with Edit mode
- [x] 223. Warning when a sequence's color setup was set from the first clip (such as iPhone HLG) and may be wrong
- [-] 224. Lumetri Color panel retired: Lumetri effects edited in Properties and Effect Controls only (keep for old projects) — dropped: the Lumetri Color panel stays alongside Color Mode, since older projects and Lumetri users rely on it

### P3.2 Color Mode: Clip Grid

- [x] 225. **Clip Grid** panel: every clip of the sequence as a color-accurate thumbnail with effects, in sequence order
- [x] 226. Clip Grid flattens all video tracks into one row in record order
- [x] 227. Superimposed clips that start at the same frame stack in track order
- [x] 228. Disabled clips and clips on disabled tracks are left out of the grid
- [x] 229. Current clip outlined in white, always the one under the playhead
- [x] 230. Click a thumbnail to make it current and move the playhead to its first frame
- [x] 231. Up and Down arrows: previous and next clip in the grid
- [x] 232. Left and Right arrows: one frame back and forth
- [x] 233. J-K-L shuttle in Color Mode
- [x] 234. Row mode (single row or column) and Grid view (many rows and columns)
- [x] 235. Drag the panel edge to resize every thumbnail in Row mode
- [x] 236. Thumbnail size slider in Grid view
- [x] 237. Set Clip Thumbnails: First Frame, Middle Frame or Last Frame
- [x] 238. Show Hidden Clips button with a hidden badge
- [x] 239. Show Metadata button: up to two lines under each thumbnail
- [x] 240. Metadata choices: Label, Clip Name, Sequence Start Frame, Codec, Color Space, Shot Number, Track Number
- [x] 241. Marker badge on thumbnails of clips that carry markers
- [x] 242. Visibility badge on thumbnails
- [x] 243. Metadata hides on its own when thumbnails get too small
- [x] 244. Filter: All Clips, Selected, Graded, Ungraded
- [x] 245. Filter by Label
- [x] 246. Sort by Source, Date Created, Frame Rate, Resolution, Scene, Sequence Timecode, Clip Timecode, Name, Codec
- [x] 247. Right-click a thumbnail: Copy, Paste grade
- [x] 248. Right-click: Add to Selected Groups, Remove From Group, Select Group Operations
- [x] 249. Multi-select thumbnails to build a group or compare
- [x] 250. Clip Grid placement on the right as a column, or along the bottom or middle as a row

### P3.3 Color Mode: Color Controls and operations

- [x] 251. **Color Controls** panel showing every control of the selected operation with no scrolling of collapsed groups
- [x] 252. Operations area across the top of Color Controls
- [x] 253. **Operation levels**: Clip, Custom Group and Sequence
- [x] 254. Fixed order of operations: Clip first, then Custom Group, then Sequence
- [x] 255. **Adjust** operations (corrective) and **Style** operations (creative)
- [x] 256. Default **Adjust 1** clip operation on every clip
- [x] 257. Add Operation (+) menu at each level
- [x] 258. Rename an operation
- [x] 259. Duplicate operations
- [x] 260. Rearrange operations by dragging
- [x] 261. Toggle one or more operations off and on
- [x] 262. Reset one or more operations
- [x] 263. Move operations to a different level
- [x] 264. Delete operations
- [x] 265. Only Clip operations can be keyframed, masked and tracked
- [x] 266. Edit-mode Properties Color section drives the first Clip Adjust operation; deleting it hands control to the next one
- [x] 267. Color Controls options: Show Labels on or off
- [x] 268. Layout: Automatically Choose Layout, Wrapping panel (tall), Centered panel (wide)
- [x] 269. Color Control Options: link horizontal and vertical sensitivity
- [x] 270. Color Control Options: horizontal sensitivity
- [x] 271. Color Control Options: lock to angle or axis
- [x] 272. Color Control Options: directional stability
- [x] 273. Color Control Options: sensitivity modifier key and multiplier
- [x] 274. Color Control Options: Nudge and Shift Nudge step sizes

### P3.4 Color Mode: two-dimensional controls

- [x] 275. Latching controls: click once to latch, drag to adjust, click again or press Return or Escape to accept
- [x] 276. Click-and-hold drag to adjust without latching
- [x] 277. 2D controls: vertical drag is the main adjustment, horizontal drag the secondary one
- [x] 278. Arrow keys nudge a latched control in fine steps
- [x] 279. Hold Option/Alt to slow the adjustment rate
- [x] 280. Hold Shift to constrain a 2D drag to one axis
- [x] 281. Keyboard shortcuts to latch each Adjust control
- [x] 282. Transmit Device Playback shows the change on the external display while adjusting

### P3.5 Color Mode: Adjust operation controls

- [-] 283. **Auto Color** button: sets global Exposure, Temperature and Tint from the frame at the playhead — skipped for now (cloud / AI / stock)
- [-] 284. Auto Color submenu: Auto Exposure only, Auto White Balance only — skipped for now (cloud / AI / stock)
- [-] 285. Auto Color works in SDR and HDR output color spaces — skipped for now (cloud / AI / stock)
- [x] 286. **Global** button targeting the whole tonal range
- [x] 287. **Zones**: automatically analyzed Shadow zone
- [x] 288. Zones: Highlight zone
- [x] 289. Zones: Midtone zone
- [x] 290. Zone-specific Exposure, Temperature, Balance and Saturation
- [x] 291. Contrast as a 2D control: amount vertically, pivot horizontally
- [x] 292. Shadows roll off smoothly into black with Contrast
- [x] 293. Exposure control with Black tweak
- [x] 294. Temperature control
- [x] 295. Balance control (tint axis as a 2D control)
- [x] 296. Saturation control
- [x] 297. White Balance eyedropper
- [x] 298. **Color Shift** group: Sat Shift, Color Shift (hue) and Lum Shift
- [x] 299. Hue swatches to pick the color a Shift control targets
- [x] 300. Sat/Hue/Lum Shift: vertical drag changes the value, horizontal drag widens or narrows the hue range
- [x] 301. **Texture** control (2D)
- [x] 302. **Sharpness** control (2D): amount vertically, threshold horizontally
- [x] 303. Texture and Sharpness slider mode
- [x] 304. Advanced Texture/Sharpness: Amount, Radius, Threshold

### P3.6 Color Mode: Style operations and modules

- [x] 305. **Style Browser** with Style Presets and Modules tabs
- [x] 306. Style preset categories with live preview in the monitor
- [x] 307. Shift-click to add several modules at once
- [x] 308. Swap button: replace the whole style
- [x] 309. Add (+) button: add modules or another preset to a style
- [x] 310. Collapse or expand one module or all modules
- [x] 311. **Pin controls** inside a style
- [x] 312. Replace Module from the right-click menu
- [x] 313. Drag modules to reorder
- [x] 314. Mute all controls of a module
- [x] 315. Copy and paste all Style Modules
- [x] 316. Delete all Style Modules
- [x] 317. Save Style Preset
- [x] 318. Manage Style Presets on disk (macOS and Windows locations)
- [x] 319. Default **Sequence Style** operation on every new sequence
- [x] 320. Omit video tracks from Sequence operations
- [x] 321. Module: **Color & Contrast** (global-only Contrast, Exposure, Temperature, Balance, Saturation)
- [x] 322. Module: **Color Shift** (Sat Shift, Color Shift, Lum Shift with hue swatches)
- [x] 323. Module: **Contrast Kit**: Compression
- [x] 324. Contrast Kit: Range
- [x] 325. Contrast Kit: Highlights and Shadows
- [x] 326. Module: **Detail** (Texture and Sharpness with Amount, Radius, Threshold)
- [x] 327. Module: **Film Color**: Negative
- [x] 328. Film Color: Print
- [x] 329. Film Color: Strength
- [x] 330. Module: **Flare**: Flare amount
- [x] 331. Flare: Midtone Protection and Highlight Protection
- [x] 332. Flare: Highlight Balance, Shadow Protection and Shadow Balance
- [x] 333. Module: **Midtones**: Slope
- [x] 334. Midtones: Compensation and Range/Pivot
- [x] 335. Module: **Variable Vibrance** (50% default, 0-49% and 51-100% bands)
- [x] 336. Module: **Vignette**: Amount/Feather
- [x] 337. Vignette module: Size/Roundness and Aspect
- [x] 338. Vignette module: Center and Angle
- [x] 339. Vignette module: Color B/W, Softness and Opacity
- [x] 340. Look (LUT) operation in Color Mode

### P3.7 Color Mode: Custom Groups and grade management

- [x] 341. **Custom Groups**: one operation shared by many clips
- [x] 342. Overlapping groups: a clip in several groups at once
- [x] 343. Build a group from Clip Grid filter and sort results
- [x] 344. Add a clip to a group by drag and drop
- [x] 345. Add a clip to grouped operations by copy and paste
- [x] 346. Remove clips from a group
- [x] 347. Rename groups
- [x] 348. Copy and paste of grades organized by level, operation, control group, control and zone
- [x] 349. **Paste and Replace**
- [x] 350. **Paste and Append**
- [x] 351. **Paste as Clip Operations**
- [x] 352. **Paste to Preserve Group Relationships**
- [x] 353. Paste Grade to This Clip and Paste Grade to Selection submenus
- [x] 354. Copy and paste operations with their keyframes
- [x] 355. Copy a single control or zone between clips

### P3.8 Color Mode: Color Monitor and comparison

- [x] 356. **Color Monitor** with Sequence mode and Clip mode on the time ruler
- [x] 357. Clip mode limits the ruler to the current clip and loops it
- [x] 358. **Solo mode**: hide overlays and composited layers to see only the current clip
- [x] 359. Mask controls stay editable while Solo is on
- [x] 360. RGB channel selection (view R, G or B alone)
- [x] 361. Monitor buttons: Previous/Next Marker, Previous/Next Edit Point (clip), Play, Loop
- [x] 362. Toggle Proxies button
- [x] 363. **Global FX Mute** button (effects off, color management stays on)
- [x] 364. Audio Mute button on the Color Monitor
- [x] 365. **Add Color Reference Marker**
- [x] 366. Comparison View of a graded clip against its ungraded original
- [x] 367. Comparison of two clips picked in the Clip Grid
- [x] 368. Comparison against a Color Reference Marker frame
- [x] 369. Reference List with Show All Markers and Ignore Selection in Timeline
- [x] 370. Remove from Comparison and Clear Pinned Reference
- [x] 371. Swap Sides button
- [x] 372. Drag the split edge; double-click resets it to the middle
- [x] 373. Split Horizontal and Split Vertical buttons
- [x] 374. Scrub the reference thumbnail to change the comparison frame

### P3.9 Color Mode: HUDs and Video Scopes panel

- [x] 375. **Heads-Up Displays**: a scope drawn over the image for the control being adjusted
- [x] 376. HUD Video Scope Graph picked per control
- [x] 377. HUD Min and Max lines on Waveform and Parade HUDs
- [x] 378. HUD Reference White line on HDR outputs
- [x] 379. HUD Hue Angles graticule on vectorscope HUDs
- [x] 380. HUD Texture graphs for Texture controls
- [x] 381. Show a control's HUD without adjusting (click once without moving)
- [x] 382. Preference: Show HUDs when using Color Controls
- [x] 383. HUD positioning: Anchor to Program Monitor, Freeform, Anchor to Tools Tray
- [x] 384. HUD Size and Placement
- [x] 385. HUD Scope Opacity and Overlay Opacity
- [x] 386. HUD Saturation setting
- [x] 387. HUD Show number values
- [x] 388. **Video Scopes** panel layout: Automatic, Grid, Horizontal, Vertical
- [x] 389. Add Scopes menu: Vectorscope, Waveform Monitor, Parade, Overlay
- [x] 390. Scope scales: 10-bit code values, Percentage, HDR nits
- [x] 391. Video Scope Settings: Scope Opacity and Overlay Opacity

## P4. Color management, masks, Properties panel and speed (136)

Color spaces and tone mapping, the 26.0 mask redesign, AI Object Mask details, HSL and Luminance masks, Properties panel cards and the 27.0 Speed/Duration changes.

### P4.1 Color Management: color spaces and setups

*Source: Adobe "Color Management options", "Customize color setup presets", "Tone mapping in Premiere"*

- [x] 392. Input color space: **ACEScct** — *(A1Edit: Source Settings / Color Management override; ACES CCT curve and AP1 gamut on CPU and GPU)*
- [x] 393. Input color space: Leica L-Log / Rec. 2020 — *(A1Edit: L-Log curve on a Rec. 2020 gamut)*
- [x] 394. Input color space: ARRI LogC4 / Wide Gamut 4 — *(A1Edit: LogC4 curve and AWG4 gamut)*
- [x] 395. Input color space: Canon Log / Cinema Gamut — *(A1Edit: Canon Log, Cinema Gamut)*
- [x] 396. Input color space: Canon Log2 / Cinema Gamut — *(A1Edit: Canon Log2, Cinema Gamut)*
- [x] 397. Input color space: Canon Log3 / Cinema Gamut — *(A1Edit: Canon Log3, Cinema Gamut)*
- [x] 398. Input color space: DJI D-Log / D-Gamut — *(A1Edit: D-Log, D-Gamut)*
- [x] 399. Input color space: Red Log3G10 / Wide Gamut — *(A1Edit: Log3G10, REDWideGamutRGB)*
- [x] 400. Input color space: Sony S-Log / S-Gamut — *(A1Edit: S-Log, S-Gamut)*
- [x] 401. Input color space: Sony S-Log2 / S-Gamut — *(A1Edit: S-Log2, S-Gamut)*
- [x] 402. Input color space: Sony S-Log3 / S-Gamut3 (the non-Cine gamut) — *(A1Edit: S-Log3 with S-Gamut3 (not .Cine), told apart in detection too)*
- [x] 403. Input color space: Fuji F-Log on a Rec. 2020 gamut (Premiere's naming) as well as F-Gamut — *(A1Edit: F-Log on Rec. 2020 beside the F-Gamut choice)*
- [x] 404. Input color space: DCDM X'Y'Z' — *(A1Edit: DCDM X'Y'Z' (gamma 2.6, 52.37/48 white), clipped as display-referred)*
- [x] 405. Input color space: P3-D65 HLG — *(A1Edit: P3-D65 HLG with the BT.2100 OOTF)*
- [x] 406. Input color space: P3-D65 PQ — *(A1Edit: P3-D65 PQ)*
- [x] 407. Standard color spaces: Rec. 601 NTSC and Rec. 601 PAL as separate choices — *(A1Edit: Rec. 601 NTSC and PAL as separate choices (601 matrix and primaries))*
- [x] 408. Scene-referred variants: Rec. 709 (Scene), Rec. 2020 (Scene), Rec. 2100 HLG (Scene), Rec. 2100 PQ (Scene) — *(A1Edit: Rec. 709 / 2020 / 2100 HLG / 2100 PQ (Scene): camera curve undone, highlights rolled off)*
- [x] 409. sRGB as an override color space — *(A1Edit: sRGB override, display-referred)*
- [-] 410. Camera raw color management for ProRes RAW, ARRI, Canon, RED and Sony raw — *(A1Edit: dropped: camera raw needs the vendors' SDKs (ProRes RAW, ARRIRAW, R3D, Canon and Sony raw); ffmpeg can't decode them, so there's nothing to color manage)*
- [ ] 411. **Wide Gamut (Tone Mapped)** color setup
- [ ] 412. Working Color Space choice: Rec. 709, Rec. 2100 PQ, Rec. 2100 HLG, ACEScct
- [~] 413. **Output Tone Mapping** with algorithm choice — *(A1Edit: the algorithm choice is on media tone mapping (Sequence Settings) and on export; no separate sequence Output Tone Mapping stage yet)*
- [x] 414. Tone mapping algorithm: Hue Preservation — *(A1Edit: Hue Preservation: luminance roll-off, then the least desaturation that fits (CPU and shader))*
- [x] 415. Tone mapping algorithm: By Channel — *(A1Edit: By Channel: per-channel roll-off)*
- [x] 416. Tone mapping algorithm: Max RGB — *(A1Edit: Max RGB (the existing neutral curve, renamed as Premiere names it))*
- [ ] 417. **Apply Inverse Tone Mapping and Gamut Compression** so SDR graphics are not darkened in wide-gamut sequences
- [ ] 418. **Output Gamut Compression**
- [x] 419. **Graphics White Override** per sequence — *(A1Edit: Graphics White in Color Management (Sequence) and the New Sequence dialog: Same as Project, 100, 203 or 300 nits; titles and export use it)*
- [x] 420. Color Space Aware Effects setting per sequence ("Same as Project") — *(A1Edit: Color Space Aware Effects per sequence: Same as Project, On or Off)*
- [x] 421. List of color-space-aware effects with their awareness level — *(A1Edit: Color Management > Color Space Aware Effects lists each video effect: Lumetri partially aware (Exposure in linear light), the rest not aware, with how many clips use each)*
- [x] 422. Save and reuse custom color setup presets — *(A1Edit: Color setup presets (color space, tone mapping, graphics white, aware effects) saved in Preferences; apply from the Color Management panel or the New Sequence dialog)*
- [x] 423. Color setup chosen in the New Sequence dialog's Color Management tab — *(A1Edit: New Sequence and Sequence Settings have a Color Management tab: color setup, graphics white, aware effects, preset)*
- [x] 424. Turn color management off entirely (passthrough of original values) — *(A1Edit: Project Settings > Color and Color Management > Project: Color Management Off passes every file's values through as they are (Preserve RGB on all of them: no HDR or log conversion, no tone mapping, aware effects off))*
- [ ] 425. Look LUTs applied in a color-space-aware way
- [ ] 426. Lumetri working in the sequence working space (Lumetri color space note)
- [-] 427. Premiere and After Effects shared color management settings for round trips — *(A1Edit: dropped: there's no After Effects to share settings with)*

### P4.2 Masks: tools and drawing (26.0 redesign)

*Source: Adobe "Redesigned Rectangle, Ellipse, and Pen tools", "Modifiers and conditions for masking", "Refining and combining masks"*

- [x] 428. **Mask tools in the toolbar**: Rectangle Mask, Ellipse Mask, Pen Mask, Object Mask, HSL Mask, Luminance Mask (long-press group) — *(A1Edit: already in A1Edit: Tools panel mask group (Object, Ellipse, Rectangle, Pen, HSL, Luminance))*
- [x] 429. Draw an **unassigned** mask on a selected clip with no effect selected — *(A1Edit: with no effect picked in Effect Controls, the mask tools draw an unassigned mask: it waits under a Masks card, changing nothing, until assigned)*
- [x] 430. Draw an effect mask when an effect is selected in Effect Controls — *(A1Edit: with an effect that takes masks picked in Effect Controls (Opacity, Gaussian Blur, Lumetri...), the toolbar mask tools draw on it)*
- [x] 431. Ellipse Mask Tool: Shift for a perfect circle — *(A1Edit: already in A1Edit)*
- [x] 432. Ellipse masks start in bounding-box mode — *(A1Edit: an ellipse mask opens in bounding-box mode; double-click inside for its vertices)*
- [x] 433. Rectangle Mask Tool: Shift for a square — *(A1Edit: already in A1Edit)*
- [x] 434. Rectangle masks start with editable corner points — *(A1Edit: rectangles show their four corner points, editable)*
- [x] 435. **Rounded corner** control on rectangle and pen masks — *(A1Edit: Rounded Corners row on every mask (rectangle and pen/polygon shapes), drawn on both renderers)*
- [x] 436. Pen Mask Tool: click for corners, click-drag for Bezier, click the first point to close — *(A1Edit: already in A1Edit)*
- [x] 437. Pen masks need at least three points — *(A1Edit: already in A1Edit)*
- [ ] 438. Graphics Pen tool can edit mask points too
- [x] 439. **Bounding box** on any vector mask: double-click inside to toggle — *(A1Edit: double-click inside toggles bounding-box mode on any vector mask)*
- [x] 440. Bounding box: drag a side to scale on one axis — *(A1Edit: side handles scale one axis)*
- [x] 441. Bounding box: drag a corner to squash or stretch — *(A1Edit: corner handles squash or stretch)*
- [x] 442. Bounding box: scale proportionally from center — *(A1Edit: Shift keeps proportions, Alt scales from the center)*
- [x] 443. Bounding box: rotate by hovering just outside a handle — *(A1Edit: just outside a corner handle rotates)*
- [x] 444. Shift-drag a mask or points to constrain to horizontal or vertical — *(A1Edit: Shift-drag of a mask, a vertex or several picked vertices locks to horizontal or vertical)*
- [x] 445. Constrained straight lines while drawing — *(A1Edit: Shift-click while drawing a pen mask: straight segment in 45 degree steps)*
- [x] 446. Add an angle point by clicking a segment — *(A1Edit: already in A1Edit (Ctrl-click a segment))*
- [x] 447. Add a Bezier point by click-dragging a segment — *(A1Edit: Ctrl-click-drag on a segment adds a point and pulls its Bezier handles)*
- [x] 448. Alt/Option-drag to adjust one side of a Bezier handle — *(A1Edit: already in A1Edit)*
- [x] 449. Shift to constrain a Bezier handle to 45 degree steps — *(A1Edit: already in A1Edit)*
- [x] 450. Click a point to convert between corner and Bezier — *(A1Edit: already in A1Edit (Alt-click))*
- [x] 451. Ctrl/Cmd-click to delete a point — *(A1Edit: already in A1Edit)*
- [x] 452. Multi-select control points by clicking each — *(A1Edit: already in A1Edit)*
- [x] 453. Move the whole shape by dragging inside it — *(A1Edit: already in A1Edit)*
- [x] 454. Mask shape values editable both numerically and visually — *(A1Edit: already in A1Edit: Effect Controls rows and Program Monitor handles)*

### P4.3 Masks: refining, combining and managing

- [x] 455. **Mask Blend Mode** that combines a mask with the masks above it in the stack — *(A1Edit: Mask Blend Mode (Add, Subtract, Intersect, Difference) on each mask, combining with the masks above; GPU and software paths)*
- [~] 456. Any number of object and vector masks combined into one — *(A1Edit: up to four vector masks per effect combine with blend modes; object masks still apply on their own effect)*
- [x] 457. Mask overlay: semi-transparent fill showing the mask inside — *(A1Edit: Mask Overlay: Tint Inside)*
- [x] 458. Mask overlay display choices — *(A1Edit: Program Monitor menu > Mask Overlay: Outline Only, Tint Inside, Darken Outside)*
- [x] 459. Feather drag handle on vector masks in the Program Monitor — *(A1Edit: already in A1Edit)*
- [x] 460. **Assign to Opacity** button on a mask — *(A1Edit: mask menu > Assign to Opacity)*
- [x] 461. **Assign to Blur** button on a mask — *(A1Edit: mask menu > Assign to Blur (adds Gaussian Blur when the clip has none), one undo step)*
- [x] 462. **Assign to Effect** by menu or by dragging the mask card onto an effect — *(A1Edit: Assign to Effect submenu, or drag the mask heading onto an effect's heading)*
- [x] 463. Assigned masks nest under their effect card — *(A1Edit: each mask card sits inside its effect's card in Effect Controls; unassigned ones under Masks)*
- [x] 464. Apply an existing unassigned mask to an effect later — *(A1Edit: an unassigned mask is assigned later from its menu (Assign to Opacity / Blur / Effect) or by dragging it onto an effect; Assign to Effect > Unassigned sends it back)*
- [x] 465. Cut, copy, clear and paste masks — *(A1Edit: already in A1Edit)*
- [x] 466. Paste masks onto other clips — *(A1Edit: Edit > Paste Mask (and the clip menu): the copied mask onto every selected clip, on the same effect when it has one, else unassigned; one undo step)*
- [x] 467. Move masks between effects — *(A1Edit: Assign to Effect moves the mask with all its keys)*
- [x] 468. Drag and drop masks between effects — *(A1Edit: drag a mask heading onto another effect's heading on the same clip; the mask moves with its keys)*
- [~] 469. Mask cards in the Properties panel (Tracker, Sharpness, Feather, Opacity, Expansion, Blend Mode, Inverted) — *(A1Edit: Properties' Video tab: a card per mask (on any effect or unassigned) with Tracker (back, both ways, forward), Feather, Opacity, Expansion, Blend Mode and Inverted, foldable, delete; no Sharpness control (A1Edit masks have no separate sharpness))*
- [x] 470. **Clip-level** mask adjustments after tracking (offset the whole track) — *(A1Edit: Mask Path's Clip toggle: moving, scaling or turning a tracked mask in the Program Monitor shifts every key by the same amount (clamped to range), one undo step)*
- [x] 471. **Frame-level** mask adjustments that add a keyframe on that frame only — *(A1Edit: Frame (the default): moving a tracked mask keys that frame only, the rest of the track kept)*
- [ ] 472. Path keyframes on vector masks shown and edited
- [x] 473. Mask Transform controls (position, scale, rotation of the whole mask) — *(A1Edit: Mask Center, Width/Height and Rotation move, scale and turn the whole mask (its points are relative to that box), keyframable)*
- [x] 474. Isolated color adjustments with masks in Color Mode (Color Controls panel mask list) — *(A1Edit: already in A1Edit: each Color panel Adjustment (Color Mode) takes masks (shape, pen, object, HSL, luminance), listed in the Adjustment chip's Masks menu; the grade applies only inside them)*

### P4.4 Masks: Object Mask (AI)

*Source: Adobe "Object masking in Premiere"*

- [-] 475. **Object Mask Tool** hover highlight: detectable objects and people light up before the click (the current tool needs a click and a GrabCut pass) — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 476. Hover preview on or off — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 477. Select by click, by Rectangle or by Lasso around the object — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 478. Rectangle/Lasso dropdown at the bottom of the Program Monitor — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 479. Add (+) and subtract (-) buttons; hold Alt/Option to flip between them — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 480. Add or remove a section by drawing around it — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 481. **Sharp** mode (binary edge) — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 482. **Smooth** mode (soft edge for hair, fur and fabric) — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 483. Sharpness control for the Smooth mode fringe — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 484. Sharpness method S-Curve: Contrast and Midpoint — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 485. Sharpness method Levels: Input Black, Input White and Gamma — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 486. **Mask Expansion** centered at 0 to grow or shrink the boundary — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 487. Object tracking through the clip with an AI tracker — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 488. Tracking quality: Faster or Better Quality, set per mask — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 489. The chosen tracking quality shown while tracking — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 490. Model download on first use with a progress indicator in the Program Monitor — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 491. Fallback detection model on older hardware — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 492. Object mask data stored in a folder next to the project — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 493. Offline object mask prompt on open: Locate, Restore all masks, Not now — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 494. "Missing mask data" state in Effect Controls with Locate and Restore — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 495. Restore regenerates a mask by replaying its selection, corrections and tracking — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 496. Restore shows an estimated time and a progress bar with mask count — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 497. Automatic cleanup of unused mask files when the project closes — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 498. Notification when mask files go missing while the project is open — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 499. Mask quality feedback button — *(A1Edit: skipped for now (cloud / AI / stock))*

### P4.5 Masks: tracking and color masks

*Source: Adobe "Mask tracking tools", "Create masks using HSL and Luminance"*

- [ ] 500. **Perspective** tracking for vector masks (signs and screens seen at an angle)
- [x] 501. Track any combination of Position, Scale and Rotation (independent check boxes) — *(A1Edit: Mask Path wrench menu: Position, Scale and Rotation check boxes in any mix (one stays on), kept per mask; the tracker searches and keys only those)*
- [x] 502. Rebuilt vector tracker on classic computer vision — *(A1Edit: already in A1Edit: the mask tracker is classic computer vision (mean-removed patch matching, coarse to fine over position, scale and rotation), no AI model)*
- [x] 503. Track bi-directionally button — *(A1Edit: Track selected mask bi-directionally: back to the clip's start, then on to its end from the playhead, one undo step)*
- [x] 504. **HSL Mask Tool**: click a color in the Program Monitor to build a mask — *(A1Edit: already in A1Edit (Color mode))*
- [x] 505. HSL mask refined with Hue, Saturation and Luminance range controls — *(A1Edit: already in A1Edit (Color mode))*
- [x] 506. **Luminance Mask Tool**: click a bright or dark area to build a mask — *(A1Edit: already in A1Edit (Color mode))*
- [x] 507. Luminance mask range control — *(A1Edit: already in A1Edit (Color mode))*
- [x] 508. Invert and combine HSL and luminance masks with other masks — *(A1Edit: already in A1Edit (Color mode))*
- [~] 509. HSL and luminance masks usable in Edit and Color modes — *(A1Edit: Color mode only; Edit mode effects take vector and object masks)*
- [-] 510. **Generative Remove** (beta): remove a masked object and fill the area — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 511. Generative Remove: regenerate or revert a removal — *(A1Edit: skipped for now (cloud / AI / stock))*

### P4.6 Properties panel (25.0 to 27.0)

*Source: Adobe "Edit video using the Properties panel", "About the Properties panel"*

- [x] 512. Properties panel works on several selected clips at once — *(A1Edit: already in A1Edit)*
- [x] 513. Mixed values shown when selected clips differ (Matching, Different, Absolute values) — *(A1Edit: already in A1Edit: differing values show as a dash)*
- [x] 514. Effect cards for every applied video effect with all its parameters — *(A1Edit: every applied effect gets a card in the Video/Audio tab with its parameters (folded at first, on/off switch, reset, stopwatches); Lumetri stays in the Color panel; two of one kind show the first)*
- [x] 515. Opacity card with Blend Mode — *(A1Edit: Opacity card: Opacity and Blend Mode)*
- [x] 516. Motion card: Position, Scale, Rotation, Anchor Point, Uniform Scale, Anti-flicker Filter — *(A1Edit: Transform card: Position, Scale, Scale Width, Uniform Scale, Rotation, Anchor Point, Anti-flicker Filter, plus Fill and Fit)*
- [x] 517. Motion card crop: Crop Left, Top, Right, Bottom — *(A1Edit: Crop card always shown for video: Left, Top, Right, Bottom)*
- [x] 518. Audio effect cards: Volume (Mute, Level) — *(A1Edit: Volume card: Level and Mute)*
- [x] 519. Audio effect cards: Channel Volume (Bypass, Left, Right) — *(A1Edit: Channel Volume card: Bypass, Left, Right)*
- [x] 520. Audio effect cards: Panner (Balance) — *(A1Edit: Panner card: Balance)*
- [x] 521. Keyframe button next to each card parameter — *(A1Edit: stopwatch beside each Properties value, for every selected clip at once, one undo step)*
- [x] 522. Smart tool suggestions in the Properties panel for new users
- [x] 523. Properties Color section in Edit mode: Temperature with White Balance eyedropper — *(A1Edit: eyedropper beside Color Mode's Temperature: a gray picked in the Program Monitor sets Temperature and Tint so it reads neutral, one undo step)*
- [x] 524. Rename layers from the Properties panel — *(A1Edit: Layer name field on a graphic in Properties, and Rename Layer (menu or double-click) in Essential Graphics; the name is what the layer list shows)*

### P4.7 Speed and time

*Source: Adobe "Change clip speed and duration using the Speed/Duration command" (27.0)*

- [x] 525. Pitch control in the Speed/Duration dialog (shift pitch while stretching) — *(A1Edit: Pitch (semitones) in Speed/Duration: a Pitch Shifter on the clips' audio, 0 takes it off)*
- [x] 526. Automatic stretching algorithm choice from Audio Auto-Tagging (dialogue to Monophonic, music to Polyphonic) — *(A1Edit: Automatic: dialogue tagged clips stretch Monophonic, others Polyphonic)*
- [x] 527. Rate Stretch with live waveform update

## P5. Text-based editing, captions, graphics and templates (87)

Paper Edit, source transcripts, caption tools, graphics styling and Motion Graphics templates.

### P5.1 Text-based editing and transcripts

*Source: Adobe "Overview of text-based editing", "Create a sequence with Paper Edit" (26.5), "Edit transcripts", "Remove all instances of one speaker"*

- [x] 528. **Paper Edit** (26.5): pick sentences or parts of sentences in a transcript and build a rough cut — *(A1Edit: Transcript tab > Paper Edit: pick words or sentences and Add Selection, then Create Sequence)*
- [x] 529. Paper Edit multiple selections from different parts of the transcript — *(A1Edit: picks from anywhere in the transcript, kept in the order picked, each removable)*
- [x] 530. Paper Edit panel shows the selected text and the total selected duration — *(A1Edit: the panel lists each pick's text and length and the total duration)*
- [x] 531. Paper Edit Clear button — *(A1Edit: Clear)*
- [x] 532. Paper Edit Preview of the selection before building — *(A1Edit: Preview plays the picks in order on the Program monitor; any stop ends it)*
- [x] 533. Paper Edit "Create new sequence" from the selection — *(A1Edit: Create Sequence: every track cut at the picks' edges, laid end to end in a new sequence (Timeline::sequenceFromRanges), one undo step; 100 picks over 500 clips well under a frame)*
- [x] 534. **Source transcripts**: transcribe a clip from the Project panel and read it in the Text panel — *(A1Edit: Project panel > Transcribe / Open Transcript; the Text panel's Transcript tab switches between Sequence and Source (the Source monitor clip))*
- [x] 535. Select text in a source transcript and Insert or Overwrite that range into the sequence — *(A1Edit: pick words in the source transcript, then Insert or Overwrite)*
- [x] 536. Set In and Out on the Source Monitor by selecting transcript text — *(A1Edit: Set In/Out marks the picked words on the Source monitor)*
- [x] 537. **Edit the sequence through its transcript**: select text and cut, copy or paste to move clips — *(A1Edit: pick transcript words, then Edit > Cut, Copy and Paste: the clips under them on every track, pasted before the picked word as a ripple insert, one undo step)*
- [x] 538. Delete transcript text to ripple-delete that stretch of the sequence — *(A1Edit: already in A1Edit)*
- [x] 539. Sequence transcript used as a navigation tool (click a word to move the playhead) — *(A1Edit: already in A1Edit)*
- [x] 540. Speaker filter: show only one speaker's dialogue — *(A1Edit: speaker filter in the Transcript tab)*
- [x] 541. Delete all dialogue of one speaker from the sequence — *(A1Edit: transcript ⋯ menu > Delete All Dialogue of, one ripple step)*
- [x] 542. **Edit speakers**: rename the speakers of a transcript — *(A1Edit: already in A1Edit)*
- [x] 543. Speaker labeling choice per transcription (separate speakers or not) in the Transcribe dialog — *(A1Edit: Transcribe dialog: Separate speakers on or off for this run (off gives one speaker))*
- [x] 544. Language choice per transcription — *(A1Edit: Transcribe dialog: language, or detect automatically, for this run)*
- [x] 545. Multichannel transcription: transcribe one chosen channel or a mix of all channels — *(A1Edit: Transcribe dialog: a mix of all channels or one channel (1 to 8))*
- [x] 546. Export a transcript to a text file — *(A1Edit: transcript ⋯ menu > Export as Text)*
- [x] 547. Import a corrected transcript (.txt) that only fixes spelling — *(A1Edit: transcript ⋯ menu > Import Corrected Transcript (and Import Corrections in the source view): differing words fixed in place, timings kept, added or dropped words stepped over)*
- [-] 548. Spell check of transcripts — *(A1Edit: needs a spelling dictionary (Hunspell or similar), which this build doesn't have; left for when one is bundled)*
- [x] 549. Find and replace in the transcript — *(A1Edit: transcript ⋯ menu > Replace Word, keeps punctuation)*
- [x] 550. Search transcripts across all source clips and the project (not just the sequence) — *(A1Edit: already in A1Edit: search every clip's transcript)*
- [x] 551. Transcript export formats: TXT, CSV and SRT — *(A1Edit: TXT, CSV and SRT)*
- [x] 552. Transcribe only clips in sequences, or every imported clip, as a background job with a queue — *(A1Edit: Preferences > Automatically transcribe on import: only clips used in sequences (checked 2 s after edits settle) or all imported clips, one file at a time in the background queue)*
- [-] 553. Language packs downloaded from inside the app with a progress bar — *(A1Edit: skipped for now (cloud / AI / stock))*
- [x] 554. Censored word list: add words, import and export the list — *(A1Edit: transcript ⋯ menu > Censored Words: edit list (with * prefixes and phrases), add selected words, import and export a text list)*
- [x] 555. Filter the transcript to censored words — *(A1Edit: Censored filter button marks and shows only lines with censored words)*
- [x] 556. Apply a bleep tone or silence to one or all censored words — *(A1Edit: Bleep or Silence All Censored Words, or the selected words: rendered on the audio clips under them (Process Audio, undoable))*

### P5.2 Captions

*Source: Adobe "Create captions", "Create single-word captions" (26.3), "Translate captions", "Export captions"*

- [x] 557. Create Captions dialog: Caption preset menu (Subtitle default and others) — *(A1Edit: Caption preset menu: Subtitle Default, Single Line, Social (One Word), Broadcast CEA-608, Teletext)*
- [x] 558. Create Captions dialog: Format choice (Subtitle, CEA-608, CEA-708, Teletext, EBU Subtitle, OP-42, OP-47)
- [x] 559. Create Captions dialog: Stream choice for formats that need it — *(A1Edit: Stream choice for formats that have them; the new track keeps to the format's line limits)*
- [x] 560. Create Captions dialog: Style choice from saved caption styles — *(A1Edit: Style choice from the sequence's caption styles, set as the track style)*
- [x] 561. Create captions from a selected range of the transcript only — *(A1Edit: Only the words picked in the transcript)*
- [-] 562. **Translate captions** into another language as a new caption track (Premiere uses cloud services) — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 563. Translate from the Captions tab icon, the More menu, or the track context menu — *(A1Edit: skipped for now (cloud / AI / stock))*
- [-] 564. Translation progress in the Progress panel and on the track — *(A1Edit: skipped for now (cloud / AI / stock))*
- [x] 565. Show several language tracks at once with the eye icons — *(A1Edit: Caption Track Options (CC) > Show <track>: each track's eye; shown tracks draw with the active one in the Program Monitor and burned-in exports, stacked above it, saved with the project)*
- [x] 566. Apply a style to every caption track after styling one — *(A1Edit: Caption style section: Use this Track Style on every caption track, one undo step)*
- [x] 567. Single-word captions exported exactly as styled
- [x] 568. Split caption at the playhead — *(A1Edit: Captions ⋯ menu / command: Split Caption at the playhead, text split by time)*
- [x] 569. Merge selected captions — *(A1Edit: Ctrl/Shift-click captions, then Merge Captions)*
- [x] 570. Shift all captions in time — *(A1Edit: Shift Captions… (all, or the picked ones))*
- [x] 571. Caption find and replace — *(A1Edit: find bar in the Captions tab: match case, whole word, Replace All in one undo step)*
- [-] 572. Spell check in captions — *(A1Edit: needs a spelling dictionary, as 548)*
- [x] 573. Export captions as plain TXT — *(A1Edit: Export Captions as Text)*
- [x] 574. Export captions as CSV — *(A1Edit: Export Captions as CSV)*
- [x] 575. Import a caption file by dragging it onto the timeline — *(A1Edit: SRT, VTT, SCC, MCC, STL, DFXP and TTML files dropped on the timeline go onto the caption track, the first caption at the drop, the rest keeping their spacing)*
- [x] 576. Caption tracks for teletext and open captions with their own safe areas

### P5.3 Graphics, titles and text styles

*Source: Adobe "Create linked and track styles", "Check spelling", "Use color fonts", "Create source graphics", "Create credit rolls"*

- [x] 577. **Style usage indicators**: how many graphics or caption tracks use a style — *(A1Edit: Essential Graphics shows how many layers use the linked style (◆ N, tooltip with graphics count); caption style entries show tracks and captions using each)*
- [x] 578. Usage indicator jumps to the first graphic or caption track using the style — *(A1Edit: graphics: the indicator selects the first graphic using the style and moves the playhead there; captions: the Track Style row's indicator goes to the first caption showing the style, making its track active and picking it)*
- [x] 579. Style dropdown entries list sequence, track, timecode and layer count — *(A1Edit: Text style dropdown entries read sequence, track, timecode of the first graphic and layer count; the box itself shows just the name)*
- [x] 580. Save a style to **Local Styles** for use in other projects — *(A1Edit: Essential Graphics style dropdown > Save Style to Local Styles: kept with the user's presets, listed in every project's dropdown; picking one brings it in (the same project style when its look matches, else numbered) and links the layer)*
- [x] 581. Save a style to the project as a Project panel item — *(A1Edit: already: Project panel text style items (text-style-items.json))*
- [x] 582. Style thumbnails in the Linked/Track style dropdown — *(A1Edit: the open text style list shows an "Aa" thumbnail of each style (font, fill, stroke, shadow), drawn once per look and cached; nothing is drawn while closed)*
- [x] 583. Redefine a linked or track style from the current text — *(A1Edit: Push to Style (Essential Graphics, beside the style box) redefines the linked style from the current text; caption Track Styles redefine as their look is edited)*
- [-] 584. **Spell check** for graphics: Edit > Spelling > Check Spelling — *(A1Edit: needs a spelling dictionary, as 548)*
- [-] 585. Spell Check Settings: language — *(A1Edit: needs a spelling dictionary, as 548)*
- [-] 586. Learn and Forget words in the OS dictionary — *(A1Edit: needs a spelling dictionary, as 548)*
- [-] 587. Red underline on misspelled words with right-click suggestions — *(A1Edit: needs a spelling dictionary, as 548)*
- [x] 588. **Graphics tab** in the Text panel: every text layer of the sequence in one editable list — *(A1Edit: Graphics tab in the Text panel: every text layer in time order, edited in place)*
- [x] 589. Find and replace text across all graphics — *(A1Edit: find and replace across every graphic, one undo step)*
- [x] 590. **Color fonts** (OpenType SVG/COLR) rendered in color
- [x] 591. Emoji picker for titles
- [-] 592. **Source Graphics**: upgrade Legacy Titler titles to editable graphics — *(A1Edit: dropped: A1Edit doesn't import Premiere projects or Legacy Titler (.prtl) titles, so there's nothing to upgrade)*
- [x] 593. Credit roll **Soften** option — *(A1Edit: Roll/Crawl Soften (Essential Graphics > Edit, and Effect Controls): the roll fades over that share of the frame at the edges it crosses)*
- [x] 594. Credit roll Document View: a scroll bar in the Program Monitor to scroll through the roll — *(A1Edit: with a credit roll selected under the playhead, a scroll bar on the Program Monitor picture's right edge scrolls through the roll (it moves the playhead along the roll's travel); the thumb shows how much of the roll one frame holds)*
- [x] 595. Credit roll speed shown and set as a speed value — *(A1Edit: Essential Graphics shows the roll's Speed in pixels a second; typing one sets the graphic's length (preroll and postroll kept))*
- [x] 596. Gradient fill on text and shapes: solid, linear or radial with stops — *(A1Edit: Fill Type Solid, Linear or Radial Gradient on text and shapes, with a gradient editor in Effect Controls: any number of stops, click the bar to add, drag to move, delete)*
- [x] 597. Gradient angle and stop opacity on graphics — *(A1Edit: Gradient Angle, and each stop's own opacity and location)*
- [x] 598. Pen tool shapes for graphics: open paths and straight lines — *(A1Edit: the Pen tool closes a shape when its first point is clicked again; Enter or a double-click ends an open, stroked path instead (two points: a straight line, Shift-click for 45 degree steps); Path shapes have an Open Path switch)*
- [x] 599. Stroke style options (dash, line cap, line join) on shapes — *(A1Edit: Stroke Dashes (dash length and gap), Line Join and Line Cap per layer, over Preferences > Graphics)*
- [x] 600. Stroke and background styles saved in linked styles — *(A1Edit: linked text styles carry strokes (incl. dashes, joins, caps), background, shadows and gradient stops; a layer's name stays its own)*
- [x] 601. Markers in the Effect Controls panel timeline to time graphic animations — *(A1Edit: Effect Controls time ruler shows the clip's own markers (and the sequence markers over it); dragged keyframes snap to both)*

### P5.4 Motion Graphics templates

*Source: Adobe "Data-driven Motion Graphics templates", "Media Replacement", "Organize Motion Graphics templates"*

- [-] 602. Open Adobe **.mogrt** files (After Effects and Premiere authored) — *(A1Edit: dropped: .mogrt is Adobe's closed format, and After Effects-authored ones need After Effects to render; A1Edit's own graphics templates (Save as Template, Graphics Templates panel) cover it)*
- [-] 603. Export a graphic as .mogrt with all layers, effects and keyframes — *(A1Edit: dropped: same as 602; Save as Template keeps a graphic with all its layers, effects and keys as an A1Edit template instead)*
- [x] 604. **Data-driven templates**: map a CSV or TSV spreadsheet to template fields — *(A1Edit: Essential Graphics > Edit > Data: Link Spreadsheet (CSV or TSV) fills a graphic's fields from a row, columns matched by name or picked per field; One Graphic per Row makes a filled copy per row, back to back, one undo step)*
- [x] 605. Data types per column: Text, Color, Number — *(A1Edit: each column typed Text, Number or Color from its cells (#RRGGBB colors), and fields are text, color, number or media)*
- [x] 606. Unmapped Number fields as hot-text sliders, Color fields as hex with a swatch — *(A1Edit: free number fields are hot text, color fields a hex value with a swatch, text fields a text box)*
- [x] 607. Mapped fields shown as labels and locked — *(A1Edit: fields a column fills show its value with a lock and can't be edited until unmapped)*
- [x] 608. Charts (bar and line) driven by the spreadsheet — *(A1Edit: New Chart from Spreadsheet: a bar or line chart from a label column and a number column, as an editable graphic (bars are shape layers, the line an open path, labels text layers))*
- [x] 609. **Media Replacement** fields: swap a placeholder image or video inside a template — *(A1Edit: image layers are Media fields: Replace picks another picture or video, or a column of file paths fills them)*
- [x] 610. Template libraries: add, move and copy templates between locations — *(A1Edit: template locations are My Templates plus local template folders (added or removed in the folders menu); a card's Copy To and Move To put a template in any of them (built-in ones copy))*
- [x] 611. Keywords on templates for search — *(A1Edit: Keywords… on a card writes keywords into the template; search matches them with name and description)*
- [x] 612. Sort templates by name, date or type in the Graphics Templates panel — *(A1Edit: sort box in the Graphics Templates panel: By Name, By Date (newest first), By Type (built in, mine, local folders))*
- [x] 613. Template thumbnails animate on hover — *(A1Edit: a hovered card plays six stills through the template, each drawn once (about 3 ms) and cached)*
- [x] 614. Templates with Essential Properties groups shown collapsed — *(A1Edit: a graphic inserted from a template remembers it and opens in Essential Graphics with its layer groups collapsed; a click opens one)*

## P6. Audio (54)

Global Mute, Enhance Audio v2, channel routing, metering details and generative audio.

### P6.1 Audio added in 25.5 to 27.0

*Source: Adobe "Global mute" (26.2), "Apply Enhance Audio to clips" (27.0), "Automatically duck audio" (27.0), "Live waveform editing", "What's new"*

- [x] 615. **Global Mute** (26.2): Mute All Audio without touching clip or track settings — done: Sequence > Global Mute > Mute All Audio, and the header's playback volume popup; track and clip mutes, the mix, meters and exports are untouched
- [x] 616. Global Mute: Mute Source Monitor only — done: Global Mute > Mute Source Monitor (or the volume popup's Mute: Source Monitor)
- [x] 617. Global Mute: Mute Program Monitor only — done: Global Mute > Mute Program Monitor
- [x] 618. **Enhance Audio** (27.0) dialogue controls: Dialogue Volume — done: Essential Sound > Enhance Speech > Dialogue Volume (±12 dB, through the chain's makeup gain); the enhancement is the local DSP repair chain, not Adobe's model
- [x] 619. Enhance Audio: Enhancement amount — done: Enhance Speech > Enhancement (0–10, Premiere's Mix Amount): noise, rumble, compression and presence together
- [x] 620. Enhance Audio: Reverb reduction amount — done: Enhance Speech > Reduce Reverb (0–10), set apart from Enhancement
- [-] 621. Enhance Audio: separate volume for music, ambience and sound effects found under the dialogue — skipped for now (cloud / AI / stock): needs AI source separation
- [-] 622. Enhance Speech model choice: V1 on-device with source separation, V2 cloud — skipped for now (cloud / AI / stock)
- [x] 623. Edit an enhanced clip later (settings stay live) — done: the settings live in the clip's effects; picking an enhanced clip later shows them and every control still edits it
- [-] 624. **Split enhanced audio into separate clips** (dialogue, music, ambience, effects stems) — skipped for now (cloud / AI / stock): needs AI source separation
- [-] 625. **Separate Crosstalk** (27.0 Firefly version): split two overlapping speakers on one mixed track into separate stems — skipped for now (cloud / AI / stock): Firefly separation (the existing Clip > Separate Crosstalk stays)
- [x] 626. Auto Ducking **Auto-update keyframes**: ducking redraws as I add, trim or mute clips — done: Essential Sound > Ducking > Auto-update keyframes; the dips are drawn again inside every edit that adds, moves, trims, mutes or retags what they duck under (one undo step), loudness for a sensitivity measured on a worker; editing a ducked clip's keys by hand stops it for that clip
- [x] 627. Waveforms drawn live on the timeline while recording a voice-over or mixer pass (27.0) — done: the recording clip draws the take's waveform as it comes in (peaks handed to the waveform store ten times a second, no file reads while recording)
- [x] 628. Show waveform while copying a clip (Alt-drag) — done: Alt-drag (and Ctrl-drag) outlines draw the clip's waveform, only the part in view
- [~] 629. Waveform follows trim, roll, ripple, rate stretch, slip and slide live — partly: the waveform follows trim, ripple, rate stretch and slip live; the neighbour of a roll and the neighbours of a slide still update on release
- [x] 630. Multithreaded audio conform and peak file building — done: Preferences > Audio > Enable multithreaded audio conform and peak file generation (on by default): peaks and .cfa conforms build several files at once on low-priority pools
- [x] 631. Track mute and solo shortcuts that act on the targeted tracks (25.5) — done: Toggle Mute / Solo for All Targeted Audio Tracks and Toggle Track Output for All Targeted Video Tracks are commands, assignable in Keyboard Shortcuts
- [x] 632. Match Source export takes the source's audio channels and sample rate — already: export settings start from the sequence's sample rate and channel layout (mono, stereo, 5.1, multichannel)
- [x] 633. Automatic downmix with a warning when the export format can't hold the source channel layout — done: the Export dialog warns when the audio codec can't carry the mix's channels (MP3 2, AC-3 6, AAC 8) and the export downmixes
- [x] 634. Audio waveforms beside the video in the Source Monitor (26.2) — done: Source Monitor wrench > Show Audio Waveform with Video: a strip under the picture with In/Out and the playhead, click or drag to scrub

### P6.2 Audio routing, metering and mixing details

*Source: Adobe "Channelize effects", "Pan or balance an adaptive track", "Assign multiple audio channels", "Edit Loudness Meter settings"*

- [x] 635. **Channelize effects**: Re-map button next to an effect's Channel Map — already: Re-map… next to an audio effect in Effect Controls opens its Channel Map
- [ ] 636. Request Layout dialog: pick the input type
- [ ] 637. Custom channel layout: assign and edit channel labels, add or remove channels
- [ ] 638. Save a custom channel layout as a preset
- [~] 639. **Track Output Assignment** matrix for adaptive and multichannel tracks — partly: an adaptive track's Routing matrix (each source channel to an output channel); multichannel tracks route by position
- [x] 640. Direct Output Assignment button on each mixer strip with the current mapping as labels — done: the adaptive strip's assignment button is labeled with its mapping (“2 1”, “L R C”) and opens the matrix
- [ ] 641. Map source audio channels automatically on import (preset per channel layout)
- [~] 642. Map sequence channels to audio hardware output channels — partly: Preferences > Audio Hardware maps the sequence's left and right to any device channel; 5.1 and multichannel mixes go out in order
- [x] 643. Loudness Meter presets based on broadcast standards (EBU R128, ATSC A/85, streaming) — done: Loudness Meter and Radar Preset menu: EBU R128, ATSC A/85, ARIB TR-B32, OP-59, Netflix dialogue, Streaming, Apple podcast (target and True Peak Maximum together); other values read Custom
- [x] 644. Loudness Meter Maximum True Peak setting colors the meter's red region — done: a TP bar beside the loudness bars whose red region starts at True Peak Maximum
- [x] 645. Loudness Meter channel map view showing in and out channels — done: the meter's channel map: channels in with their BS.1770 weights (LFE off, surrounds x1.41) and channels out
- [x] 646. Audio Clip Mixer automation modes: Touch and Latch writing clip keyframes — done: Clip Mixer panel menu > Touch / Latch under Write Keyframes: Latch keeps keying the held level until playback stops; Touch returns to the curve as it was over Automatch Time
- [x] 647. Copy and move track effects between mixer slots by dragging — done: drag a filled insert to another slot or strip to move it (Alt copies), settings and automation with it, one undo step
- [x] 648. Merged clips built with the audio clip's timecode (Use Audio Timecode) — done: Merge Clips > Use Audio Timecode (the merged clip counts in the first sound file's timecode, else the camera's), and Timecode as a sync point (Modify > Timecode stamps, else the files' own)
- [x] 649. Edit metadata of merged clips in the Metadata panel — done: the Metadata panel shows a merged clip (any sequence item) and edits its Tape Name, Description, Comment, Log Note, Scene, Shot and Client, the same fields as the List view's columns
- [ ] 650. Trim merged clips with gaps (component clip rules)
- [ ] 651. **Multi-clip link** edited in the Source Monitor
- [x] 652. Remix: number of variations offered — done: Essential Sound > Duration > Variation, with Try Next to swap the remix for the next ranked one
- [x] 653. Remix: segment length control — done: Duration > Segments (Longer to Shorter): the change spread over 1 to 4 cuts
- [x] 654. Remix: preserve a section by splitting the clip first — already: Remix works on the one clip picked, so a section split off first stays as it is
- [x] 655. Remix: verification view of where the cuts and crossfades landed — done: each seam gets an orange 'Remix' clip marker saying where it crossfades from and how well the two sides match; remixing listens on a worker thread

### P6.3 Generative audio (27.0, Adobe Firefly)

*Source: Adobe "Generate music overview", "Add generated sound effects", "Add generated soundscape"*

- [-] 656. **Generate Music**: select a timeline range and describe the music — skipped for now (cloud / AI / stock)
- [-] 657. Generate Music: Video to prompt (suggest a prompt from the clip above) — skipped for now (cloud / AI / stock)
- [-] 658. Generate Music: Enhance prompt — skipped for now (cloud / AI / stock)
- [-] 659. Generate Music: tempo setting — skipped for now (cloud / AI / stock)
- [-] 660. Generate Music: Loop option — skipped for now (cloud / AI / stock)
- [-] 661. Generate Music: compare variations against the picture — skipped for now (cloud / AI / stock)
- [-] 662. Generate Music: refine and regenerate — skipped for now (cloud / AI / stock)
- [-] 663. Generate Music: generation history — skipped for now (cloud / AI / stock)
- [-] 664. Generated music lands as a normal audio clip — skipped for now (cloud / AI / stock)
- [-] 665. **Generate Sound Effects** from a text prompt into a selected range — skipped for now (cloud / AI / stock)
- [-] 666. **Generate Soundscape**: analyze the video and build ambience and effect layers — skipped for now (cloud / AI / stock)
- [-] 667. Soundscape layers placed on separate audio tracks — skipped for now (cloud / AI / stock)
- [-] 668. Royalty-free, commercially safe output labeling — skipped for now (cloud / AI / stock)

## P7. AI Assistant, generative media and search (110)

The AI Assistant panel, the Generative Media Tool, Generative Extend, Media Intelligence search and the Sequence Index panel. Most of the generative items run on Adobe Firefly, so building them here means picking a model I can run or call myself.

### P7.1 AI Assistant panel (27.0 beta)

*Source: Adobe "Premiere AI Assistant overview", "Add references to AI Assistant prompts", "Customize AI Assistant with skills", "Premiere AI Assistant FAQs" (Nov 2026)*

- [-] 669. **AI Assistant panel** (Window > AI Assistant): a chat agent that runs multi-step edits in the open project — skipped for now (cloud / AI / stock)
- [-] 670. Prompt bar at the bottom of the panel with the conversation above — skipped for now (cloud / AI / stock)
- [-] 671. Sample prompts shown in an empty chat — skipped for now (cloud / AI / stock)
- [-] 672. New chat button — skipped for now (cloud / AI / stock)
- [-] 673. Chat tabs along the top of the panel to switch conversations — skipped for now (cloud / AI / stock)
- [-] 674. Chat history menu in the panel header — skipped for now (cloud / AI / stock)
- [-] 675. Chats stored with the project and listed only when that project is open — skipped for now (cloud / AI / stock)
- [-] 676. Assistant work runs in the background while I keep editing — skipped for now (cloud / AI / stock)
- [-] 677. Expandable **Reasoning** on each response: plan, steps, tools and models used — skipped for now (cloud / AI / stock)
- [-] 678. Assistant edits land in the normal Undo and History stacks — skipped for now (cloud / AI / stock)
- [-] 679. Undo button that resets everything the last conversational turn changed — skipped for now (cloud / AI / stock)
- [-] 680. **Permission mode**: Always ask permission — skipped for now (cloud / AI / stock)
- [-] 681. Permission mode: Only ask before disk and generative actions — skipped for now (cloud / AI / stock)
- [-] 682. Permission mode: Never ask permission — skipped for now (cloud / AI / stock)
- [-] 683. Assistant scratchpad folder on disk for working files (captions, intermediate renders) — skipped for now (cloud / AI / stock)
- [-] 684. Never changes the workspace layout or opens panels by itself — skipped for now (cloud / AI / stock)
- [-] 685. **References**: attach a TXT, PDF, PNG or JPG file to a prompt — skipped for now (cloud / AI / stock)
- [-] 686. Paste selected Project panel items as references in a prompt — skipped for now (cloud / AI / stock)
- [-] 687. Paste selected timeline clips as references in a prompt — skipped for now (cloud / AI / stock)
- [-] 688. **Custom skills**: SKILL.md files with name and description frontmatter in a per-skill folder — skipped for now (cloud / AI / stock)
- [-] 689. Skills menu and Open Skills folder button — skipped for now (cloud / AI / stock)
- [-] 690. Run a skill with /skill-name in the prompt or pick it from the prompt bar — skipped for now (cloud / AI / stock)
- [-] 691. Assistant picks relevant skills on its own during a chat — skipped for now (cloud / AI / stock)
- [-] 692. Thumbs up and thumbs down plus a feedback form on each response — skipped for now (cloud / AI / stock)
- [-] 693. Task: create and organize bins from a prompt — skipped for now (cloud / AI / stock)
- [-] 694. Task: move and rename clips (for example by scene and take) — skipped for now (cloud / AI / stock)
- [-] 695. Task: apply color labels by rule — skipped for now (cloud / AI / stock)
- [-] 696. Task: generate transcripts for selected media — skipped for now (cloud / AI / stock)
- [-] 697. Task: **detect slates** and read scene and take — skipped for now (cloud / AI / stock)
- [-] 698. Task: add markers from a description — skipped for now (cloud / AI / stock)
- [-] 699. Task: build a stringout from selected clips — skipped for now (cloud / AI / stock)
- [-] 700. Task: build a rough assembly on a new timeline — skipped for now (cloud / AI / stock)
- [-] 701. Task: create caption files — skipped for now (cloud / AI / stock)
- [-] 702. Task: add effects and reframe footage — skipped for now (cloud / AI / stock)
- [-] 703. Task: create masks from a description — skipped for now (cloud / AI / stock)
- [-] 704. Task: apply a color grade from a description — skipped for now (cloud / AI / stock)
- [-] 705. Admin switch to turn the assistant off for an organization — skipped for now (cloud / AI / stock)

### P7.2 Generative Media Tool (26.5 to 27.0)

*Source: Adobe "Generate media with Generative Media Tool", "Generative Media Tool overview" and FAQ*

- [-] 706. **Generative Media Tool** in the Tools panel: drag a range on a track to generate into it — skipped for now (cloud / AI / stock)
- [-] 707. Generative task bar that opens over the selected range — skipped for now (cloud / AI / stock)
- [-] 708. Task bar More options: Pin bar position, Reset bar position, Reset to defaults — skipped for now (cloud / AI / stock)
- [-] 709. Generate video from a text prompt into the range — skipped for now (cloud / AI / stock)
- [-] 710. Video model choice from a Model dropdown (Firefly and partner models) — skipped for now (cloud / AI / stock)
- [-] 711. Per-model settings: resolution, aspect ratio, seed, duration — skipped for now (cloud / AI / stock)
- [-] 712. Advanced settings panel per model — skipped for now (cloud / AI / stock)
- [-] 713. First frame reference taken from the sequence — skipped for now (cloud / AI / stock)
- [-] 714. First frame plus Last frame to generate a transition between two shots — skipped for now (cloud / AI / stock)
- [-] 715. Extra reference frames from the project for style and continuity — skipped for now (cloud / AI / stock)
- [-] 716. Generate audio with the video (Audio toggle) where the model supports it — skipped for now (cloud / AI / stock)
- [-] 717. Estimated generative credit cost shown before Generate — skipped for now (cloud / AI / stock)
- [-] 718. Generate, review in place, edit the prompt and generate again — skipped for now (cloud / AI / stock)
- [-] 719. Generate images into a video track range — skipped for now (cloud / AI / stock)
- [-] 720. Image model choice with resolution and aspect ratio — skipped for now (cloud / AI / stock)
- [-] 721. Reference images for image models — skipped for now (cloud / AI / stock)
- [-] 722. Gemini image models: Google Search grounding toggle — skipped for now (cloud / AI / stock)
- [-] 723. Generate sound effects into an audio track range — skipped for now (cloud / AI / stock)
- [-] 724. Audio type picker: Sound effects, Music, Soundscape — skipped for now (cloud / AI / stock)
- [-] 725. Generated media added as normal clips and project items — skipped for now (cloud / AI / stock)
- [-] 726. Generated files saved in the Captured and Generated scratch disk — skipped for now (cloud / AI / stock)
- [-] 727. Generated items marked so Content Credentials can follow them — skipped for now (cloud / AI / stock)
- [-] 728. **Sync to Video** button in Generate Sound Effects to time the effect to the picture — skipped for now (cloud / AI / stock)
- [-] 729. Record a vocal audio guide that shapes a generated sound effect — skipped for now (cloud / AI / stock)
- [-] 730. Live sampling preview while a generation runs — skipped for now (cloud / AI / stock)
- [-] 731. Placeholder clip on the timeline while a generation runs, removed on cancel — skipped for now (cloud / AI / stock)
- [-] 732. Image References bin that collects reference images used in generations — skipped for now (cloud / AI / stock)
- [-] 733. **Generative History** listing past generations with their prompts and reference frames — skipped for now (cloud / AI / stock)
- [-] 734. Generative credit balance shown from the header bar account icon — skipped for now (cloud / AI / stock)
- [-] 735. Range selection blocked on track types a model can't fill (5.1 tracks) — skipped for now (cloud / AI / stock)
- [-] 736. Range selection that plays well with Extract edits — skipped for now (cloud / AI / stock)
- [-] 737. Project Manager collects generated and extended media from the Captured and Generated folder — skipped for now (cloud / AI / stock)
- [-] 738. **Import from Firefly Boards** as a ready sequence in selection order — skipped for now (cloud / AI / stock)
- [-] 739. Import media generated in Adobe Firefly — skipped for now (cloud / AI / stock)

### P7.3 Generative Extend (Adobe Firefly)

*Source: Adobe "Generative Extend overview" and FAQ*

- [-] 740. **Generative Extend tool**: drag a clip's start or end to add generated frames — skipped for now (cloud / AI / stock)
- [-] 741. Extend audio clips (ambience and room tone, not dialogue or music) — skipped for now (cloud / AI / stock)
- [-] 742. Generate missing transition frames when the clip has no handle (27.0) — skipped for now (cloud / AI / stock)
- [-] 743. Source support from 360p to 4K UHD at any aspect ratio — skipped for now (cloud / AI / stock)
- [-] 744. Interlaced and non-square pixel sources extended as progressive square-pixel frames — skipped for now (cloud / AI / stock)
- [-] 745. Extensions over 30 fps generated at 30 fps; 8-bit SDR output — skipped for now (cloud / AI / stock)
- [-] 746. Dialogue muted in the extension; music clips not eligible — skipped for now (cloud / AI / stock)
- [-] 747. Generated part combined with the original as a new project item (H.264 MP4 or WAV) — skipped for now (cloud / AI / stock)
- [-] 748. Visible marker on the generated part of a clip — skipped for now (cloud / AI / stock)
- [-] 749. AI Models preferences page with the generative AI user guidelines link — skipped for now (cloud / AI / stock)

### P7.4 Media Intelligence and the Search panel

*Source: Adobe "Media intelligence and the Search panel", "Search for similar visuals", "Search for audio using media intelligence", "Manage Media Intelligence metadata"*

- [x] 750. **Search panel** opened from the magnifying glass at the top right of the main window — already: the magnifier at the top right opens Window > Search
- [x] 751. Search scope menu: Everything, Visuals, Audio, Metadata, Text — done: Everything, Visuals (video, stills, sequences, video clips), Audio (audio media and clips), Metadata (fields and stream info), Text (markers and transcripts); name-based, no AI
- [-] 752. **Visual search** in natural language over all project video (semantic, not tags) — skipped for now (cloud / AI / stock)
- [-] 753. Visual results point at the matching section of a clip; several results per clip — skipped for now (cloud / AI / stock)
- [x] 754. Double-click a result to load that section in the Source Monitor — done: double-click a media, clip or transcript result: that section in the Source Monitor with In and Out around it
- [x] 755. Drag a search result to the timeline — done: drag a media, clip, transcript or other-project result to the timeline (or a bin)
- [-] 756. **Search Similar Frames** from the Program Monitor context menu — skipped for now (cloud / AI / stock)
- [-] 757. **Audio search**: find a described sound across clips — skipped for now (cloud / AI / stock)
- [x] 758. Transcript results grouped apart from visual results — done: transcript lines get their own Transcripts group (visual results are AI, skipped)
- [x] 759. Marker search by name, comment or color with jump to position (26.0) — done: marker color swatches in the Search panel (alone they list every marker of those colors), name and comment search, a result jumps the playhead
- [-] 760. Media Intelligence analysis job shown in the Progress panel — skipped for now (cloud / AI / stock)
- [-] 761. Media Intelligence index file per project — skipped for now (cloud / AI / stock)
- [-] 762. Analysis on the NPU or GPU when available — skipped for now (cloud / AI / stock)
- [-] 763. Turn media analysis on or off per project — skipped for now (cloud / AI / stock)
- [-] 764. Re-analyze selected clips — skipped for now (cloud / AI / stock)

### P7.5 Sequence Index panel (26.0)

*Source: Adobe "Navigate timelines with Sequence Index"*

- [x] 765. **Sequence Index panel** (Window > Sequence Index): every clip of the sequence as a table row — done: Window > Sequence Index, a row per clip (C++ model: only rows in view are formatted; 2.1 ms refresh at 2,000 clips)
- [x] 766. Search field across all columns — done: one search field across every column (timecodes searched only when the text has digits)
- [x] 767. Filter: offline media — done: Filters > Offline Media
- [x] 768. Filter: flash frames — done: Filters > Flash Frames
- [x] 769. Filter: transitions — done: Filters > Transitions
- [x] 770. Filter: clips with effects — done: Filters > Clips with Effects
- [x] 771. Filter by label color — done: Filters > Label (as shown, kind defaults included)
- [x] 772. Filter by media type and clip status — done: Filters > Media Type and Clip Status (enabled, disabled, offline)
- [x] 773. **Flash frames** shown in red text — done: flash frames (and offline clips) read in red; the footer counts them
- [x] 774. Flash frame detection rule (clips shorter than a set frame count) — done: panel menu > Flash Frame Threshold, shorter than 1 to 10 frames (3 by default)
- [x] 775. Click a row to move the playhead to that clip — done: click a row: the playhead goes to the clip, which is selected
- [x] 776. Sort by any column — done: click a header to sort, again to reverse
- [x] 777. Drag column headers to reorder; order kept across sessions — done: drag a header to move the column; the order is kept in Preferences
- [x] 778. Export the filtered table to CSV with a column picker — done: Export CSV with a column picker (remembered), the rows as filtered and sorted

## P8. Collaboration and round trips (77)

Productions and project locking (these work on local and shared storage), then the Adobe cloud pieces: Team Projects, Frame.io, Libraries, Stock, Dynamic Link and plug-ins. My main TODO marks most cloud items `[-]`; I list them so the gap is complete.

### P8.1 Productions (local and shared storage, no cloud needed)

*Source: Adobe "About Productions", "Configure Productions settings", "Change project lock status in a Production", "How clips, markers and labels work in a Production", "Move clips and sequences between projects"*

- [x] 779. **Productions**: a folder of linked projects that act as one job — already: production.json and its projects in one folder (src/production.cpp)
- [x] 780. New Production command that creates the Production folder — already: File > New Production
- [x] 781. **Production panel** (Window > Production) listing every project of the Production — already: Window > Production lists every project with its sequences and media
- [ ] 782. Folders inside the Production panel mirrored as folders on disk
- [x] 783. Add existing projects to a Production by dropping them in its folder — already: any .a1edit put in the folder (another machine's too) joins; the folder is watched
- [~] 784. Production settings shared by every project (renderer, scratch disks, color) — partly: the media cache is shared by every project; renderer, scratch disks and color settings are still per project
- [ ] 785. Production scratch disk paths relative to the Production folder
- [~] 786. Media referencing across projects: a sequence clip points to its source clip in another project — partly: a sequence of another project is referenced (plays, nests, follows its project) and media imports as the same file; a single clip doesn't point at a master clip in another project
- [x] 787. No duplicate master clips when a sequence moves between projects — already: moving a bin or importing media uses the same file, so a project never gets the master clip twice
- [ ] 788. Markers on a source clip follow the read/write state of its owning project
- [~] 789. Move clips and sequences between projects by dragging onto a project name — partly: drag a bin onto a project name (or use its menu) to move it with its clips and sequences; single clips don't drag
- [~] 790. Copy clips across projects with references kept — partly: Import from another project brings the same file in (no copy); clip markers and labels don't come along
- [ ] 791. Find the source clip of a sequence clip in another project (Reveal in Project across projects)
- [x] 792. Refresh one project or all projects to pull another editor's saved changes — already: projects are watched and re-read when another editor saves; references follow
- [x] 793. Notification when someone saves a project I have open read-only — done: a project open read-only says who saved it when its file changes on disk (any project, production or not)
- [ ] 794. Several projects open at once, each closed with no memory cost
- [x] 795. Production-wide Search across all projects — done: the Search panel adds the production's other projects' sequences and media (each project's media list read once per change; 0.42 ms over 20 projects of 200 media)
- [x] 796. Convert an existing project into a Production — done: File > Convert Project to Production copies the saved project into a new production folder and opens it there

### P8.2 Project locking

*Source: Adobe "Change project lock status in Production", Collaboration preferences*

- [x] 797. **Enable project locking** preference — done: Preferences > Collaboration > Enable project locking: a <project>.lock beside the project
- [x] 798. User name shown to others when I hold a project lock — done: Collaboration > User name (shared with Team Projects and review notes), written into the lock
- [x] 799. Lock states: Open Read/Write (green pen), Open Read Only, Closed — done: green pen (Read/Write), lock (Read Only), closed (no lock); projectLock.state
- [x] 800. Red lock icon when another editor holds the lock, with their name — done: a red lock whose tip says who holds it; the project opens read-only for me and becomes writable once they let go
- [x] 801. Toggle Read/Write and Read Only from the Project panel lock icon — done: the Project panel's lock icon toggles: read-only lets the lock go, writable takes it (refused while someone holds it)
- [~] 802. Read-only projects still allow Source Monitor edits into another project, playback and export — partly: read-only keeps playback, Source Monitor and export working; one project opens at a time, so there's no editing into another open project
- [x] 803. Open a project read-only from the File menu — done: File > Open Project Read-Only (no lock taken)
- [x] 804. Read-only state shown on the Project panel tab — done: the Project tab reads “(Read Only)”
- [x] 805. Import Workspaces from Projects toggle in Window > Workspaces — already: Window > Workspaces > Import Workspace from Projects

### P8.3 Team Projects (Adobe cloud)

*Source: Adobe "About Team Projects", "Sequence locking", "Visual cues during collaboration", "View versions of a Team Project", "Offline editing and cloud sync status". Needs an Adobe account and Adobe's service.*

- [-] 806. New Team Project with invited collaborators — skipped for now (cloud / AI / stock)
- [-] 807. Invite individuals or groups; remove collaborators — skipped for now (cloud / AI / stock)
- [-] 808. Online collaborator list with presence status — skipped for now (cloud / AI / stock)
- [-] 809. **Sequence locking**: editing a sequence locks it to me; others get view-only — skipped for now (cloud / AI / stock)
- [-] 810. Publish changes with a note to unlock the sequence — skipped for now (cloud / AI / stock)
- [-] 811. Update available badge when a collaborator publishes — skipped for now (cloud / AI / stock)
- [-] 812. Asset status icons: white pen for editing, down arrow for update — skipped for now (cloud / AI / stock)
- [-] 813. Cloud sync icon in the header bar with last-synced tooltip — skipped for now (cloud / AI / stock)
- [-] 814. Offline editing with sync on reconnect — skipped for now (cloud / AI / stock)
- [-] 815. Auto Save History and Browse Versions in the Media Browser — skipped for now (cloud / AI / stock)
- [-] 816. Team Project Versions dialog and a Versions slider — skipped for now (cloud / AI / stock)
- [-] 817. Create a new Team Project from an older version — skipped for now (cloud / AI / stock)
- [-] 818. Archive, restore and delete archived Team Projects — skipped for now (cloud / AI / stock)
- [-] 819. Convert a project to a Team Project — skipped for now (cloud / AI / stock)
- [-] 820. Linked Team Projects for Productions-style splitting — skipped for now (cloud / AI / stock)
- [-] 821. Unlimited relink path history in Team Projects — skipped for now (cloud / AI / stock)

### P8.4 Frame.io review

*Source: Adobe "Share for review with Frame.io", "Import comments as markers", "Add comments on shared projects", Frame.io V4 panel (25.6). Needs a Frame.io account.*

- [-] 822. **Frame.io V4 panel** (Window > Frame.io > Frame.io V4) — skipped for now (cloud / AI / stock)
- [-] 823. Share for review from the header Share button: pick a Frame.io location and preset, upload the sequence — skipped for now (cloud / AI / stock)
- [-] 824. Shared review link for reviewers — skipped for now (cloud / AI / stock)
- [-] 825. Frame-accurate reviewer comments and annotations shown in the panel — skipped for now (cloud / AI / stock)
- [-] 826. Click a comment to jump to its frame — skipped for now (cloud / AI / stock)
- [-] 827. Link Playheads between the Frame.io player and the timeline — skipped for now (cloud / AI / stock)
- [-] 828. Purple badge on media linked to my sequence — skipped for now (cloud / AI / stock)
- [-] 829. Import comments as timeline markers with author and time — skipped for now (cloud / AI / stock)
- [-] 830. Reply, resolve and delete comments from the panel — skipped for now (cloud / AI / stock)
- [-] 831. Upload media to Frame.io from the Project panel — skipped for now (cloud / AI / stock)
- [-] 832. Camera to Cloud media arriving in the project — skipped for now (cloud / AI / stock)
- [-] 833. Workfront integration for review status — skipped for now (cloud / AI / stock)

### P8.5 Creative Cloud Libraries and Adobe Stock

*Source: Adobe "About Creative Cloud Libraries", "Add looks to a library", "Add assets from Adobe Stock"*

- [-] 834. **Libraries panel** with shared libraries — skipped for now (cloud / AI / stock)
- [-] 835. Save a Lumetri look to a library and apply it elsewhere — skipped for now (cloud / AI / stock)
- [-] 836. Graphics, colors, character styles and templates from libraries — skipped for now (cloud / AI / stock)
- [-] 837. Share a library and join a shared library — skipped for now (cloud / AI / stock)
- [-] 838. Adobe Stock search and licensing from the Libraries panel — skipped for now (cloud / AI / stock)
- [-] 839. Watermarked Stock previews replaced by licensed files in place — skipped for now (cloud / AI / stock)

### P8.6 Round trips with other Adobe apps

*Source: Adobe "Work with Photoshop and Premiere", "Edit Premiere audio clips in Audition", "Create a dynamically linked composition"*

- [x] 840. **Dynamic Link**: replace clips with an After Effects composition — already, as a local equivalent: Clip > Edit in Compositor, a live link through files to any compositor (render.mov plays in place when it settles)
- [ ] 841. Import an After Effects composition as a live clip
- [~] 842. Make a linked composition offline and relink it — partly: Restore Unrendered goes back to the original clip; there's no offline/relink state for a link
- [ ] 843. Copy clips from Premiere and paste into After Effects as layers
- [x] 844. **Edit in Adobe Audition**: clip — already, as a local equivalent: Clip > Edit in Audio Editor (any editor; saving updates the clip)
- [~] 845. Edit in Adobe Audition: whole sequence as a multitrack session with video — partly: File > Export > AAF takes the sequence's tracks to a DAW; no video reference goes with it and nothing comes back automatically
- [x] 846. Edit in Adobe Photoshop for stills, with automatic update — done: Edit Original (Ctrl+E) opens the file in its app and watches it; once a save settles every clip and the bin show the new version
- [x] 847. New Photoshop file sized to the sequence (File > New > Photoshop File) — done: File > New > Photoshop File: a blank transparent PSD the sequence's size (RLE, about 1 MB at 4K) in the project folder, imported and opened in the image editor, updating on save
- [x] 848. Import a layered PSD as a sequence
- [x] 849. Import a layered PSD as merged, single layer or individual layers dialog
- [ ] 850. PSD layer comps chosen at import

### P8.7 Plug-ins

*Source: Adobe "Install plug-ins and extensions", "Plug-ins"*

- [ ] 851. **VST3** audio plug-ins
- [ ] 852. Audio plug-in manager entry for VST3 folders
- [x] 853. Third-party video effect plug-in API (OpenFX as the open counterpart) — already: the OpenFX host (src/ofxhost.cpp)
- [ ] 854. UXP extensions panel framework for scripted panels
- [~] 855. Scripting API for automation (Premiere's UXP API) — partly: every command is scriptable over the MCP server (stdio, local socket, localhost HTTP); no UXP-compatible API

## P9. Export, streaming and output (60)

Export overlay details, Content Credentials, smart rendering, SRT streaming, video output cards, social publishing and Media Encoder queue features.

### P9.1 Export overlays (details still missing from my Effects section of Export)

*Source: Adobe "Add a visual watermark during export"*

- [x] 856. Image overlay **Absolute Sizing**: size in pixels instead of a percent of frame height — Absolute Sizing: the image a set number of output pixels wide (0 keeps its own width)
- [x] 857. Text overlay **Prefix** field — Prefix field
- [x] 858. Text overlay **Suffix** field — Suffix field
- [x] 859. Text overlay Format: Prefix and Suffix Only — Format: Prefix and Suffix Only
- [x] 860. Text overlay Format: Source File Name — the topmost visible clip at each frame, found again only when the frame leaves it
- [x] 861. Text overlay Format: Source File Name (Without Extension)
- [x] 862. Text overlay Format: Output File Name — the preview shows the name in Export Settings, not its temporary file
- [x] 863. Text overlay Format: Output File Name (Without Extension)
- [x] 864. Text overlay Offset X/Y
- [x] 865. Timecode overlay Time Source: Media File (the source clip's own timecode) — the topmost clip's start timecode counted on at the media's own rate
- [x] 866. Timecode overlay Offset X/Y
- [x] 867. Timecode overlay with frame count instead of timecode — Display: Timecode or Frame Count, for every Time Source
- [x] 868. Overlays saved as part of a custom export preset — every overlay setting is in the saved preset; the preview-only output name is not

### P9.2 Content Credentials (C2PA) on export

*Source: Adobe "Export videos with Content Credentials"*

- [x] 869. **Content Credentials** section in Export settings — Export Settings > Content Credentials: attach, producer, certificate and key; signed with c2patool (the open-source C2PA tool) on the PATH or beside A1Edit
- [-] 870. Automatic credentials when AI-generated or AI-edited media falls inside the export range — skipped for now (cloud / AI / stock)
- [-] 871. Opt-in identity credentials: verified name — skipped for now (cloud / AI / stock)
- [-] 872. Opt-in: linked social media accounts — skipped for now (cloud / AI / stock)
- [-] 873. Opt-in: generative AI training preference — skipped for now (cloud / AI / stock)
- [x] 874. "Content Credentials: Applied" line in the Output summary — Content Credentials: Applied (or test certificate / c2patool not found / not for this format) in the Output summary
- [x] 875. C2PA manifest written into MP4 and MOV exports — manifest embedded in MP4 and MOV (also M4A, WAV, MP3); validates, signed by the user's certificate or the tool's test one
- [x] 876. Credentials kept through Media Encoder queue jobs — the settings travel with queued jobs; a queued MOV comes out signed

### P9.3 Smart rendering and render options

*Source: Adobe "Smart rendering supported formats", release notes 26.5 (XAVC-I smart rendering)*

- [x] 877. **Smart rendering**: export untouched segments by copying the encoded frames when the sequence and export codecs match — already built (5c1c47a): untouched stretches copied when codec, profile, size and rate match
- [x] 878. Smart rendering for ProRes — already built: ProRes 422/LT/4444, MOV and MXF
- [x] 879. Smart rendering for DNxHD/DNxHR MXF and MOV — already built: DNxHR in MOV and MXF (DNxHD 1080 profiles aren't export presets; DNxHR covers them)
- [-] 880. Smart rendering for XAVC Intra Class 100 and Class 300 — there's no XAVC-I export to smart render into: FFmpeg has no XAVC-I class encoder or Sony's MXF descriptors (XAVC-I media still imports and plays)
- [~] 881. Smart rendering for AVC-Intra and XDCAM HD — a new MXF OP1a · AVC-Intra 100 preset smart renders: untouched AVC-Intra 100 stretches are copied byte for byte (every frame is a key frame). Not done: XDCAM HD (long-GOP MPEG-2 can only be cut at GOP edges) and P2 card output
- [x] 882. Smart-rendered preview files reused for export of matching codecs — with Use Previews, smart rendering copies ProRes/DNxHR render previews of the exported state when the codec and profile match
- [ ] 883. Render bar state for segments that will smart render

### P9.4 SRT streaming

*Source: Adobe "Overview of Secure Reliable Transport", "SRT modes", "SRT settings", "Enable SRT stream"*

- [~] 884. **Adobe SRT** transmit device: stream the Program or Source Monitor over SRT — Program or Source Monitor sent over SRT (H.264 + AAC in MPEG-TS through ffmpeg libsrt), Preferences > Playback; Linux and macOS (named pipes), not yet Windows
- [x] 885. Video Stream and Audio Stream columns for SRT in Playback preferences — Video Stream / Audio Stream checkboxes; audio-only works
- [x] 886. SRT mode: Listener — re-listens when a receiver leaves
- [x] 887. SRT mode: Caller
- [x] 888. SRT mode: Rendezvous
- [x] 889. Stream ID (Caller mode only) — shown and sent only in Caller mode
- [x] 890. Address field — empty listens on every address
- [x] 891. Port field
- [x] 892. Passphrase (10 to 79 characters) for an encrypted stream — AES-128, length checked
- [x] 893. Latency in milliseconds
- [x] 894. Quality Settings to trade bandwidth for picture — Low 720p 2.5 Mb/s, Medium 1080p 6, High 1080p 12
- [x] 895. Streaming indicator in the monitor while a client is connected — SRT badge: grey while waiting, red once a receiver is connected

### P9.5 External video output

*Source: Adobe "Display video on a second monitor", "Previewing on a television monitor", Playback preferences*

- [-] 896. Blackmagic DeckLink output on Linux (Desktop Video SDK) — no DeckLink SDK or ffmpeg decklink device on this system; Transmit to a second display covers monitoring
- [-] 897. AJA output — no AJA SDK available
- [-] 898. NDI output of the Program Monitor — NDI SDK is proprietary and not installed (ffmpeg has no libndi); SRT covers network output

### P9.6 Social and publishing

*Source: Adobe "Export videos for social media channels", "Best practices for exporting video for social media"*

- [-] 899. Publish to YouTube from Export mode (title, description, privacy, playlist, thumbnail) — skipped for now (cloud / AI / stock)
- [-] 900. Publish to Vimeo — skipped for now (cloud / AI / stock)
- [-] 901. Publish to TikTok — skipped for now (cloud / AI / stock)
- [-] 902. Publish to X — skipped for now (cloud / AI / stock)
- [-] 903. Publish to Facebook pages — skipped for now (cloud / AI / stock)
- [-] 904. Publish to Behance — skipped for now (cloud / AI / stock)
- [-] 905. Upload progress and published link in the Progress panel — skipped for now (cloud / AI / stock)
- [-] 906. Social account sign-in managed in Export mode — skipped for now (cloud / AI / stock)

### P9.7 Media Encoder queue features

*Source: Adobe "Export directly to Adobe Media Encoder", "Preset Manager overview"*

- [x] 907. **Watch folders**: drop files into a folder and they encode with a set preset — already built (watchfolders.h, Export dialog > Watch Folders)
- [x] 908. Queue panel with several outputs per source — Add Output on each queued item: the same source and range with the current preset, beside the first output
- [-] 909. Parallel encoding of queue items — one export at a time on purpose: each already fills every core (render pool + encoder threads), so two at once only contend for them
- [x] 910. Encode log with per-item duration and errors — Encode Log.txt in the app data folder, a line per item with start, preset, output, result, duration and the error; Encode Log button
- [x] 911. Post-encode actions (open folder, copy to location, shut down) — When done: open the output folder, copy the exports to a folder (on a worker), or shut down (session only)
- [x] 912. Ingest and transcode on import in the background while editing — already built (ingest.h: Project Settings > Ingest copy or transcode in the background, relinked when done)
- [~] 913. **Preset Manager**: import and export .epr preset files — presets import and export as files (with their group); Adobe .epr files are not read
- [x] 914. Preset groups and favorites in the Preset Manager — favorites (star) listed first, user presets grouped with dividers
- [x] 915. Preset Browser search — search field narrows presets by name or group

## P10. Formats, cameras and hardware (46)

Camera raw formats, still and legacy formats, and platform or GPU work.

### P10.1 Camera raw and camera formats

*Source: Adobe "What's new" 25.x to 27.0, release notes 26.5 and 27.0, "Supported file formats"*

- [-] 916. **ARRIRAW** (.ari) decode with ARRI debayer settings — ARRIRAW needs ARRI's proprietary SDK; no open decoder (ffmpeg has none)
- [-] 917. **ARRICORE** media from ALEXA 35 Xtreme without transcoding — ARRICORE needs ARRI's proprietary SDK
- [-] 918. ARRIRAW HDE (.arx) decode — ARRIRAW HDE needs ARRI's proprietary SDK
- [-] 919. **ProRes RAW** decode — ProRes RAW: the system ffmpeg 6.1 has no decoder (ffmpeg 8 adds prores_raw); revisit with it
- [-] 920. ProRes RAW source settings on the timeline: ISO, exposure offset, color temperature, tint — follows 919
- [-] 921. **Canon Cinema RAW Light** (.crm) decode, including EOS C50, R6 Mark III, R6 V and C400 files — Canon Cinema RAW Light needs Canon's SDK; no open decoder
- [-] 922. Canon RAW source settings (ISO, white balance, color space) — follows 921
- [-] 923. **Sony X-OCN** (LT, ST, XT) decode, including BURANO V3 5.8K anamorphic and 3.8K Super 35 — Sony X-OCN needs Sony's RAW SDK; no open decoder
- [-] 924. Sony FX5 X-OCN LT, C1 and C2 — follows 923
- [-] 925. Sony RAW source settings (ISO, white balance, gamma) — follows 923
- [x] 926. **CinemaDNG** image sequences — numbered DNG runs import as one clip, debayered by ffmpeg's DNG reader
- [x] 927. Phantom Cine (.cine) — .cine imports and debayers (checked with FFmpeg's FATE sample)
- [-] 928. Nikon N-RAW — Nikon N-RAW needs Nikon's SDK; no open decoder
- [-] 929. RED R3D: source settings panel on the timeline (ISO, Kelvin, tint, exposure, IPP2 output transform) — the R3D bridge exists only when built against RED's SDK, which isn't available here to build or test a settings panel against
- [-] 930. Blackmagic RAW source settings panel (ISO, white balance, exposure, gamma) — same for Blackmagic's BRAW SDK
- [-] 931. Camera raw settings applied to many clips at once — follows 929 and 930
- [-] 932. RED and BRAW decoders bundled so they work without me setting SDK paths — RED's and Blackmagic's SDK licences don't allow bundling their decoders

### P10.2 Still image and other formats

- [x] 933. **Photoshop PSD** import (flattened)
- [x] 934. PSD import as layers, as a sequence, or merged (Import Layered File dialog)
- [-] 935. **Illustrator AI and EPS** import, rasterized at import size — no PostScript or PDF rasterizer to build on: Ghostscript (AGPL) isn't something to bundle, Qt PDF isn't in the Qt used, and FFmpeg reads neither
- [x] 936. **HEIF/HEIC** in the folder import and media browser lists (the Import dialog already lists .heic) — HEIF/HEIC in the folder import, Media Browser, Import dialog and watch folders lists (decoded where the system libav reads HEIF)
- [x] 937. **AVIF** stills — AVIF stills (libdav1d), in every import list
- [x] 938. **JPEG XL** stills — JPEG XL stills (libjxl), in every import list
- [~] 939. 16-bit PNG decoded at full depth — 16-bit PNG imports and decodes, but frames reach the compositor at 8 bits a channel: VideoFrame has no 16-bit RGB format yet
- [x] 940. Targa (.tga) and ICO import — Targa and ICO: single-file image2 stills decode now (the probe's queued packet is read before any seek), ICO counts as a still
- [x] 941. DV and HDV (.dv, .m2t) streams — .dv and .m2t listed and imported (libav DV and MPEG-TS)
- [x] 942. DVD VOB import — .vob listed and imported (MPEG-2 PS)
- [~] 943. XDCAM and P2 card structures read as clips with spanned files joined — importing a card folder (or its CONTENTS / XDROOT / BPAV / PRIVATE folder) brings in its clips, not the files, whether folder import is on or not (cards.h). P2 joins a clip's OP-Atom video and per-channel audio, and spans the camera tied together with the XML Connection on the same card, into one MOV by stream copy on a worker (the media cache's Card Clips folder, reused while it's newer than the card). XDCAM HD and EX clips import as they are. Not done: spans that continue on another card, and XDCAM EX spanned clip folders
- [x] 944. Sony XAVC S, XAVC HS and XAVC-I card structures — PRIVATE/M4ROOT/CLIP (XAVC S / HS) and XDROOT/Clip (XAVC-I) cards import as their clips, AVCHD's PRIVATE/AVCHD/BDMV/STREAM too
- [x] 945. WMA audio — WMA listed and imported
- [x] 946. Broadcast WAV (BWF) timecode read from the bext chunk — the bext time reference becomes the clip's start timecode (at the indeterminate media rate)
- [x] 947. Core Audio Format (.caf) import — CAF listed and imported

### P10.3 Hardware and platform

*Source: Adobe technical requirements 26.x and 27.0, "Hardware accelerated decoding and encoding", "Set up Premiere for DirectX HDR"*

- [ ] 948. **Windows on ARM** native build
- [x] 949. Linux ARM64 build (aarch64) — already built (8dc4460): the CI matrix builds a1edit-linux-arm64 on ubuntu-24.04-arm, and audiodsp.h has NEON paths beside SSE
- [ ] 950. Hardware 4:2:2 10-bit decode for H.264 and HEVC (NVIDIA Blackwell NVDEC)
- [x] 951. Hardware decode of H.264 and HEVC in MXF — already built: VideoDecoder picks hardware by codec, not by container (openCodec), so H.264 and HEVC in MXF decode on VideoToolbox, D3D11VA, CUDA or VA-API like any other file (no GPU here to run it on)
- [ ] 952. Intel Quick Sync decode and encode on Linux (QSV/oneVPL)
- [-] 953. On-device AI features accelerated on NVIDIA TensorRT — skipped for now (cloud / AI / stock)
- [-] 954. On-device AI features accelerated on an NPU — skipped for now (cloud / AI / stock)
- [x] 955. System Compatibility Report at launch with a minimum GPU memory check — the startup report (and Help > System Compatibility Report, which always answers and names the OS, CPU threads, RAM and GPU memory) checks GPU memory: under 2 GB is below the minimum, under 4 GB short for 4K. Read from DRM sysfs (amdgpu, Intel discrete) or nvidia-smi on Linux and DXGI on Windows (the Windows path isn't built here); macOS unified memory isn't checked. The check runs on a worker now
- [x] 956. Alert when the OS falls below the minimum supported version — the report alerts below Windows 10 1809, macOS 12 or Linux kernel 5.4
- [ ] 957. **HDR UI and monitors on Linux** (Wayland color management, PQ output to an HDR display)
- [ ] 958. DirectX HDR on Windows: HDR in the Source and Program Monitors
- [ ] 959. Extended Dynamic Range monitoring on macOS (EDR)
- [x] 960. HDR sequence working spaces (Rec. 2100 PQ, Rec. 2100 HLG) for sequences, not only for media — already built (72ed629): Sequence Settings and the Color Management panel set a sequence's working color space to Rec. 709, Rec. 2100 PQ or Rec. 2100 HLG, and exports follow it
- [~] 961. Lumetri HDR White, HDR Specular and HDR Range in an HDR sequence — HDR Range on the color wheels is already built (96e1eca). HDR White and HDR Specular aren't: Lumetri bakes into an 8-bit 33³ LUT over display-encoded values, and highlights above white need a float grading path first

## P11. Projects, timeline, touch and accessibility (42)

Relinking, several open projects, 26.x and 27.0 timeline preferences, Search panel extras, touch input, accessibility and diagnostics.

### P11.1 Relinking and project handling

*Source: Adobe "Relink offline media automatically" (26.0), release notes 26.5 and 27.0*

- [x] 962. Historical path tracking: current path plus two earlier paths per media file — saved per media file in the project; on open a missing file is looked for at its earlier paths too
- [x] 963. Two-pass search: project folder and subfolders, then the parent folder — on open, off the interface thread and cancellable: the project folder breadth-first, then the parent (that part only), at most 200,000 entries; Preferences > Media turns it off; Link Media > Search Automatically runs it again
- [x] 964. Cross-platform relink (Windows drive letters to Linux and macOS mount paths) — Windows drive letters, UNC shares, /Volumes, /media, /run/media and /mnt paths mapped to this system's mounts and to the project folder (longest path end first)
- [x] 965. Link Media dialog context menu: Locate, Make Offline, Reset — one shared menu for every row; Make Offline keeps a file out of the search, Reset asks for it again
- [x] 966. Relink to a file with fewer audio channels handled without orphan clips (Fewer Audio Channels dialog) — Fewer Audio Channels dialog: remove the orphaned clips or disable them (one undo step with the link), or cancel
- [ ] 967. **Several projects open at once**, each with its own Project panel tab
- [ ] 968. Drag items between open projects
- [ ] 969. Close one project while others stay open
- [-] 970. Adobe Stock previews with a cart icon to license in place — skipped for now (cloud / AI / stock)

### P11.2 Timeline and trim (26.x to 27.0)

*Source: Adobe release notes 26.5 and 27.0*

- [x] 971. **Live Ripple Edit** preference: turn off live timeline updates so a ripple trim applies on mouse release — Preferences > Timeline > Live Ripple Edit (on): the clips a ripple trim carries move with the drag; off, they move on release
- [x] 972. Matching Trim preference to stop dynamic timeline updates during ripple trims — the same setting in Preferences > Trim (Dynamic timeline updates during ripple trims)
- [x] 973. Timeline preference for **automatic track creation** when an edit needs a new track — already built: Preferences > Timeline > Add tracks automatically when editing source clips onto the Timeline
- [x] 974. Selection Follows Playhead button on the timeline header — already built: the Selection Follows Playhead chip on the timeline header (tests/ui/timeline-prefs)
- [x] 975. Rounded clip corners and refreshed clip styling in the timeline (26.0 UI) — already built: rounded clip bodies (radius 3) and Premiere 26 clip colors (1c9f2d2)
- [x] 976. Separator lines between caption, video and audio content views drawn once — already built: the caption lane separator and the video/audio divider are one item per column, not per track
- [-] 977. Generative Extend stripes over the generated part of a clip — skipped for now (cloud / AI / stock)
- [x] 978. Insufficient media warning drawn on a transition that repeats frames — red and white stripes over the frames a transition repeats, at its start (incoming clip runs out) and end (outgoing), with a tooltip; follows Alignment

### P11.3 Search panel extras

*Source: Adobe release notes 26.0, 26.3*

- [-] 979. Search panel size slider for thumbnails, waveforms and transcript text — skipped for now (cloud / AI / stock)
- [-] 980. Make a subclip from a marker result in the Search panel — skipped for now (cloud / AI / stock)
- [-] 981. Search panel results update when transcribed clips leave the sequence — skipped for now (cloud / AI / stock)
- [-] 982. Voice Activity Detection model before speech-to-text for cleaner transcripts — skipped for now (cloud / AI / stock)

### P11.4 Touch input

*Source: Adobe "Control Premiere through touch and gesture", "Use thumbnail controls in the Project panel"*

- [x] 983. **Thumbnail controls** on Icon View clips: Frame Step, Shuttle, In and Out buttons — Frame Step, Shuttle, In and Out under the picture of a touched tile (one bar, made only on that tile)
- [x] 984. Shuttle button doubles speed up to 32x; drag for 1x to 32x — each tap doubles 1x to 32x; a drag sets 1x to 32x, left for reverse, stopping on release
- [x] 985. Drag on the In or Out button to scrub and set the point — dragging In or Out scrubs across the tile and sets the point on release
- [x] 986. "Thumbnail controls for all pointing devices" in the Project panel menu — Project panel menu: Thumbnail Controls for All Pointing Devices (saved with the project view)
- [ ] 987. One-finger tap to select and drag clips to the timeline or Program Monitor
- [ ] 988. Two-finger scroll in panels with scroll bars
- [ ] 989. Two-finger scrub in Icon View and the Program Monitor
- [x] 990. Touch-only edits make overwrite edits — already built: a drop on the timeline is an overwrite edit unless Ctrl is held (TimelinePanel dropFiles), and a touch drag carries no modifiers

### P11.5 Accessibility

*Source: Adobe "Accessibility overview", "Navigate Premiere using the keyboard", "Screen reader, screen magnifier and OS accessibility support"*

- [x] 991. **Screen reader** names and roles on buttons, fields and panels (Qt Accessible properties) — icon buttons (named by their tooltip, checkable chips report checked, press action), panels (named panes), dropdowns (their tooltip), the Preferences and Keyboard Shortcuts lists; Qt Quick buttons, fields and checkboxes name themselves
- [x] 992. Panel focus ring that follows keyboard panel cycling — already built: Select Next/Previous Panel (Ctrl+Shift+. and ,) moves the blue panel outline
- [~] 993. Dialogs fully usable with Tab, arrow keys and Enter — Enter presses the default button in every dialog and Tab moves through its buttons, fields, checkboxes and dropdowns; icon-only buttons are not in the Tab chain yet
- [x] 994. Ctrl+Tab moves focus to the category list in dialogs with one (Preferences, Keyboard Shortcuts) — Preferences (categories, Up/Down pick one, focus ring) and Keyboard Shortcuts (command list)
- [x] 995. Follows the desktop high-contrast setting — Appearance > Follow the desktop: the portal's high contrast (org.freedesktop.appearance contrast, GNOME high-contrast) raises Contrast
- [x] 996. Follows the desktop text scale and cursor size — the desktop's text-scaling-factor multiplies the interface font size; its cursor size (or XCURSOR_SIZE) redraws the trim and tool cursors
- [~] 997. Screen magnifier friendly focus tracking — focused Qt Quick controls report focus to the accessibility bus; custom canvases (timeline lanes, monitors) do not
- [x] 998. Audio description track on export (a second audio stream flagged as descriptive) — Audio Description Track in the track header menu; Export leaves it out of the main mix and writes the full mix as a second stream flagged descriptions + visually impaired (MP4, TS; MKV keeps visually impaired; MOV only the track name)
- [x] 999. Reduce motion setting for UI animations — Appearance > Reduce motion, also on when the desktop asks: panel scrolls, glides, track height, menus, toasts and indeterminate bars stop animating

### P11.6 Updates and diagnostics

*Source: Adobe "Best practices for updating Premiere", technical requirements, release notes*

- [x] 1000. GPU detection that avoids falling back to software rendering, with a notice when it does — detection and the software fallback were built (crash guard, Vulkan retry, CPU rasterizer check); now a notice at startup says the GPU failed last time and where to try it again
- [-] 1001. Feedback and bug report form inside the app with logs attached — skipped for now (cloud / AI / stock)
- [-] 1002. Beta channel next to the release build with its own preferences — skipped for now (cloud / AI / stock)
- [-] 1003. Long-term support build line with security fixes only — skipped for now (cloud / AI / stock)
