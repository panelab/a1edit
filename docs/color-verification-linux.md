# Color management verification on Linux

Tested commit `2fb1c7bfd8599cb72ff68b538c4ab64d8d25fddc` on Linux x86-64, Qt 6.9.3 Release, Xvfb and the software interface renderer. The focused suite passed with no skips.

| Coverage | Observed |
| --- | --- |
| Nine focused Qt cases | All passed. Setup and cleanup are excluded from the count. |
| Four UI scripts | 41 checks passed across color-aware-effects, color-management, sequence-color-overrides and sequence-settings. |
| ACEScct | A three-channel linear-light sample returned within 0.01 nit after encoding and decoding. The UI selected ACEScct with Rec. 709 default delivery. |
| Graphics and looks | In PQ, HLG and ACEScct, compensated white returned at least 253/255. A constant red look produced red above 230 and green and blue below 20. |
| 16-bit PNG | The decoded signal matched every red and alpha sample in a 512-step ramp with adjacent values one code apart. |
| HDR export | Specular +100 and −100 yielded highlight values 0.8119 and 0.6937 while the white reference stayed at 0.5788. |
| Additional regression run | Eleven alpha, HDR overlay, scopes and Lumetri tests passed. |

Reproduce the focused run from a Release build with `xvfb-run -a -s '-screen 0 1920x1200x24' bin/verify-color build-cmake`. The runner writes per-case logs and results.json to a new temporary directory.

The experimental scope matters. The PNG assertion measures decoder output. SDR previews and some effects can still use 8-bit buffers. The GPU upload uses half floats on capable devices. The look conversion assumes a display-referred Rec. 709 look. ACEScct uses AP1 with the configured graphics white as the reference and the application's tone curves. This run did not establish equivalence to an ACES reference rendering transform, physical EDR brightness, or Metal rendering.
