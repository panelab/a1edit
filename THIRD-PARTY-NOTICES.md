# Third-party notices

Original A1Edit source is available under MIT or GPL-3.0-only at your
choice. See LICENSE, licenses/MIT.txt and licenses/GPL-3.txt.
The combined application linked with GPL-enabled FFmpeg is distributed
under GNU GPL version 3. See licenses/GPL-3.txt. There is no warranty
to the extent permitted by law. Individual components retain their terms.

## Desktop components

| Component | Distribution details | Upstream |
| --- | --- | --- |
| FFmpeg | GPL-enabled shared libraries, ffmpeg and ffprobe. See the build configuration for each platform. | https://ffmpeg.org/legal.html |
| x264 and x265 | GPL codec libraries included in the FFmpeg configuration | https://www.videolan.org/developers/x264.html and https://www.videolan.org/developers/x265.html |
| Qt 6 | Core, GUI, Quick, QML, Quick Controls, Multimedia, Network, Concurrent and platform plugins. Open-source terms vary by module, including LGPLv3 and GPLv3. | https://www.qt.io/licensing/ |
| ONNX Runtime | MIT. See the runtime license and third-party notices in the package. | https://github.com/microsoft/onnxruntime |
| Sparkle | macOS updater, MIT. See the Sparkle license in Resources. | https://github.com/sparkle-project/Sparkle |
| WinSparkle | Windows updater. See WINSPARKLE-LICENSE.txt for LGPL terms and the linking exception. | https://github.com/vslavik/winsparkle |

Optional AI models and externally sourced media have separate licenses.
Check the individual model or media item before using or sharing it.

## Source and build information

Find the tag matching your version at https://github.com/panelab/a1edit/releases.
Build and packaging scripts are in bin/ and .github/workflows/build.yml.
The A1Edit source archive covers this repository. The macOS FFmpeg source
archive covers the codec build inputs. Neither alone contains all third-party
sources for every platform. Report missing materials with the version and
platform at https://github.com/panelab/a1edit/issues/new.

## Omacut and Monologue

The theme watching (`src/theme.cpp`), the translator and the portal file
picker (`src/portalfilepicker.*`) follow Omacut and Monologue.

MIT License

Copyright (c) David Heinemeier Hansson

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## Steinberg VST 3 plug-in interfaces

The interface headers in `src/pluginterfaces` come from
[Steinberg vst3_pluginterfaces](https://github.com/steinbergmedia/vst3_pluginterfaces/tree/4f547e8e102b47de4a8b8aaf343c73b700786372).
Copyright © 2026 Steinberg Media Technologies GmbH.
See [the MIT license](src/pluginterfaces/LICENSE.txt).
