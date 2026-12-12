# TODO: hardware support

A1Edit has to run on almost any PC: NVIDIA, AMD Radeon and Ryzen APUs,
Intel HD/UHD/Iris/Arc, Apple Silicon and Intel Macs, Linux on Mesa or the
NVIDIA driver, VMs, and low-end machines with 2-4 cores, 4-8 GB of RAM, a
hard disk and 0.5-2 GB of GPU memory. Right now some machines work, some
hang while loading, and some show a wrong "GPU memory below the minimum:
0.5 GB" report. This list comes from an audit of the code on 2026-12-11
(master at `8f03466`). Line numbers are from that commit.

Same format as `TODO.md`: **macro** areas (H1, H2, ...) split into numbered
items. Each item names the problem, where it is, and the fix I have in mind.

Status: a ticked item has its fix in the tree; a bold "Left:" at its end
says what part is still open, and an unticked item says why. Since
v0.0.2-beta (2026-12-11, master `25d1640`) every platform branch compiles
and passes the unit tests in CI: Linux x86_64 and ARM64, Windows x64 and
ARM64, macOS Apple Silicon and Intel. CI machines have no real GPU, so
hardware paths (GPU decode and encode, AI providers, VRAM budgets) are
still only tried on the machines in `docs/hardware-matrix.md`.

## What's left

As of 2026-12-12, after v0.0.2-beta.

