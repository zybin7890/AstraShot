# Third-party notices

The application code is licensed under LicenseRef-MIT-NC-No-Rust. Each component below retains its own license. Windows releases carry license texts in the licenses directory. The optional external programs FFmpeg, Tesseract and translateLocally are not included.

## Desktop runtime

The Windows build dynamically links Qt 6.9.2, copyright The Qt Company Ltd. and other contributors, under LGPL 3.0. The included LGPL 3.0 and GPL 3.0 texts describe your rights. You can replace the DLLs and plugins with ABI-compatible versions. The project can be rebuilt from the source tag with an alternative Qt installation. Debugging those changes through reverse engineering is permitted.

Obtain matching Qt sources without charge from the [Qt 6.9.2 archive](https://download.qt.io/archive/qt/6.9/6.9.2/submodules/). The release uses qtbase, qtsvg, qtimageformats and qttranslations. The official Qt MinGW packages supply the unmodified shared libraries. Attribution for bundled components is in licenses/Qt-attributions.txt. This software is based in part on the work of the Independent JPEG Group.

The Windows runtime includes GCC 16.2.0 libstdc++ and libgcc under GPL 3.0 with the GCC Runtime Library Exception and the MinGW-w64 14.0.0 winpthreads runtime. See [GCC sources](https://gcc.gnu.org/releases.html), [MinGW-w64 sources](https://www.mingw-w64.org/) and [WinLibs](https://winlibs.com/).
