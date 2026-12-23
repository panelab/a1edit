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
| Inter 4.1 | Interface font (`src/fonts`), SIL Open Font License 1.1. | https://github.com/rsms/inter |
| Source Sans 3 | Interface font (`src/fonts`), SIL Open Font License 1.1. | https://github.com/adobe-fonts/source-sans |
| Open Sans | Interface font (`src/fonts`), SIL Open Font License 1.1. | https://github.com/googlefonts/opensans |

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

## Interface fonts

Copyright (c) 2016 The Inter Project Authors (https://github.com/rsms/inter)

Copyright 2010-2024 Adobe (http://www.adobe.com/), with Reserved Font Name
'Source'. All Rights Reserved. Source is a trademark of Adobe in the United
States and/or other countries.

Copyright 2020 The Open Sans Project Authors (https://github.com/googlefonts/opensans)

Each is licensed under the SIL Open Font License, Version 1.1:

```
-----------------------------------------------------------
SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007
-----------------------------------------------------------

PREAMBLE
The goals of the Open Font License (OFL) are to stimulate worldwide
development of collaborative font projects, to support the font
creation efforts of academic and linguistic communities, and to
provide a free and open framework in which fonts may be shared and
improved in partnership with others.

The OFL allows the licensed fonts to be used, studied, modified and
redistributed freely as long as they are not sold by themselves. The
fonts, including any derivative works, can be bundled, embedded,
redistributed and/or sold with any software provided that any reserved
names are not used by derivative works. The fonts and derivatives,
however, cannot be released under any other type of license. The
requirement for fonts to remain under this license does not apply to
any document created using the fonts or their derivatives.

DEFINITIONS
"Font Software" refers to the set of files released by the Copyright
Holder(s) under this license and clearly marked as such. This may
include source files, build scripts and documentation.

"Reserved Font Name" refers to any names specified as such after the
copyright statement(s).

"Original Version" refers to the collection of Font Software
components as distributed by the Copyright Holder(s).

"Modified Version" refers to any derivative made by adding to,
deleting, or substituting -- in part or in whole -- any of the
components of the Original Version, by changing formats or by porting
the Font Software to a new environment.

"Author" refers to any designer, engineer, programmer, technical
writer or other person who contributed to the Font Software.

PERMISSION & CONDITIONS
Permission is hereby granted, free of charge, to any person obtaining
a copy of the Font Software, to use, study, copy, merge, embed,
modify, redistribute, and sell modified and unmodified copies of the
Font Software, subject to the following conditions:

1) Neither the Font Software nor any of its individual components, in
Original or Modified Versions, may be sold by itself.

2) Original or Modified Versions of the Font Software may be bundled,
redistributed and/or sold with any software, provided that each copy
contains the above copyright notice and this license. These can be
included either as stand-alone text files, human-readable headers or
in the appropriate machine-readable metadata fields within text or
binary files as long as those fields can be easily viewed by the user.

3) No Modified Version of the Font Software may use the Reserved Font
Name(s) unless explicit written permission is granted by the
corresponding Copyright Holder. This restriction only applies to the
primary font name as presented to the users.

4) The name(s) of the Copyright Holder(s) or the Author(s) of the Font
Software shall not be used to promote, endorse or advertise any
Modified Version, except to acknowledge the contribution(s) of the
Copyright Holder(s) and the Author(s) or with their explicit written
permission.

5) The Font Software, modified or unmodified, in part or in whole,
must be distributed entirely under this license, and must not be
distributed under any other license. The requirement for fonts to
remain under this license does not apply to any document created using
the Font Software.

TERMINATION
This license becomes null and void if any of the above conditions are
not met.

DISCLAIMER
THE FONT SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT
OF COPYRIGHT, PATENT, TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL THE
COPYRIGHT HOLDER BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
INCLUDING ANY GENERAL, SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL
DAMAGES, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF THE USE OR INABILITY TO USE THE FONT SOFTWARE OR FROM
OTHER DEALINGS IN THE FONT SOFTWARE.
```