**1. Done, verified in CI on all six platforms.** Windows and macOS
compile, pass the unit tests and package (they had never been compiled).
Windows ARM64 builds (#124); the Linux x86_64 packages build against
glibc 2.35 (#122); macOS builds its own FFmpeg for 12.0 (#123). The
"Startup time" and "Minimum macOS of bundled libraries" steps run. Real
bugs found on the way: a proxy whose ffmpeg crashed was never retried and
said nothing (Windows); SRT streaming froze with FFmpeg 7+; convolution
reverb cost 5x what it should with GCC 11 -O3; MSVC 14.52 for ARM64
miscompiled `std::min` in the transitions (crash); Effect Controls' text
fields lost keys to shortcuts.

**2. Done, never tried on the hardware it is for.**
- GPU encode: VAAPI on Linux AMD/Intel (#75), Media Foundation (#76),
  AMF and QSV on Windows.
- GPU decode: D3D11VA, VideoToolbox.
- AI providers: `A1EDIT_AI_PROVIDER=coreml|dml` (#114); the CUDA device
  pick with two NVIDIA cards (#113).
- The shared VRAM budget on a 1 GB card (#94); decode/draw overlap in
  export on a real GPU (#107); half playback on battery (#121).
- The Windows ARM64 build on a Snapdragon laptop (#124); the Linux x86_64
  packages starting on Ubuntu 22.04 and Debian 12 (#122); the Intel .dmg
  on macOS 12-13 (#123).
- Real machines (#126): two rows so far.

**3. Not done.**
- The other 20 panels still built at startup (#26).
- A timed first-start benchmark (#115, #116): the class comes from
  threads, RAM and VRAM.
- Linux ARM64 packages need glibc 2.39: Qt's ARM64 binaries need 2.38.
- No fix yet: 67, 77, 95, 98, 99.

**4. Your call.** ONNX Runtime 1.22's dylib needs macOS 13.3: raise the
minimum to 13.3, or ship an older ONNX Runtime. The bundled-library check
stays a warning until then.

To build and check on a new Linux machine: `bin/build`, then `bin/test`
(unit, about 15 minutes to compile) and `bin/uitest-fast` (UI, an hour;
`UITEST_JOBS=1 bin/uitest-fast NAME` for one script).

## Do these first

The ten items most likely behind "hangs while loading" and the wrong report:

1. **#17**: the startup watchdog blames any 25 s freeze on the GPU and restarts.
2. **#31**: Windows has no RAM detection; every PC counts as 8 GB.
3. **#22, #23**: project open and crash recovery probe all media on the GUI thread.
4. **#25**: the CMake build skips the QML compiler, so all QML compiles at every first start.
5. **#27**: up to 13 ffmpeg encoder probes start at once at launch.
6. **#1-#3**: GPU memory is miscounted for Qualcomm, VMs, iGPUs with 0 dedicated, and every Mac.
7. **#11**: no `NvOptimusEnablement` / `AmdPowerXpressRequestHighPerformance`, so hybrid laptops draw on the iGPU.
8. **#62**: hardware decode that falls back to software decodes on one thread.
9. **#85, #86**: GPU render failures drop layers silently instead of falling back to the CPU.
10. **#13, #19**: no OpenGL or D3D12 step on Windows, and blocks never lift after a driver update.

---

## H1. Detecting the machine and the compatibility report

- [x] 1. **Count shared memory for every integrated GPU on Windows, not only AMD and Intel.** `gpuMemoryMbNow` adds `SharedSystemMemory` only for vendor 0x1002 and 0x8086, so Qualcomm Adreno (0x5143, Windows on ARM), Microsoft (0x1414), VMware (0x15AD) and VirtualBox (0x80EE) adapters still report "0.5 GB, below the minimum". *Where: `src/settings.cpp:1225-1240`. Fix: when dedicated is ≤ 1 GB, add shared memory whatever the vendor, or ask D3D12 for `D3D12_FEATURE_DATA_ARCHITECTURE.UMA` and treat UMA adapters as shared.*
- [x] 2. **Don't skip adapters that report 0 dedicated memory.** `desc.DedicatedVideoMemory > 0` drops some Intel iGPUs entirely, so the number shown can come from a virtual display adapter instead. *Where: `src/settings.cpp:1230`. Fix: keep them and use `DedicatedSystemMemory + SharedSystemMemory`.*
- [x] 3. **Read GPU memory on macOS.** The function returns -1 there, so Macs never get a report. *Fix: `MTLCreateSystemDefaultDevice().recommendedMaxWorkingSetSize`, and `hasUnifiedMemory` to mark Apple Silicon and Intel Iris as shared.*
- [x] 4. **Read Intel iGPU memory on Linux.** i915 has no `mem_info_vram_total`, so Intel laptops report "unknown". The new `xe` driver uses different sysfs files. *Where: `src/settings.cpp:1203-1218`. Fix: for i915/xe iGPUs, report a share of RAM (half, as the driver allows); for `xe` dGPUs read the `tile*/vram*` size.*
- [x] 5. **Report the GPU that is actually drawing, not the biggest one.** `best = max(...)` over all adapters reports the dGPU while Qt Quick may draw on the iGPU. *Where: `src/settings.cpp:1214,1236`. Fix: match the adapter to `QRhiDriverInfo::deviceId` / `vendorId` of the window's QRhi, and report per adapter.*
- [x] 6. **Log every adapter at startup.** Name, vendor ID, device ID, driver version, dedicated and shared memory, plus the graphics API in use and which gpuguard steps are blocked. Without this I can't tell from a user's `a1edit.log` why their machine fails. *Fix: write it next to the existing "First frame on screen" line in `src/main.cpp:1190`.*
- [x] 7. **Put the GPU name, driver and renderer in the Help report.** `systemSummary()` shows only a memory number. *Where: `src/settings.cpp:1281`, `src/qml/Main.qml:3976`. Fix: add GPU name, driver version, "Interface: Direct3D 11 / Vulkan / Software", "Decode: D3D11VA / CUDA / software", "Export: GPU / CPU", with a Copy button.*
- [x] 8. **Treat integrated GPUs as their own class in the report.** "Needs 2 GB of GPU memory" is wrong for an iGPU with 16 GB of shared RAM, and scary for one with 8 GB that edits HD fine. *Where: `src/settings.cpp:1253-1266`. Fix: for shared-memory GPUs, judge by RAM and CPU instead; warn only for 4K or when RAM is under 8 GB.*
- [x] 9. **Make the dialog do something.** It says "Use proxies and a lower playback resolution" but offers only OK, Cancel and "Don't Show Again". *Where: `src/qml/Main.qml:3976-3993`. Fix: add an "Apply low-end settings" button (see #120) and a link to Preferences > Graphics.*
- [x] 10. **"Don't Show Again" should silence only the issues shown.** Today it turns off `generalCompatibilityCheck` for good, so a new problem (driver change, full disk) never shows. *Fix: give each issue an id, store dismissed ids, and drop Cancel since it does the same as OK.*

## H2. Choosing the interface renderer

- [x] 11. **Ask hybrid laptops for the fast GPU.** There are no `NvOptimusEnablement` or `AmdPowerXpressRequestHighPerformance` exports, so on Optimus and AMD switchable laptops Windows runs the UI, export, HDR window and D3D11VA decode on the iGPU. *Fix: in `src/main.cpp`, `extern "C" { __declspec(dllexport) DWORD NvOptimusEnablement = 1; __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1; }`.*
- [x] 12. **Add a GPU picker in Preferences > Graphics.** Some users want the iGPU (battery) and some the dGPU. *Fix: list DXGI adapters / Vulkan physical devices, store the choice, apply it with `QT_D3D_ADAPTER_INDEX` before the window and the LUID for the export device.*
- [x] 13. **Add OpenGL and D3D12 to the Windows fallback chain.** Today it goes D3D11, then Vulkan, then software. Intel HD 2000-4600 has no Vulkan driver on Windows, so one hang drops straight to the CPU renderer, the slowest choice on those machines. *Where: `src/main.cpp:329-351`. Fix: steps `ui` (D3D11), `ui-d3d12`, `ui-vulkan`, `ui-opengl`, then software, each with its own gpuguard step.*
- [x] 14. **Order the chain by vendor.** AMD Vega iGPUs hang on D3D11 but run Vulkan; old Intel has only OpenGL and D3D11. *Fix: pick the first step from the vendor ID (DXGI) before trying, instead of finding out by hanging.*
- [x] 15. **Check for a real Vulkan device, not just the loader.** `QVulkanInstance::create()` succeeds with no GPU or only lavapipe, which costs two more failed starts. *Where: `src/main.cpp:335`. Fix: create a throwaway `QRhi::Vulkan` (or call `vkEnumeratePhysicalDevices`) and reject it if `gpuguard::isSoftwareDevice` says so.*
- [x] 16. **Probe the API that will actually draw.** `cpuRasterizer()` always makes a D3D11 device on Windows or GL on Linux, even after the window moved to Vulkan, and it does so on the GUI thread at startup. *Where: `src/interfacebackend.cpp:38-54`. Fix: probe `QQuickWindow::graphicsApi()`; skip it when the step is `ui-vulkan`.*
- [x] 17. **Stop the watchdog from blaming slow machines on the GPU.** Any 25 s GUI freeze between window creation and 60 s after the first frame blocks the backend and restarts A1Edit. A Celeron with a hard disk opening a project passes 25 s easily, restarts, opens the same project again, and after two rounds is stuck on the software renderer. This matches "keeps loading". *Where: `src/main.cpp:1257-1285`. Fix: only blame the GPU when a frame is outstanding (render thread saw `beforeRendering` without `afterRendering`); set an atomic "busy loading" flag around project open and recovery; scale `hangMs` up on ≤ 4 threads.*
- [x] 18. **Cap restarts and say what happened.** The relaunch is silent; the user just sees the window vanish and come back. *Fix: pass `--after-gpu-restart=<reason>` to the new process and show a one-line banner: "Drawing with Vulkan because Direct3D 11 stopped responding. Try the GPU again".*
- [x] 19. **Lift blocks when the driver or GPU changes.** Blocks only lift on a new A1Edit version, so updating the driver or adding an eGPU leaves the machine on software. *Where: `src/gpuguard.cpp:112-120`. Fix: store vendor ID, device ID and driver version with the block; ignore the block when they differ.*
- [x] 20. **Add "Try the GPU again" in Preferences > Graphics.** *Fix: clear the gpuguard state file entries and restart.*
- [x] 21. **Keep one pipeline cache per backend and device.** Switching backend or GPU overwrites `pipelines.qtcache`, so the next start pays the full compile again (14.5 s on NVIDIA Vulkan once). *Where: `src/main.cpp:355-364`. Fix: name the file after the API and device ID.*

## H3. Startup on low-end PCs ("keeps loading")

- [x] 22. **Open projects from the command line, file association and drag-drop off the GUI thread.** `openOrImport` calls the blocking `open(path)`, which runs `probeAll()` with `blockingMapped` on the GUI thread, before `app.exec()` and inside the watchdog window. *Where: `src/main.cpp:1355`, `src/project.cpp:787-797`, `src/qml/Main.qml:3553`. Fix: route project files to `openLater(path)` as the Home screen already does.*
- [x] 23. **Restore crash recovery off the GUI thread.** `restoreRecovery()` probes all media synchronously. The watchdog's `_exit(3)` leaves the autosave behind, so the next start offers Recover, which stalls again: a loop. *Where: `src/project.cpp:741-752`. Fix: `restoreRecoveryLater()` like `openLater`; same for Revert (`Main.qml:848`) and `importProject` (`project.cpp:846`).*
- [x] 24. **Show a progress screen while a project loads.** Today the window just sits there. *Fix: a "Opening project: 34 of 210 media" overlay fed by `openLater`'s probe progress.*
- [x] 25. **Compile QML ahead of time in the CMake build.** The `.pro` has `qtquickcompiler`, but CMake (what CI ships) adds 187 QML files with `qt_add_resources`, so 71.6k lines of QML compile on the GUI thread on every first start after an install. *Where: `CMakeLists.txt:170-178`. Fix: `qt_add_qml_module(a1edit URI A1Edit QML_FILES ...)`.*
- [x] 26. **Create panels on first show, not at load.** 37 panels (Lumetri, Scopes, Libraries, Stock, Team, Image Editor...) are built in `engine.load()` whatever the workspace shows. *Where: `src/qml/Main.qml:3555-3600`. Fix: a factory on `Ui.showPanel` like `binPanelComponent`, or `Loader { asynchronous: true; active: wanted }`.* **Done for 17 rarely used panels (Clip Grid, Events, Libraries, Review, Team Project, Audio Analysis, History, Image Editor, Info, Reference, Markers, Templates, Metadata, Production, Stock Audio, Color Management, Search): Components in `Ui.panelFactories`, built by `Ui.ensurePanel(id)` on first show, command or search. Startup median 1918 to 1815 ms (2 CPUs, no GPU, `bin/startup-bench`). Left: the other 20, which the default workspaces show or other panels reach by id; each needs its own pass.**
- [x] 27. **Don't start every encoder probe at launch.** One ffmpeg process per GPU encoder starts at once (up to 13; 9 with the BtbN Windows build). On 4 GB and a hard disk that is nine `ffmpeg.exe` loading DLLs while the window loads, and three NVENC sessions at once can hit the session limit and mark encoders broken. *Where: `src/exporter.cpp:119-150`. Fix: filter by GPU vendor, run one or two at a time, start after the first idle moment or when Export opens, and cache results on disk keyed by ffmpeg mtime and driver version.*
- [x] 28. **Run `ffmpeg -encoders` once.** It runs twice at startup (`cliHasEncoder` and `encoderCache`) with different timeouts. *Where: `src/ffmpeg.cpp:117-120`, `src/exporter.cpp:100`. Fix: one cached list; don't cache a timed-out read as "none" (Defender scanning a fresh `ffmpeg.exe` can take more than 5 s).*
- [x] 29. **Move the audio device check off the GUI thread.** `checkCompatibility` calls `QMediaDevices::defaultAudioOutput()` before the first frame while Qt Multimedia is still loading on the pool. *Where: `src/settings.cpp:1292`. Fix: do it inside the pool lambda, or start the check 3 s after the first frame.*
- [x] 30. **Defer font enumeration.** `QFontDatabase::hasFamily` before the window forces a full font scan, slow with a cold fontconfig cache or many Windows fonts on a hard disk. *Where: `src/main.cpp:201,640`. Fix: resolve the default graphics font when the first text layer needs it.*
- [x] 31. **Detect RAM on Windows.** `installedRamGb()` returns 8.0, `usedRamGb()` 0 and `freeSystemRamGb()` 8 on Windows. A 4 GB laptop gets an 8 GB budget, the memory gate never triggers, and the "Low memory" warning never shows. *Where: `src/settings.cpp:1081-1145`. Fix: `GlobalMemoryStatusEx` (`ullTotalPhys`, `ullAvailPhys`) and `GetProcessMemoryInfo` (`PrivateUsage`, link psapi).*
- [x] 32. **Don't stat every AI model at startup.** The `AiModels` constructor checks model files on the GUI thread, and `gpuWanted()` loads `nvcuda`/`libcuda.so.1` before the cheap `installed("gpu")` check. *Where: `src/aimodels.cpp:336,486-497`. Fix: check `installed("gpu")` first; do the rest on the pool.*
- [x] 33. **Delay cache pruning.** The media cache prune and stale preview sweep run 5 s after start at normal priority, alongside probes and thumbnails. *Where: `src/main.cpp:813,1019`, `src/settings.cpp:778`. Fix: wait for 60 s or the first idle moment, on `backgroundPool()`.*
- [x] 34. **Cache the nvidia-smi answer.** It runs at every start on Linux with the NVIDIA driver, holding one of processPool's two slots for up to 3 s. *Where: `src/settings.cpp:1216-1219`. Fix: store it keyed by `/proc/driver/nvidia/version`.*
- [x] 35. **Tell Qt Multimedia not to probe GPU video APIs.** A1Edit uses it only for audio, yet its FFmpeg backend probes VDPAU, CUDA, VA-API, QSV and Vulkan, including the VA-API path that can hang on NVIDIA Linux. Quit then waits on it with no timeout. *Where: `src/main.cpp:295-303,1433`. Fix: set `QT_FFMPEG_DECODING_HW_DEVICE_TYPES` and `QT_FFMPEG_ENCODING_HW_DEVICE_TYPES` to empty before `QGuiApplication`; use a timed wait at quit.*
- [x] 36. **Measure startup on a slow machine in CI.** *Fix: a job that runs with `A1EDIT_PERF=1` under a 2-core, 4 GB cgroup limit and fails when the first frame takes longer than a set time.* Ran in CI on 2026-12-11 (master, Linux x86_64): median 1791 ms against the 20 s limit, held to 2 CPUs and 4 GB. On the KVM VM in the matrix: 3331 ms.

## H4. RAM budgets

- [x] 37. **Make `memoryReservedGb` scale with RAM.** The default of 4 leaves 1 GB on a 4 GB machine and 2 GB on 6 GB, so A1Edit sits in lean mode with the "using X of Y GB" toast. *Where: `src/settings.cpp:545,1147-1149`. Fix: default "auto" = `clamp(installed * 0.35, 1.5, 4)`.*
- [x] 38. **Scale the scrub cache with RAM.** 384 MB per decoder and 1 GB total, fixed, and the memory gate never lowers it. *Where: `src/videodecoder.cpp:617,629`. Fix: `VideoDecoder::setScrubBudget(bytes)` from `applyPrefsNow`, about `ramGb / 8`, halved under pressure.*
- [x] 39. **One memory budget helper for all caches.** Waveforms 192 MB, GPU idle pool 256 MB, screen fx 128 MB, undo 256 MB: about 830 MB fixed. *Where: `src/mediaviews.cpp:563`, `src/gpurenderer.cpp:321`, `src/screenfx.cpp:129`, `src/timeline.cpp:984`. Fix: `memoryBudget(fraction)` reading `availableRamGb` and the pressure flag.*
- [x] 40. **Trim GPU pools under memory pressure.** The pressure handler calls `window->releaseResources()`, which never reaches GpuRenderer's pools. *Where: `src/main.cpp:1404`. Fix: a `GpuRenderer::trim()` called from the same handler.* The trim request is a process-wide serial in `GpuRenderer` (`requestTrimAll()`); the monitors, the HDR output window and the export device each trim before their next frame.
- [x] 41. **Count VRAM in `maxDecoders`.** It scales with RAM only (`ramGb / 0.4`), per compositor; program, source, export and preroll each get their own. A 2 GB card with 8 hardware decoders at 4K HEVC runs out. *Where: `src/main.cpp:525`, `src/compositor.cpp:573`. Fix: a global hardware decoder count capped at `vram / 300 MB` (2-3 on ≤ 2 GB or iGPU); past it, open in software.*

## H5. CPU threads and background work

- [x] 42. **Share one thread budget across decoders.** Each software decoder takes `min(cores, 8)` frame threads; with 10 decoders plus preroll a 4-thread i3 runs dozens of decode threads, and frame threading adds N frames of latency on every seek. *Where: `src/videodecoder.cpp:198`. Fix: `max(1, cores / activeVideoLayers)`, capped at `cores / 2` on ≤ 4 threads; slice threads while paused or scrubbing.* **Slice threads not done, on purpose:** measured 2026-12-11 on a 1080p H.264 file with a 300-frame GOP (seek plus one frame, mean of 5): 4 threads 354 ms frame vs 343 ms slice, 8 threads 340 vs 326. About 4%, inside the noise, because x264 and x265 write one slice per frame by default. Switching would mean reopening the codec at every pause and scrub, which costs more than that.
- [x] 43. **Let the thumbnail pool drop to one thread.** `qBound(2, ideal / 3, 6)` is 2 even on a 2-thread Celeron. *Where: `src/mediaviews.cpp:96`. Fix: `qBound(1, ...)` with low priority.*
- [x] 44. **Lower background priority on Windows and macOS too.** `becomeBackgroundThread()` only nices on Linux. *Where: `src/parallel.h:107`. Fix: `SetThreadPriority(THREAD_MODE_BACKGROUND_BEGIN)` on Windows (also lowers I/O priority), `pthread_set_qos_class_self_np(QOS_CLASS_UTILITY)` on macOS.*
- [x] 45. **Pause background jobs while playing.** Thumbnails, waveforms, conform and ioPool jobs keep running during playback; only the export queue pauses. *Where: `src/parallel.h:117-131`, `src/mediaviews.cpp:493-501`, `src/conform.cpp:43`. Fix: a global atomic `playbackActive` from `Player::playingChanged`; job loops wait on it.* Thumbnails, waveforms, spectrograms and conform jobs wait (on 4 threads or fewer). A conform can wait because the player decodes the media itself until the conformed file exists.
- [x] 46. **Don't build waveforms on import on small machines.** `audioWaveformsOnImport` defaults to true, so a folder import keeps a 2-core machine and its hard disk busy for minutes. *Where: `src/settings.cpp:132`, `src/main.cpp:842-845`. Fix: default off on ≤ 4 threads or a rotational disk; build when the clip becomes visible.*
- [x] 47. **Report a fair thread count to OpenFX plug-ins.** `multiThreadNumCPUs` reports all cores while decoders and `parallelFor` already use them. *Where: `src/ofxhost.cpp:861`. Fix: `pixelPool()->maxThreadCount() + 1`.*
- [x] 48. **Degrade decoding when Auto resolution gives up.** Auto stops at 1/4 and does nothing when decode is the bottleneck. *Where: `src/player.cpp:492,1363-1367`. Fix: when `m_autoGaveUp`, set `skip_loop_filter = AVDISCARD_ALL` and `AV_CODEC_FLAG2_FAST` on playback decoders, and show "Create proxies?" once.*
- [x] 49. **Give the audio mix more headroom on slow machines.** 250 ms lookahead and an 80 ms buffer underrun on a hard disk with CPU contention. *Where: `src/audiofeed.cpp:67,399`, `src/settings.cpp:117,126`. Fix: turn on `extendBuffer` (1 s) on ≤ 4 threads or a rotational disk; raise the mix thread's priority.*
- [x] 50. **Cap proxy and ingest ffmpeg threads.** Both use every core at normal priority and starve playback. *Where: `src/proxymanager.cpp:141-160`, `src/ingest.cpp:69-71`. Fix: `-threads` at cores/2 and lower process priority.*

## H6. Hard disks, USB drives and network shares

- [x] 51. **Detect rotational storage.** *Fix: `/sys/block/*/queue/rotational` on Linux, `IOCTL_STORAGE_QUERY_PROPERTY` with `IncursSeekPenalty` on Windows, IOKit on macOS. Expose `Settings::isRotational(path)`.*
- [x] 52. **Use fewer I/O threads on spinning disks.** `ioPool` is always 6 threads, and `probeAll` fans out on the global pool from inside it, so a folder import thrashes the heads. *Where: `src/parallel.h:139`, `src/mediapool.cpp:249`. Fix: 2 threads when the media is on a rotational disk.*
- [x] 53. **Stat growing files off the GUI thread.** `refreshGrowing` runs every 60 s on the GUI thread, stats every file every tenth tick and probes changed ones synchronously. A spun-down USB disk freezes the UI. *Where: `src/mediapool.cpp:844-875`. Fix: do it on ioPool and post results back.*
- [x] 54. **Move preview cache revalidation off the GUI thread.** `revalidate()` calls `QFileInfo::exists` on every segment 150 ms after each edit. *Where: `src/previewcache.cpp:129,368,398-412`. Fix: cache media mtimes between passes and sweep on ioPool.*

## H7. Hardware decode

- [x] 55. **Check the codec, profile and bit depth before picking hardware.** The loop takes the first device type that opens and never asks whether it can decode this file, so 4:2:2 H.264, H.264 High10, 4:2:2 HEVC on NVDEC, AV1 before RTX 30 and HEVC on HD 4000 all go to "hardware" and fail. *Where: `src/videodecoder.cpp:170-192`. Fix: a capability table (type, codec, profile, pix_fmt, max size); on hwaccel init failure try the next type before software.*
- [x] 56. **Mark the decoder as software when `pickFormat` refuses hardware.** `m_hardware` stays true, which disables `skipAhead` and makes `frame()` build a second software twin for a file already decoding in software (double RAM and CPU). *Where: `src/videodecoder.cpp:135-149,354,525`. Fix: clear `m_hardware` from `pickFormat`.*
- [x] 57. **Remember files whose hardware decode failed.** Every new decoder for the same file (preroll, source monitor, export) tries hardware again and fails again. *Where: `src/videodecoder.cpp:274-279`. Fix: a global set of failed paths; open those in software. Tolerate a few receive errors before falling back.*
- [x] 58. **Fall back at the current position, not the last seek.** `fallBackToSoftware()` seeks to `m_seekUs`; a failure ten minutes into playback reopens at 0 and decodes up to 20,000 frames in one call. *Where: `src/videodecoder.cpp:221-230`. Fix: pass the requested time in.*
- [x] 59. **Create hardware devices with a deadline.** `av_hwdevice_ctx_create` runs under one global mutex with no timeout; a hung VAAPI or CUDA init (old i965, nouveau, a sleeping dGPU) freezes every thread that opens a video. *Where: `src/ffmpeg.cpp:59-77`. Fix: create devices once on a gpuguard Worker with a 3 s deadline; a timeout counts as failed.*
- [x] 60. **Recover the hardware device after a driver reset.** Success and failure are both cached forever; after a TDR every decoder keeps getting the dead device. *Where: `src/ffmpeg.cpp:66-75`. Fix: drop the cached device after several errors in a row; retry a failed type once after a delay.*
- [x] 61. **Try VAAPI after CUDA on Linux NVIDIA machines.** If `/proc/driver/nvidia/version` exists the list is CUDA only, so Optimus laptops wake the dGPU for every decode and a CUDA failure after a driver update has no hardware fallback. *Where: `src/ffmpeg.cpp:93-95`. Fix: `{CUDA, VAAPI}` with VAAPI pinned to the non-NVIDIA render node.*
- [x] 62. **Thread the decoder when hardware falls back.** Threads are set only in the `!m_hardware` branch, so a file that opened for hardware and then went to software decodes on one thread: 4K plays like a slideshow on every vendor. *Where: `src/videodecoder.cpp:168-200`. Fix: on the first software frame, reopen with `openCodec(false)` and reseek.*
- [x] 63. **Pick the right VAAPI render node.** `nullptr` takes the first node, which on Intel iGPU + AMD dGPU machines may be the weak one. *Where: `src/ffmpeg.cpp:70`. Fix: enumerate `/dev/dri/renderD*`, prefer the one matching the UI's adapter.*
- [x] 64. **Decode AV1 in hardware where the GPU can.** `avcodec_find_decoder(AV1)` returns libdav1d, which has no hardware configs, so RTX 30+, Arc, RDNA2+ and M3 never decode AV1 on the GPU. Builds without dav1d open the native `av1` decoder in software mode and fail every frame. *Where: `src/videodecoder.cpp:155`. Fix: in hardware mode open `av1` by name when its hw config matches, otherwise `libdav1d`; never open native `av1` without a hwaccel.*
- [x] 65. **Skip VideoToolbox for ProRes on Intel Macs.** Without Afterburner, VT decodes ProRes in software one frame at a time plus a copy, slower than FFmpeg's threaded `prores`. *Where: `src/ffmpeg.cpp:88-89`. Fix: hardware ProRes only on Apple Silicon Pro/Max/Ultra or later.*
- [x] 66. **Only use hardware decode where it pays.** Each frame is copied GPU to CPU and uploaded again; on iGPUs and for 1080p H.264 on 4+ cores that is slower than software. *Where: `src/videodecoder.cpp:183-191,253`. Fix: hardware for HEVC, AV1, VP9 or ≥ 2160p, or when cores ≤ 4; software otherwise.*
- [ ] 67. **Import decoder surfaces straight into textures.** Longer term: skip the download and re-upload. *Where: `src/videodecoder.cpp:253`. Fix: `QRhiTexture::createFrom` with the D3D11/VAAPI/VT surface when decoder and renderer share a device.* **Not done. Needs a shared device between decoder and renderer on each backend; too big for this pass.**
- [x] 68. **Preroll only the software twin.** Preroll opens a hardware decoder and a twin with up to 8 threads for every clip in the next 1.5 s. *Where: `src/compositor.cpp:513-517`. Fix: preroll the twin with hardware off; open hardware lazily.* **Done: a decoder opened paused (`VideoDecoder(path, hardware, deferHardware)`, which the compositor passes when it renders paused: a preroll, a monitor at rest) opens no GPU decoder when the stream would go to one (`hardwarePays`); its frames come from the software twin, and the GPU decoder opens the first time a frame falls through to it, once playback outgrows the twin, or for a still (`frameAt`, `keyframeAt`). A stream that software decodes quicker opens in software at once, with no twin, as before. Test: `pausedOpeningDefersTheGpuDecoder`. Left: on a GPU, how many decoder sessions a preroll of four 4K HEVC clips holds now (none until playback) against before (four, plus four twins).**
- [x] 69. **Guard hardware decode against crashes.** A driver segfault in VAAPI or NVDEC on one file crashes A1Edit at every launch of that project. *Fix: a `gpuguard::begin("decode")` step around the first hardware open and decode of a session; two crashes turn off `graphicsHardwareDecode` and say why.*
- [x] 70. **Don't write 10-bit intermediates as H.264 High10.** No NVDEC before Blackwell and no VAAPI, QSV or VT decode it, so Stabilize and Optical Flow clips always decode on one thread. *Where: `src/mediajobs.cpp:264-265`. Fix: HEVC Main10, ProRes or DNxHR.*

## H8. Hardware encode

- [x] 71. **Retry a failed GPU export in software.** NVENC session limit (OBS or Discord open), out of VRAM, unsupported 10-bit or size, or a driver reset ends the export with "ffmpeg failed". *Where: `src/exporter.cpp:3218-3221`. Fix: when `isGpuEncoder(presetId)` and ffmpeg fails in the first pass, rerun with `libx264` / `libx265` / `libsvtav1` and say so.*
- [x] 72. **Probe encoders with the real arguments.** The probe encodes 256x144 8-bit with default options; the export adds `-preset p5`, `-multipass`, `-rc vbr`, `-profile`, `-level`, AMF `-usage`. Older system ffmpeg (Ubuntu 20.04's 4.2 has no p1-p7) passes the probe and fails every export. *Where: `src/exporter.cpp:133-140`. Fix: probe with `videoArguments()` at draft quality.*
- [x] 73. **Probe 10-bit separately.** Maxwell NVENC, Polaris and Vega AMF and Skylake QSV list "H.265 · GPU" and fail on Main10 and HDR. *Where: `src/exporter.cpp:522-530`. Fix: `#10bit` probe variants with `-pix_fmt p010le -profile:v main10`; hide Main10 and HDR when they fail.*
- [x] 74. **Check encoder size limits before export.** H.264 is capped at 4096 wide on NVENC, QSV and VT; HEVC at 4096 on Maxwell and Polaris/Vega AMF; NVENC also has minimum sizes. *Where: `src/exporter.cpp:1584` (`conform`). Fix: a per-encoder table, or a lazy probe at the target size; switch to software or warn in the dialog.*
- [x] 75. **Add VAAPI encoders.** No `h264_vaapi`, `hevc_vaapi` or `av1_vaapi`, so Linux AMD on Mesa and older Intel never get hardware encode. *Where: `src/exporter.cpp:124-126`. Fix: presets with `-vaapi_device <node> -vf format=nv12,hwupload`, probed and ranked after NVENC/AMF/QSV.* **Left: untested, this machine has no VAAPI device.**
- [x] 76. **Add `h264_mf` on Windows.** Media Foundation reaches the GPU encoder on machines where AMF or QSV runtimes are missing. *Where: `src/exporter.cpp:124-126`.* **Left: never compiled, Windows only.**
- [ ] 77. **Convert to YUV on the GPU for GPU encoders.** RGBA frames are converted on the CPU before going back to NVENC/AMF/QSV, which caps 4K throughput on 2-4 cores. *Where: `src/exporter.cpp:613,2869`. Fix: an NV12/P010 output pass in `OffscreenGpu`, or feed `bgra` to encoders that convert on the GPU.* **Not done.**
- [x] 78. **Fix interlaced NVENC.** `takesInterlace()` includes `h264_nvenc` but never adds `-flags +ilme+ildct`, so woven frames are coded progressive. *Where: `src/exporter.cpp:269,666-681`. Fix: add the flags and field order, or route interlaced output to x264.*
- [x] 79. **Remember which preview encoder worked.** The NVENC/AMF/QSV/VT/x264 chain restarts from the top for every preview segment. *Where: `src/previewcache.cpp:686-691`. Fix: start each segment from the last preset that worked.*
- [x] 80. **Stagger the probes.** All candidates start at once and wait in sequence (8 s each), so several hung inits (a QSV dispatcher on an AMD box) cost N x 8 s. *Where: `src/exporter.cpp:127-149`. Fix: one shared deadline, at most 2 in parallel, only for the vendor present (see #27).*

## H9. GPU renderer: failures must fall back, not go black

- [x] 81. **Check `create()` on render targets.** `texture->target->create()` is never checked; `isTextureFormatSupported(RGBA16F)` only proves sampling. On GLES 3.0 without `EXT_color_buffer_half_float` or GL 2.1, HDR, linear color, blend modes and motion blur render black. *Where: `src/gpurenderer.cpp:169,992,1118`, `src/motionblur_gpu.cpp:42`. Fix: probe once by creating and clearing a 16x16 RGBA16F target; gate those paths on `m_halfFloatTargets`.*
- [x] 82. **Fall back when R8/RG8 textures are missing.** 8-bit YUV planes upload as R8/RG8 unchecked; on GL 2.1 without `ARB_texture_rg` (old Intel GMA, VirtualBox) every video layer disappears. *Where: `src/gpurenderer.cpp:551-557`. Fix: an `m_rgTextures` flag like `m_deepTextures`; send frames through `toImage()` RGBA when false.*
- [x] 83. **Use the device's real texture size limit.** Sizes clamp to a hard-coded 8192; stills, titles and frames upload at native size with no `TextureSizeMax` check, so a 12k photo vanishes on 4096-limit devices (Intel Gen4-6, VMware, VirtualBox). *Where: `src/gpurenderer.cpp:48,586-588,631`. Fix: read `resourceLimit(QRhi::TextureSizeMax)` and downscale large images on the CPU first.*
- [x] 84. **Size transition and matte textures to what is visible.** They use `viewport.size()`, the zoomed frame: a 4K sequence at 400% on HiDPI asks for about 15360x8640 RGBA16F, around 1 GB each. *Where: `src/gpurenderer.cpp:832,837,847`. Fix: `viewport.intersected(target)`, capped by `TextureSizeMax`.*
- [x] 85. **Don't return from blend passes without drawing.** `if (!accumulate || !spare || !single) return;` leaves stale pixels on the monitor and exports the previous frame as valid. *Where: `src/gpurenderer.cpp:997-998`. Fix: fall back to the single-pass RGBA8 path, or clear and flag the frame failed.*
- [x] 86. **Make `render()` report failure.** It returns void; a null `acquire`, failed pipeline or null `prepare` drops a layer silently, so exports ship frames with missing layers instead of using the CPU path that exists. *Where: `src/gpurenderer.h:46`, `src/gpurenderer.cpp:430,1096`. Fix: set `m_failed`, return bool, and have `GpuDevice::render` return false so `Compositor::flatten` runs.*
- [x] 87. **Fall back per monitor when its renderer fails.** If `GpuRenderer` is invalid (old GL driver rejecting the GLSL 120 / 100 es shaders) the monitor draws nothing; the flatten path only runs when the whole window is software. *Where: `src/programview.cpp:69-74`. Fix: switch that view to `paintFlat` when `!isValid()` or failures repeat.*
- [x] 88. **Drop the renderer when the scene graph is invalidated.** It is reused while `rhi()` has the same pointer value; after a device loss Qt can recreate the QRhi at the same address. *Where: `src/programview.cpp:26-29`. Fix: reset on `sceneGraphInvalidated` / `releaseResources()`, or track a generation counter.* **No change. Qt deletes the renderer with its node when the scene graph goes, so a new QRhi never meets the old one.**
- [x] 89. **Count device loss.** A TDR or `VK_ERROR_DEVICE_LOST` shows only as a failed frame; the export finishes on the CPU but the cause is never logged, so every export retries a device that keeps resetting. *Where: `src/exporter.cpp:1290,1297,1431`. Fix: check `isDeviceLost()`, log it and count it in gpuguard.*
- [x] 90. **Check 32-bit index support for Puppet.** It draws with `IndexUInt32` without `isFeatureSupported(QRhi::ElementIndexUint)`, which ES2-class GL lacks. *Where: `src/gpurenderer_fx.cpp:211`. Fix: split into 16-bit batches when missing.*
- [x] 91. **Cache Color Mode Adjustment mask textures.** `channelCoverage` runs on the CPU and uploads a full-size RGBA8 texture every frame. *Where: `src/gpurenderer_fx.cpp:97-98`. Fix: cache by coverage `cacheKey()` like `maskTexture()`.*
- [x] 92. **Split heavy blur passes.** Camera Blur (96 taps), Glow (up to 161) and Bokeh (64) each run as one full-frame quad; at 8K on GPUs without mid-draw preemption (pre-Gen9 Intel, GCN1) that risks the 2 s Windows TDR, which kills Qt Quick's device too. *Where: `src/shaders/layerfx.frag:633,898`, `src/shaders/modernfx.glsl:163-174`. Fix: cap taps by pixel radius at preview scale; draw in scissored bands.* **Done: every effect pass is drawn as scissored horizontal bands of at most 32 M texture reads each (`GpuRenderer::fxBands`, reads a pixel from each kind's loop: Camera Blur 96, Glow 2n + 2, Bokeh 64, Channel Blur 99, the VR disks 48, other blurs 33-40, the rest 4). 8K Camera Blur is 95 draws, 1080p Camera Blur 6, a cheap 1080p pass 1. The picture is byte-identical in 22 bands (Vulkan, `heavyFxDrawnInBands`), and 1080p Camera Blur costs the same: 182.5 ms a frame whole, 181.5 ms in 6 bands (lavapipe). No tap cap: a 60 % blur is still 13 px across at a quarter-size preview of 4K, which needs all 96 taps to stay smooth. Left: whether the driver preempts between the draws, on a pre-Gen9 Intel or GCN1 card.**
- [x] 93. **Treat virtual GPUs like software in auto mode.** VMware SVGA3D, VBoxSVGA, virgl/Venus, Parallels, Apple Paravirtual and Hyper-V pass as real GPUs, compile the 800-1500 line shaders slowly and crash often. *Where: `src/gpuguard.cpp:141-144`, `src/interfacebackend.cpp:22`. Fix: one shared list in gpuguard that includes them (and `swrast`, which only one list has); `A1EDIT_GPU=on` still overrides.*

## H10. GPU memory (VRAM)

- [x] 94. **Share one VRAM budget across renderers.** 192 MB of uploads plus 256 MB of idle pool per instance, times 4 `ProgramView`s, the HDR window and the export device, overcommits 1 GB cards and VMs with 128-256 MB. *Where: `src/gpurenderer.h:121`, `src/gpurenderer.cpp:321`. Fix: a process-wide budget from the detected VRAM of the drawing adapter (#5).* **Done: all live renderers share a third of the drawing adapter's memory (`GpuRenderer::shareOf`). On a 1 GB card six renderers could keep 683 MB before (a ninth each); now at most 341 MB together, and one monitor alone may keep up to 341 MB. Floor per renderer unchanged (75 MB). Left: not watched on a real small card.**
- [ ] 95. **Round pool sizes up.** Buckets match exact sizes, and a Scale keyframe makes a new layer, blur scratch and RGBA16F target every frame: a `create()` on the render thread each time. *Where: `src/gpurenderer.cpp:143-176,485`. Fix: round to 64 px (or 1/8 octave) and draw into a sub-viewport.* **Not done. Sub-viewport drawing changes every UV in the shaders.**
- [x] 96. **Lower preview quality when VRAM is small.** *Fix: on ≤ 2 GB or iGPU, default working precision to 8-bit, cap preview at 1080p, and limit RGBA16F use to HDR timelines.* The monitor caps at 1080p. The default working precision is already 8-bit: a sequence's Max Bit Depth and Composite in Linear Color both default to off, and half-float targets are only made for those or for HDR.

## H11. Shader compile cost

- [x] 97. **Warm the transition pipeline only when the timeline has a transition.** It compiles at every monitor's second frame (14.5 s on NVIDIA Vulkan, 2.3 s on Metal per the code's own notes). The warm-up uses RGBA8, so HDR nests still compile at first use. *Where: `src/gpurenderer.cpp:1129-1144`. Fix: warm on demand, and include the RGBA16F pass format when `working > 0`.*
- [ ] 98. **Split `transition.frag` by family.** It pulls in the 966-line `transition_modern.glsl`. *Fix: `qt_add_shaders(... DEFINES)` variants per family.* **Not done.**
- [ ] 99. **Split the `fx.frag` uber-shader.** 810 lines covering composite, YUV, blur and grade; every draw pays the register cost of the biggest path, which lowers occupancy on Intel Gen7-9, Vega and old GL drivers. *Where: `src/shaders/fx.frag`, `src/gpurenderer.cpp:422`. Fix: composite-only, source/grade and blur variants.* **Not done.**
- [x] 100. **Add GLSL 300 es and 330 targets.** Targets are `"100 es,120,150"`; ES 3 contexts fall back to 100 es where `textureLod` and the non-constant loops in `rolled()` aren't allowed, so strict drivers (Mali, Adreno, PowerVR, Raspberry Pi) reject the pipeline. *Where: `CMakeLists.txt:187`, `src/sources.pri:68`. Fix: add `300 es,330`; route GL < 3 / ES2 to the CPU monitor explicitly.*
- [x] 101. **Fail loudly when fxc is missing in qmake builds.** `system($$QSB -c ...): next()` silently ships HLSL source that compiles "for minutes" at first draw. *Where: `src/sources.pri:77`. Fix: `warning()` or `error()`.*
- [x] 102. **Show "Preparing the GPU" during a first compile.** On a first start after an install or driver update the window looks frozen. *Fix: a spinner overlay while the pipeline cache is cold.*

## H12. The export GPU device

- [x] 103. **Give the export device a pipeline cache.** No `EnablePipelineCacheDataSave` or `setPipelineCacheData`, and a new device per export, so every export recompiles every pipeline and can trip the first-frame timeout. *Where: `src/exporter.cpp:1201-1212`. Fix: load and save `pipelineCacheData()` to its own file; keep the device between exports.*
- [x] 104. **Try OpenGL when Vulkan lands on lavapipe.** On Linux, GLES is tried only when Vulkan gives no QRhi at all; on crocus/i965, nouveau and r600 machines Vulkan is lavapipe, gets rejected, and the working GL is never tried. *Where: `src/exporter.cpp:1236-1243`. Fix: after the software rejection, reset `m_rhi` and retry `QRhi::OpenGLES2`; make the fallback surface on the GUI thread ahead of time (`:1372-1376`).*
- [x] 105. **Choose the high-performance adapter for export.** *Where: `src/exporter.cpp:1201,1205,1212`. Fix: DXGI `EnumAdapterByGpuPreference(HIGH_PERFORMANCE)` and pass its LUID through `QRhiD3D11NativeHandles`; on Vulkan prefer `DISCRETE_GPU`.*
- [x] 106. **Don't block GPU export after a single timeout.** One timeout (a laptop sleeping mid-export, a cold compile on an iGPU, antivirus) turns GPU export off for the version, while 20 s per frame is far past the 2 s TDR anyway. *Where: `src/exporter.cpp:1351-1353,1449`. Fix: block after 2-3; key on driver (#19); scale `kFrameMs` by pixel count.*
- [x] 107. **Keep frames in flight during export.** Begin, render, readback and `endOffscreenFrame` run one frame at a time, so decode and GPU never overlap. *Where: `src/exporter.cpp:1290-1297`. Fix: 2-3 slots with their own readbacks, or decode N+1 while N renders.* Decode N+1 while N renders: `OffscreenGpu::submit()` queues frame N on the GPU worker, the export thread makes frame N+1's layers, then `collect()` takes N. (QRhi's offscreen frames end synchronously, so several slots would need a second device.) On lavapipe the 480-frame 1080p export is byte-identical to before, and as fast (18.3 s both): the rasterizer and the decoder share the same cores. **Left: time it on a real GPU, where the overlap should save the shorter of decode and draw per frame.**
- [x] 108. **Parallelize the half-float to 16-bit conversion.** Single-threaded `std::lround(std::clamp(...))` over 33M samples per 4K frame, plus a CPU Y flip. *Where: `src/exporter.cpp:1305-1307,1316-1319`. Fix: F16C or `parallelFor`; flip in the projection.*

## H13. HDR output window

- [x] 109. **Respect gpuguard in the HDR window.** It creates its own D3D11, Metal or Vulkan device with no guard check, and `supported()` is true on every Windows and macOS machine, WARP and RDP included. On the VM case the guard exists for, opening HDR output crashes. *Where: `src/hdroutput.cpp:174-197,316-324`. Fix: refuse when `mode()==Off`, `interfacebackend::software()` or `blocked("ui")`; wrap init in `begin/end("hdr-output")`.*
- [x] 110. **Don't wait forever when closing it.** `BlockingQueuedConnection` and `m_thread->wait()` with no timeout freeze the GUI if the driver hangs. *Where: `src/hdroutput.cpp:83,238-245,294`. Fix: a timed wait; abandon the thread on timeout.*
- [x] 111. **Recover after device loss.** On `FrameOpDeviceLost` it returns and stays black. *Fix: `release()`, `m_tried = false`, re-init.*

## H14. Scopes and readbacks

- [x] 112. **Read scopes back less often on GL and D3D11.** Readback every 100 ms stalls the frame there (Vulkan and Metal defer it). *Where: `src/programview.cpp:154-156`. Fix: lower the rate, or skip during playback on those backends.*

## H15. AI on every GPU

- [x] 113. **Limit CUDA memory for AI.** The CUDA provider uses `device_id "0"` with no `gpu_mem_limit`, so on 2-4 GB cards the arena fights the renderer. *Where: `src/onnxrt.cpp:526-527`. Fix: set `gpu_mem_limit` from VRAM and pick the device matching the renderer.* The CUDA device is picked through the driver (`cuDeviceGetName`): the NVIDIA card that draws the interface, else the one with the most memory, and `gpu_mem_limit` comes from that card. **Left: never run on a machine with two NVIDIA cards.**
- [x] 114. **Add DirectML on Windows and CoreML on macOS.** AMD, Intel and Apple GPUs always run AI on the CPU today. *Where: `src/onnxrt.cpp`. Fix: append `DmlExecutionProvider` / `CoreMLExecutionProvider` when available, with the existing CPU fallback.* **Left: opt-in with `A1EDIT_AI_PROVIDER=coreml|dml`, never run; the Windows package still ships the runtime without DirectML.**

## H16. Low-end mode and good defaults

- [x] 115. **Run a short benchmark on first start.** *Fix: decode two seconds of a bundled 1080p H.264 and HEVC clip and render a few composites with PerfProbe; store a "machine class" (low, mid, high).* **Left: the class comes from threads, RAM and VRAM, not a timed benchmark.**
- [x] 116. **Set defaults from the machine class.** *Fix: low class gets playback at 1/4, waveforms on demand (#46), scopes paused during playback (#112), transitions warmed on demand (#97), and proxy suggestions on.* **Left: same as 115.**
- [x] 117. **Suggest proxies automatically.** *Fix: on import, when cores ≤ 4 or the iGPU can't decode the codec in hardware (#55), and the file is HEVC, AV1, 10-bit or above 1080p, offer "Create proxies" once per import.*
- [x] 118. **Use hardware decode and encode for proxies.** Proxies decode on the CPU and encode with libx264 using all cores; 4K HEVC 10-bit phone clips take hours on a 2-4 core laptop. *Where: `src/proxymanager.cpp:141-160`. Fix: `-hwaccel <preferred type>` (retry without), the probed `h264_*` hardware encoder with x264 as fallback.*
- [x] 119. **Same for ingest transcodes.** `libx264 -preset medium -crf 16`, no hardware, no thread cap. *Where: `src/ingest.cpp:69-71`. Fix: hardware first, then x264 `veryfast`.*
- [x] 120. **One "Low-end settings" switch.** *Fix: in Preferences > Graphics and the compatibility dialog (#9): applies #116, turns on draft scrubbing, lowers undo memory and cache budgets, and shows what it changed.*
- [x] 121. **Lower quality on battery.** *Fix: when a laptop is on battery, prefer the iGPU path and 1/2 playback; restore on AC.* **Left: half playback resolution on battery; no switch to the iGPU.**

## H17. Builds for older systems and other CPUs

- [ ] 122. **Build Linux packages against an older glibc.** The AppImage and .deb are built on ubuntu-24.04 (glibc 2.39) and won't start on Ubuntu 20.04/22.04 or Debian 11/12, common on old PCs. *Where: `.github/workflows/build.yml:39,42`. Fix: build on ubuntu-22.04 or an older container.* **Left: the first CI run, and a start on Ubuntu 22.04 and Debian 12. Both Linux jobs now build on ubuntu-22.04 (glibc 2.35) with BtbN's shared FFmpeg (it needs glibc 2.28) instead of Ubuntu's 4.4, and a CI step fails when any ELF file in the AppDir needs a newer glibc. Every file in `src/` passes `g++-11 -fsyntax-only` (22.04's compiler). ARM64 stays on ubuntu-24.04-arm: Qt's official ARM64 binaries need glibc 2.38 (`qmlimportscanner` failed on 22.04), so the ARM64 packages need 2.39 until Qt is built from source for it. BtbN's FFmpeg reaches libva, libdrm, libvulkan and libxcb through stubs that abort the process when one is missing (the first CI run died in `decodesTheRightFrameForwardAndBack`), so the AppImage bundles libva and the .deb depends on all of them; a desktop without libdrm would still abort.**
- [x] 123. **Check the macOS minimum of bundled libraries.** The target is 12.0, but FFmpeg dylibs are Homebrew bottles from macos-15 runners, so the Intel .dmg likely fails on Monterey and Ventura, the last macOS many 2015-2017 Macs get. *Where: `bin/package-macos.sh:33`, `.github/workflows/build.yml:49-53,74`. Fix: a CI step that fails when `otool -l` shows any `minos` above 12.0; build FFmpeg with `MACOSX_DEPLOYMENT_TARGET=12.0`.* **Left: the first CI run of `bin/build-ffmpeg` on both Macs, and ONNX Runtime: its official 1.22 dylib needs macOS 13.3, so the check stays a warning until that floor is chosen (an older ONNX Runtime, or 13.3).** First run, 2026-12-11 (master, Apple Silicon): 22 files needed a newer macOS than 12.0, every Homebrew FFmpeg file 15.0. Homebrew has built no Intel bottles since September 2026, so on macOS Intel `brew install ffmpeg` had 43 formulae to build from source and hit the step's 30-minute limit (it once ran 6 hours). Now the CI builds FFmpeg 8.1 with x264, x265 (8 and 10 bit), LAME, Opus, SVT-AV1, OpenJPEG and dav1d from pinned, checksummed sources with `MACOSX_DEPLOYMENT_TARGET=12.0` (`bin/build-ffmpeg`, cached by the script's hash), and the icon is a committed `src/icon.icns` (`bin/make-icns`) instead of rsvg-convert. The script builds and encodes 10-bit HEVC on Linux in 4 min 51 s on 14 cores.
- [ ] 124. **Ship a Windows ARM64 build.** There is none, and ONNX Runtime is x64 only, so Snapdragon laptops run under emulation and Windows 10 on ARM can't run it at all. *Where: `.github/workflows/build.yml:45-47`, `bin/package-windows.ps1:57`. Fix: a `windows-11-arm` job with Qt `win64_msvc2022_arm64` and `onnxruntime-win-arm64`.* **Left: a `Windows ARM64` job on `windows-11-arm` (Qt `win64_msvc2022_arm64`, BtbN `winarm64` FFmpeg, MSVC arm64) and `package-windows.ps1` picking the ARM64 ONNX Runtime (hash as in `makeRuntime()`), zip and installer by the machine's architecture are in; the first CI run of it, a try on a Snapdragon laptop, and the README/website download lists once it builds.**
- [x] 125. **Flush denormals on MSVC ARM64 too.** The check uses `__aarch64__`, which MSVC doesn't define. *Where: `src/audiodsp.h:249,266`. Fix: `|| defined(_M_ARM64)` with `_ReadStatusReg/_WriteStatusReg(ARM64_FPCR)`.*

## H18. Testing across vendors

- [x] 126. **Keep a hardware test matrix.** *Fix: a `docs/hardware-matrix.md` listing each machine tried (CPU, GPU, driver, OS, RAM, disk), the renderer chosen, decode and encode paths, first-frame time, and pass or fail for: start, open a 4K HEVC project, play, scrub, export H.264 GPU, export 10-bit HEVC. Minimum rows: NVIDIA Maxwell and RTX, Radeon RX 500 and RX 6000, Ryzen 5700G, Intel HD 4000, Intel UHD 620, Intel Arc, M1, Intel Mac with Iris, Linux Mesa radeonsi / iris / nouveau, a VirtualBox VM, a 4 GB Celeron with a hard disk.* **Left: two rows (the RTX desktop and a KVM VM with no GPU); every other machine is still to try.**
- [x] 127. **Simulate failures in tests.** *Fix: env switches that make device creation hang, `create()` fail, the texture limit 4096, RG8 unsupported and hardware decode error out, so #17, #59, #81-#87 and #104 have regression tests on CI's software renderers.*
- [x] 128. **Collect a support bundle.** *Fix: Help > Save System Report writes the adapter list (#6), gpuguard state, the current and previous log, and encoder probe results to one zip that users can attach to an issue.* A `.zip` name (the default) writes one file per part (`system-report.txt`, `gpuguard-state.json`, the encoder trials, both logs), made with Qt's `QZipWriter`; a `.txt` name keeps the single text file. Unit test `systemReportBundle`.
