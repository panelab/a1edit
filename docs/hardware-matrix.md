# Hardware matrix

Every machine A1Edit has been tried on, and what happened. A row goes in only
after someone ran the checks on that machine; "not run" stays until then.

Fill a row from Help > System Compatibility Report > Copy Report (adapter, driver,
renderer, decode and export paths) and the log's "First frame on screen" line.
`bin/startup-bench` gives the first-frame time of a first start (fresh profile).

## Checks

| Check | How |
| --- | --- |
| Start | Fresh profile. The window shows and the log has "First frame on screen". |
| Open 4K HEVC | Open a project with 4K H.265 10-bit clips. No hang, the opening overlay counts up. |
| Play | 10 s of playback, dropped frames from `A1EDIT_PERF=1`. |
| Scrub | Drag the playhead across the sequence for 10 s. No stall past 1 s. |
| Export H.264 GPU | The GPU preset the dialog offers. The renderer line names the GPU, not "encoded on the CPU". |
| Export HEVC 10-bit | H.265 Main10, GPU preset where the dialog offers Main10. |

## Machines

| Machine | CPU | GPU and driver | OS | RAM | Disk | Renderer | Decode | Encode | First frame (cold) | Start | Open 4K HEVC | Play | Scrub | Export H.264 GPU | Export HEVC 10-bit |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Desktop, 2026-12-11 | Ryzen 7 5800X, 16 threads | GeForce RTX 2060 SUPER 8 GB, nvidia 615.78.08 | Linux 7.2.15 (Omarchy), Xvfb | 46 GB | NVMe SSD | OpenGL | not run | NVENC H.264 and H.265 8/10-bit pass the trial encodes; AV1 refused (no AV1 encoder on this card) | 5.2 s | pass | not run | not run | not run | not run | not run |
| KVM virtual machine (cloud), 2026-12-11 | AMD EPYC 9J14, 14 vCPU (bench held to 2 CPUs) | No GPU: QEMU display adapter [1234:1111], bochs-drm, reported as virtual | Ubuntu 24.04.5, Linux 7.0.0, Xvfb | 62 GB (bench held to 4 GB) | Cloud block volume; the kernel reports it rotational, so the hard-disk settings apply (2 I/O threads, longer audio buffer) | Software | Software (no hardware device) | CPU: libx264, libx265; the GPU presets fall back with "GPU export unavailable, rendering on the CPU" | 3.3 s (median of 3, 2 CPUs, 4 GB) | pass | pass (2 × 20 s 3840x2160 HEVC Main10) | pass: 30.0 of 30 fps, 0 dropped, Auto resolution | pass: 301 seeks in 10 s, longest GUI gap 35 ms | pass on the CPU: 40 s of 4K in 86 s | pass on the CPU: Main10 yuv420p10le, 40 s of 4K in 114 s |
| MacBook Pro M3 Pro (Mac15,6), 2026-12-12, v0.0.2-beta release | Apple M3 Pro, 11 cores (5P + 6E) | Apple M3 Pro, 14-core GPU, Metal 4 (13.6 GB shared) | macOS 27.2.1 (26B131) | 18 GB | Internal SSD | Metal | VideoToolbox from the CLI (a frame at 9 s: 0.42 s of CPU, 1.07 s with `A1EDIT_HWACCEL=off`). In the app the software copy played the 4K HEVC Main10 test pattern (cheap enough to decode), so the report has no Decode line | VideoToolbox H.264, H.265 and H.265 Main10 pass the trial encodes | 1.27 s (median of 3, fresh profile) | pass | pass (10 s 3840x2160 HEVC Main10) | pass: 30.0 of 30 fps, 0 dropped | not run | pass on the GPU: 10 s of 4K in 8.9 s (libx264 10.1 s) | pass on the GPU: Main10 yuv420p10le, 10 s of 4K in 8.2 s (libx265 17.9 s) |
| ASUS ZenBook 14 UX434DA, 2026-12-12, PR #52 (f0bfc81) | Ryzen 7 3700U, 4 cores / 8 threads | Radeon RX Vega 10 [1002:15d8] (2 GB carved out), driver 31.0.21927.4000 | Windows 10 Pro | 14 GB usable | NVMe SSD | Vulkan (this Vega hangs on Direct3D 11, so it starts on Vulkan) | D3D11VA for 4K HEVC Main10 and H.264 | AMF H.264 on the GPU; libx264 on the CPU | not run | pass | pass (4K HEVC Main10) | pass: 4K HEVC Main10 26.7 fps at half resolution, 86 dropped in 10 s (0.6 fps on v0.0.2-beta); 1080p H.264 30.1 fps | not run | pass on the GPU (Vulkan): 10 s of 4K with AMF in 39.5 s (127 s with the CPU renderer before); libx264 167.6 s (278 s before) | not run |
| MacBook Pro M3 Pro, 2026-12-21, 0.0.4-beta with local changes | Apple M3 Pro | Apple M3 Pro | macOS 27.2.1 | 18 GB | unmeasured | Metal (QRhi) | VideoToolbox and software | VideoToolbox | unmeasured | 4K Main10 opened | 9 early drops on two clips, then 30 fps for 10 s | 96 ms max GUI gap | 14 s in 8.80 s | 14 s in 14.22 s |

