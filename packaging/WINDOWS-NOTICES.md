# Third-party notices

The application code is licensed under LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0. See LICENSE and the corresponding source archive distributed with this release. Each component below retains its own license. Windows releases carry license texts in the licenses directory. The base build script does not collect external programs. The Windows shortcut release adds Tesseract and simplified Chinese and English data under `Tools/OCR`. The distribution includes each package's notices and links to corresponding sources in `Tools/OCR/SOURCES.md`. The standalone ffmpeg.exe command and translateLocally are separate optional tools.

The optional translation archive includes Node.js, the BrowserMT C++ engine compiled to WebAssembly, and Mozilla model files. See `Tools/Translate/NOTICE.txt`, the licenses in that directory, and the adapter source in `packaging/translation/bridge.cjs`. The optional formula archive uses ONNX Runtime with RapidLaTeXOCR models. See `licenses/AstraShot-Formula/SOURCES.md` in that archive and `formula/main.cpp` in this repository. Third-party files keep their own licenses. The applications communicate with these command-line tools through standard input and output.

## QR recognition

The QR decoder links [ZXing-C++ 3.2.2](https://github.com/zxing-cpp/zxing-cpp/tree/v3.2.2) statically, with the reader for QR codes enabled. The distribution includes the upstream license and component notices in `licenses/ZXing-LICENSE.txt`.

## Desktop runtime

The Windows build dynamically links Qt 6.9.2, copyright The Qt Company Ltd. and other contributors, under LGPL 3.0. The included LGPL 3.0 and GPL 3.0 texts describe your rights. You can replace the DLLs and plugins with ABI-compatible versions. The project can be rebuilt from the source tag with an alternative Qt installation. Debugging those changes through reverse engineering is permitted.

Obtain matching Qt sources without charge from the [Qt 6.9.2 archive](https://download.qt.io/archive/qt/6.9/6.9.2/submodules/). The release uses qtbase, qtsvg, qtimageformats, qtmultimedia and qttranslations. The official Qt MinGW packages supply the unmodified shared libraries. Attribution for bundled components is in licenses/Qt-attributions.txt. This software is based in part on the work of the Independent JPEG Group.

The Windows runtime includes GCC 16.2.0 libstdc++ and libgcc under GPL 3.0 with the GCC Runtime Library Exception and the MinGW-w64 14.0.0 winpthreads runtime. See [GCC sources](https://gcc.gnu.org/releases.html), [MinGW-w64 sources](https://www.mingw-w64.org/) and [WinLibs](https://winlibs.com/).

## Multimedia playback

Qt Multimedia uses the dynamically linked FFmpeg 7.1.1 libraries shipped by Qt. The libraries are unmodified and report LGPL version 2.1 or later. See [FFmpeg 7.1.1 sources](https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz) and the license texts under licenses. FFmpeg is copyright the FFmpeg developers. The Qt build uses the shared libraries avcodec, avformat, avutil, swresample and swscale. Its configuration is recorded by avutil_configuration() in avutil-59.dll. The separate ffmpeg executable is required for recording or rendering a new movie.
