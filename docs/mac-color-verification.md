# MacBook Pro verification for A1Edit

Run this brief with `claudeAgent/claude-opus-5-5` after the owner confirms login. Test the supplied commit. Keep the owner's files, preferences and working tree intact. Use generated footage and a disposable project. Report failures before making any product changes.

## Establish the build

Record the requested and actual commit, branch, local modifications, chip, native architecture, macOS version, RAM, display model and HDR mode, Qt, compiler, FFmpeg and build type. Omit serial numbers and personal paths. If the checkout has unrelated changes, use a clean checkout. Never discard local work. Use the repository's existing Qt and FFmpeg setup.

```sh
git status --short --branch
git rev-parse HEAD
uname -m
sw_vers
sysctl -n machdep.cpu.brand_string hw.memsize
clang --version
ffmpeg -version
cmake -S . -B build-mac-color -DCMAKE_BUILD_TYPE=Release
cmake --build build-mac-color --parallel 4
python3 bin/verify-color build-mac-color
```

Use a logged-in desktop and native Cocoa. The runner prints an evidence directory containing results.json and separate logs. Verify that the application and tests are native binaries with `file`. Check the log for the renderer actually selected. Record missing dependencies, skipped cases, timeouts, crashes and software fallback explicitly. A failed fixture blocks the dependent cases. Run the full suite separately with `ctest --test-dir build-mac-color --output-on-failure` and preserve its log.

## Color acceptance checks

1. Run the focused suite. Require all seven Qt cases and all four UI scripts to finish without failures or skipped assertions. Inspect each UI log for script completion. Confirm that a legacy project still follows media settings.
2. Put a PQ highlight ramp, saturated Rec. 2020 patches, an SDR grayscale ramp and a white title on a timeline. Record source metadata with ffprobe. Save a copy. In Color Management select Wide Gamut (Tone Mapped). Expect Rec. 2100 PQ working space, Max RGB, output compression enabled and Rec. 709 default export. Switch to Direct HLG and Direct PQ. Confirm the default export follows each direct space. Verify undo, redo, save, reopen and saved presets.
3. Keep media tone mapping fixed. Compare Clip, Max RGB, Filmic, Hue Preservation and By Channel on the same frame. Check highlight roll-off and saturated patches using exported pixel values. Verify media settings remain unchanged. Override the curve at export and verify the project retains its own setting.
4. Toggle output gamut compression on the saturated patch. Compare equal coordinates on SDR output, retaining screenshots and sampled RGB values. The compressed patch should retain more low-channel detail. Check a neutral patch for unwanted tint. A matching HDR export should bypass SDR conversion. Inspect transfer, primaries and matrix with `ffprobe -v error -select_streams v:0 -show_entries stream=pix_fmt,color_space,color_transfer,color_primaries -of json FILE`.
5. Repeat with GPU rendering and with `A1EDIT_GPU=off`. Record renderer, codec, bit depth, frame number and observed differences. Verify EDR on a capable physical display separately. Screenshots and software rendering cannot establish EDR brightness.

## Remaining roadmap coverage

Use the target revision's TODO.md and open PRs. Give each outstanding ID a row even if blocked. Recheck partially complete descriptions against the code. Never mark an unimplemented feature passed because its panel opens.

- 427, 429, 430, 432 — use two disposable projects. Check references, moves, marker and label retention, read-only edits and reopen.
- 433–441 — use the checks above. Separately test ACEScct, SDR graphic brightness, color-aware Look LUTs, Lumetri working-space behavior, HDR controls and 16-bit PNG gradients. Record distinct sample levels before and after compositing.
- 442–448, 452, 454–456 — exercise mask keyframes and combinations, live waveforms, channel routing, merged-clip gaps and linked source edits. Verify undo and reopen.
- 457–470 — distinguish VST3 scanning from audible processing. Use a trusted installed plug-in and measure bypass versus enabled output. For integrations, streaming, presets, smart rendering and camera cards, record actual available applications, fixtures and devices. Mark missing prerequisites blocked.
- 471–481 — check Mac EDR, keyboard focus and magnifier tracking. Identify Windows, Linux, GPU and touch requirements separately. Trackpad input alone cannot establish touchscreen support.
- 482–488 — compare previous and candidate Release builds on identical media, layout, power and display settings. Record raw timings, run count, median, p95, dropped frames, memory and renderer. Use the 17-effect fixture and a 2,000-clip sequence. Separate keyframe insertion from input-to-visible-frame latency. Report virtual displays separately for issue 61. Include import cancellation, audio dropouts, GPU export and panel search checks.
- On a revision containing PR 200, run `build-mac-color/a1edit_tests productionFoldersOnDisk` and report the measured Apple Silicon result against 50 ms. On a revision containing PR 203, run `build-mac-color/a1edit_tests oversampledEffectsCostLittle`. Only a native Intel Mac result can verify the Intel requirement. Record the tested SHA for each.

## Return the report

Write a Markdown report and a machine-readable case list in the evidence directory. Include environment, commit, commands, totals and a table with TODO or PR, scenario, expected, observed, status, evidence path and next action. Use PASS, FAIL, BLOCKED or NOT RUN. For failures give minimal reproduction steps, repeat count, first relevant error and artifact links. Retain logs, sample values, timings and screenshots locally. Return the absolute report path and summarize blockers. Do not publish artifacts or change PRs.
