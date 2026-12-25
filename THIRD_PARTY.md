# Third-party software

Fetched dependencies are pinned by version and SHA-256 in `cmake/Dependencies.cmake`; Qt is installed on the
build machine, at least 6.8. Licenses were read from the source or headers of the version listed.

Each package has the license texts in a folder `licenses`: in `Editions.app/Contents/Resources` on macOS, beside
the program on Windows, in `/usr/lib/editions` on Linux. Those of fetched libraries go in by themselves.

| Name | Version | License | Used for | Shipped in the app |
|---|---|---|---|---|
| [Catch2](https://github.com/catchorg/Catch2) | 3.16.1 | BSL-1.0 (`LICENSE.txt`) | Tests only | No |
| [utf8proc](https://github.com/JuliaStrings/utf8proc) | 2.12.0 | MIT, and Unicode data license for its tables (`LICENSE.md`) | Grapheme boundaries and character categories in core | Yes, linked statically |
| [pugixml](https://github.com/zeux/pugixml) | 1.16 | MIT (`LICENSE.md`) | XML of `.docx` files | Yes, linked statically |
| [miniz](https://github.com/richgel999/miniz) | 3.1.2 | MIT (`LICENSE`) | ZIP directory, deflate and CRC-32 of `.docx` files | Yes, linked statically |
| [md4c](https://github.com/mity/md4c) | 0.6.0 | MIT (`LICENSE.md`) | Reading Markdown | Yes, linked statically |
| [Unicode `GraphemeBreakTest.txt`](https://www.unicode.org/Public/18.0.0/ucd/auxiliary/GraphemeBreakTest.txt) | 18.0.0 | Unicode License V3 (`tests/fixtures/unicode/LICENSE.txt`) | Tests only, committed in the repository | No |
| [Qt](https://www.qt.io) (Core, D-Bus, Gui, Print Support, Widgets, their plugins; on Linux also XcbQpa and WaylandClient) | 6.12.1 | LGPL-3.0-only option, dynamically linked | User interface | Yes |
| [ICU](https://icu.unicode.org), as Qt's own installer brings it | 73.2 | Unicode license (`icu4c/LICENSE`) | Qt on Linux | On Linux only |
| [Microsoft Visual C++ runtime](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution) (`msvcp140*.dll`, `vcruntime140*.dll`, `concrt140.dll`) | of the runner | Microsoft Software License Terms of Visual Studio, "Distributable Code" | What its compiler needs, also for Qt | On Windows only |
| [Qt](https://www.qt.io) (Test) | 6.12.1 | LGPL-3.0-only option | Tests only | No |

utf8proc is MIT "expat" (2009-2021, Steven G. Johnson and others, Public Software Group). Its
`utf8proc_data.c` is derived from Unicode data files, whose license asks that the copyright and permission
notices appear with copies and in the documentation: a released app must carry utf8proc's `LICENSE.md`.

pugixml (2006-2026, Arseny Kapoulkine) and miniz (2010-2014, Rich Geldreich and Tenacious Software LLC; 2013-2014,
RAD Game Tools and Valve Software) ask that their copyright and permission notice appear in all copies: a released
app must carry both files. So does md4c (2016-2026, Martin Mitáš): its `LICENSE.md`.

Qt contains parts of others. Their notices, and the one that the LGPL asks for, are in `packaging/licenses/Qt.txt`,
which `packaging/qt_licenses.py` writes from the source of Qt; run it for each new version. None is GPL-only.

The Microsoft files are not open source. The terms of Visual Studio let whoever has a license for it, also the free
Community edition, pass on the files of its folder `VC\Redist` unchanged with a program.

The Catch2 source archive also holds a GPL-3.0 documentation script, `tools/scripts/updateDocumentToC.py`.
It is not built, run, linked or shipped by this project.

## Test fonts

Committed unchanged in `tests/fixtures/fonts` (2 MB) and used by tests only; not shipped in the app. All are under the
SIL Open Font License 1.1, stated in each font's own name table and in the license file beside it, both read on
2026-12-22. No reserved font names are declared. Do not subset, convert or rename them.

| File | Version | Copyright | Source | SHA-256 |
|---|---|---|---|---|
| `NotoSans-Regular.ttf` | 2.015 | 2022 The Noto Project Authors | N `fonts/NotoSans/unhinted/ttf` | `f3961a9cde016d41a4879aecda1474d3a36d6bf54fa0e4643de029cc2248b0e8` |
| `NotoSans-Italic.ttf` | 2.015 | 2022 The Noto Project Authors | N `fonts/NotoSans/unhinted/ttf` | `678288f868807d4d64a6f3b51466871d117d915780381ce9d0ed4b3bcbd06d37` |
| `NotoSerif-Regular.ttf` | 2.015 | 2022 The Noto Project Authors | N `fonts/NotoSerif/unhinted/ttf` | `a15cfbbc1539d707115111d672d590a3d70d4f74b4c0a315956da20ae19a14e1` |
| `NotoSansArabic-Regular.ttf` | 2.013 | 2022 The Noto Project Authors | N `fonts/NotoSansArabic/unhinted/ttf` | `bd86ca02f087d7f3c3788ba458fb6b73744c7639ed276b8d870dba6def6c40d0` |
| `NotoSansHebrew-Regular.ttf` | 3.001 | 2024 The Noto Project Authors | N `fonts/NotoSansHebrew/unhinted/ttf` | `04272f5600d0ec816d31d0df73b23aa8d3501ea359ebe820da31c11ffcf00853` |
| `NotoSansHebrew-Bold.ttf` | 3.001 | 2024 The Noto Project Authors | N `fonts/NotoSansHebrew/unhinted/ttf` | `dfdb3056de1f4542b888c77a1a8a750548a802e271479f56e52152423b64dde8` |
| `NotoEmoji-Regular.ttf` | 1.05 | 2013 Google Inc. | E `fonts` | `415dc6290378574135b64c808dc640c1df7531973290c4970c51fdeb849cb0c5` |

- **N** is [notofonts/notofonts.github.io](https://github.com/notofonts/notofonts.github.io), commit
  `fbe71b8489db71939ab646f91dd3fb6e8d9cdc82`. The Apache license at its root covers its scripts, not the fonts.
- **E** is [googlefonts/noto-emoji](https://github.com/googlefonts/noto-emoji), commit
  `2f1ffdd6fbbd05d6f382138a3d3adcd89c5ce800`, with `fonts/LICENSE`. It is the last static black-and-white version;
  the current one is a variable font of 2 MB.
- The other license files are `OFL.txt` of the repositories that build the fonts:
  [latin-greek-cyrillic](https://github.com/notofonts/latin-greek-cyrillic) `4bc63d7ebca1faed49c6c685f380ba0abc2c1941`,
  [arabic](https://github.com/notofonts/arabic) `9f61dc070738ed72b3c16c3fc2018d1fdeb1b891` and
  [hebrew](https://github.com/notofonts/hebrew) `d2ce986faa9c149e8961c7bceddb8e376760541a`.

## Used by CI only

Nothing here is linked into or shipped with the app. Actions are pinned by commit in `.github`; the Python packages
in `.github/lint-requirements.txt` and `.github/qt-requirements.txt` are pinned with SHA-256.

| Name | Version | License |
|---|---|---|
| [actions/checkout](https://github.com/actions/checkout) | 7.0.1 | MIT |
| [actions/cache](https://github.com/actions/cache) | 6.1.0 | MIT |
| [actions/setup-python](https://github.com/actions/setup-python) | 7.1.0 | MIT |
| [actions/upload-artifact](https://github.com/actions/upload-artifact) | 7.0.2 | MIT |
| [ilammy/msvc-dev-cmd](https://github.com/ilammy/msvc-dev-cmd) | 1.13.0 | MIT |
| [aqtinstall](https://github.com/miurahr/aqtinstall) | commit 4c759852 | MIT |
| What aqtinstall needs, in `.github/qt-requirements.txt` | see there | MIT, BSD, Apache-2.0, PSF, MPL-2.0; py7zr and four parts of it LGPL-2.1-or-later |
| Ubuntu 24.04 as a Docker image, to try the package | digest 541f4bc6 | various |
| [clang-format, clang-tidy](https://pypi.org/project/clang-tidy/) wheels | 23.1.8 | Apache-2.0 |

## Used to make packages

| Tool | Version | License | What of it is in the package |
|---|---|---|---|
| CPack of [CMake](https://cmake.org) | 3.31 (runner) | BSD-3-Clause | Nothing of its code |
| `macdeployqt`, `windeployqt` of Qt | 6.12.1 | GPL-3.0-only with Qt-GPL-exception-1.0 | Nothing |
| `hdiutil`, `codesign` | of macOS | Apple | Nothing |
| [Inno Setup](https://jrsoftware.org/isinfo.php) | 6.7 (runner) | Inno Setup License | The program that installs, and the one that uninstalls. The license allows it for any purpose; its notices in them stay |
| `dpkg-deb`, `dpkg-shlibdeps` | of Ubuntu 24.04 | GPL-2.0-or-later | Nothing |

An AppImage would begin with the program of [type2-runtime](https://github.com/AppImage/type2-runtime), which has
libfuse (LGPL-2.1) linked in statically and changed. We would then owe its source and a way to link it anew.
