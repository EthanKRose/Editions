# Editions

[![CI](https://github.com/EthanKRose/Editions/actions/workflows/ci.yml/badge.svg)](https://github.com/EthanKRose/Editions/actions/workflows/ci.yml)

A cross-platform desktop word processor in C++20 and Qt 6 Widgets, with its own document engine.
`.docx` is meant to be its primary format.

## Status

Early development. You can write on real pages with fonts, colours, styles, lists, borders, pictures, tables,
headers, footers, page numbers and page setup, find and replace text, copy, paste, undo and zoom. It opens
and saves `.docx`, RTF, Markdown and plain text, exports PDF, prints, and brings back your text after a crash.

Its files are not yet tested with Word itself, so keep a copy of what matters. What it does with each part of a
`.docx` file, and what is lost, is in [docs/DOCX_SUPPORT.md](docs/DOCX_SUPPORT.md).

The design is in [docs/SPEC.md](docs/SPEC.md) and the milestones are in [docs/PLAN.md](docs/PLAN.md).

## Install

There is no release yet. Each [run of the checks](https://github.com/EthanKRose/Editions/actions/workflows/ci.yml)
that has passed holds the packages at the bottom of its page, for two weeks; to download them, sign in to GitHub.
Unpack the ZIP file first.

The packages are not signed, because the certificates cost money. So your system cannot tell who made them, and warns
you. Go on only if you have the file from this page.

| System | Install | What it will say, and what to do |
|---|---|---|
| macOS 14.4 or later, Apple silicon | Open the `.dmg` file and drag Editions to Applications | "Editions" Not Opened, as Apple could not verify it. Click Done, open System Settings, Privacy & Security, scroll down and click Open Anyway. Only the first time |
| Windows 10 or 11, 64 bits | Open the `.exe` file. It installs for you alone and needs no administrator | "Windows protected your PC". Click More info, then Run anyway. If Smart App Control is on, Windows 11 blocks the file and offers no way around |
| Ubuntu 24.04 or later, Debian 13 or later, 64 bits (x86) | `sudo apt install ./Editions-*.deb` in the folder of the file | Nothing in the terminal; a software center may call it potentially unsafe |

Editions then appears in "Open with" for Word documents. Word, or what you had before, stays the program for a double
click. Editions does not open files with macros (`.docm`, `.dotm`).

On other systems, build it as below. Each package holds the licenses of all that is in it.

## Build

You need CMake 3.28 or later, Ninja, a C++20 compiler and Qt 6.8 or later (CI uses 6.12.1). The first
configure downloads utf8proc, pugixml, miniz and md4c, and Catch2 for the tests.

Each command below configures, builds and tests. Use `release` instead of `debug` for an optimised build.
On macOS and Linux, the `asan` preset builds with AddressSanitizer and UndefinedBehaviorSanitizer.
`cmake --workflow --preset package` makes the package for your own system in `build/package`.

### macOS

Needs the Xcode command line tools and [Homebrew](https://brew.sh).

```sh
brew install cmake ninja qtbase
cmake --workflow --preset debug
open build/debug/Editions.app
```

### Windows

Needs Visual Studio with the C++ workload, Ninja, and Qt's `msvc2022_64` build from the
[Qt installer](https://www.qt.io/download-qt-installer-oss). In an **x64 Native Tools Command Prompt**,
with the path changed to where Qt is installed:

```bat
set CMAKE_PREFIX_PATH=C:\Qt\6.12.1\msvc2022_64
set PATH=%CMAKE_PREFIX_PATH%\bin;%PATH%
cmake --workflow --preset debug
build\debug\editions.exe
```

### Linux

Needs GCC or Clang, and Qt 6.8 or later from your distribution or the
[Qt installer](https://www.qt.io/download-qt-installer-oss). Ubuntu 24.04's own Qt is too old. On Ubuntu,
with Qt from the installer:

```sh
sudo apt install build-essential cmake ninja-build libgl1-mesa-dev libegl1 libfontconfig1 \
    libxkbcommon-x11-0 libxcb-cursor0 libxcb-icccm4 libxcb-keysyms1 libxcb-shape0
export CMAKE_PREFIX_PATH="$HOME/Qt/6.12.1/gcc_64"
cmake --workflow --preset debug
build/debug/editions
```

## License

Editions is [MIT licensed](LICENSE). Qt is used under the LGPLv3 and linked dynamically. Other third-party
software is listed in [THIRD_PARTY.md](THIRD_PARTY.md).
