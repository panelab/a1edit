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

## Still to try

None of these has a row yet. They are the machines the hardware audit was
written about, in rough order of how many people have them:

- Intel UHD 620 laptop (4 threads, 8 GB, shared memory), Windows 10 and 11
- Intel HD 4000 (Ivy Bridge), Windows 10: the oldest Direct3D 11 class
- Ryzen 5700G (Vega iGPU), Windows 11: the machine behind the first-frame hang
- Radeon RX 500 series and RX 6000 series, Windows and Linux (Mesa, VA-API)
- NVIDIA Maxwell (GTX 900) and an RTX 40 card
- Optimus laptop (Intel + NVIDIA), Windows and Linux
- Apple Silicon Mac and a 2015-2017 Intel Mac on macOS 12
- Snapdragon X laptop (Windows on ARM, x64 emulation)
- A virtual machine with a virtual GPU adapter: VMware, VirtualBox and Hyper-V (the KVM row above has none), and a remote desktop session
- 4 GB RAM laptop with a hard disk