### MacBook Pro · 2026-12-21

Native arm64 Release, Qt 6.9.3, base `1fbf1e62` with the local source and test patch. The installed app and existing checkout were left intact.

- On the external display the test window had 1300 × 800 backing pixels. On Retina it had 2600 × 1600. Text and markers looked sharp. Temporary test window flags were needed because the normal window snapped back to the external display.
- Injected pinch and pixel-wheel events passed. Both fade handles took presses. Labels, transitions, FX badges, keyframes and markers kept their proportions. Continuous thumbnail request times were within 50 ms of the expected positions. Physical trackpad feel and exact decoded keyframe imagery remain unverified.
- With 406 clips, zoom redrew 73.7 times per second. Edits averaged 2.3 ms and the app reported 0.95 GB RAM.
- Single-clip playback reported 30 fps with zero drops, but the GUI paused for 3.41 s at startup. With two clips, nine frames dropped early. The next 10 s held 30 fps with no further drops and a maximum GUI gap of 31 ms. Peak resident memory was 1.50 GB and 2.45 GB respectively. Over 10 s of scripted program seeks, maximum seek latency reached 223 ms.
- Both GPU exports decoded without errors. Each contained 420 frames at 3840 × 2160 and 30 fps. H.264 High used yuv420p and HEVC Main10 used yuv420p10le.

### Notes: MacBook Pro M3 Pro, 2026-12-12

- Unit tests from a source build: 591 passed, 0 failed, 23 skipped offscreen. On Metal: 591 passed and 1 failed, `audioEffectsAreCheap` (pitch at 4.2 % of a core; 0.5 % when run again).
- Tests on the GPU, VideoToolbox decode and VideoToolbox encode all pass on Metal and offscreen.
- VideoToolbox exports run at about 73 % of ffmpeg's own speed with the same encoder (8.9 s against 5.7 s for 10 s of 4K). They use about 6 times less CPU than libx264.
- CoreML (`A1EDIT_AI_PROVIDER=coreml`, ONNX Runtime 1.22, provider defaults) was 2 to 6 times slower than the processor:

  | Model | Processor | CoreML |
  | --- | --- | --- |
  | MODNet | 172 ms | 332–436 ms |
  | RVM | 286 ms | 651–800 ms |
  | SAM | 583 ms | 7.2–8.9 s |
  | BiRefNet | 7.8 s | never finished |

  - BiRefNet waited on Apple's Neural Engine compile for more than 5 minutes.
  - Every process that had used CoreML aborted at exit.
  - Since then: CoreML gets ML Program, processor and GPU only, plus a model cache; sessions are let go before exit. These have not been timed on the Mac yet.
- A CMake configure given `CMAKE_PREFIX_PATH=~/Qt/6.9.3/macos` linked Qt's FFmpeg 7.1 against FFmpeg 8.1 headers, and 31 tests failed. Since then, a set `FFMPEG_ROOT` is the only place searched.

## Still to try

None of these has a row yet. They are the machines the hardware audit was
written about, in rough order of how many people have them:

- Intel UHD 620 laptop (4 threads, 8 GB, shared memory), Windows 10 and 11
- Intel HD 4000 (Ivy Bridge), Windows 10: the oldest Direct3D 11 class
- Ryzen 5700G (Vega iGPU), Windows 11: the machine behind the first-frame hang
- Radeon RX 500 series and RX 6000 series, Windows and Linux (Mesa, VA-API)
- NVIDIA Maxwell (GTX 900) and an RTX 40 card
- Optimus laptop (Intel + NVIDIA), Windows and Linux
- A 2017-2018 Intel Mac on macOS 13.3, and an M1 on macOS 13.3 (the oldest supported)
- Snapdragon X laptop (Windows on ARM, x64 emulation)
- A virtual machine with a virtual GPU adapter: VMware, VirtualBox and Hyper-V (the KVM row above has none), and a remote desktop session
- 4 GB RAM laptop with a hard disk
