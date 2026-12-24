# Editions

[![CI](https://github.com/EthanKRose/Editions/actions/workflows/ci.yml/badge.svg)](https://github.com/EthanKRose/Editions/actions/workflows/ci.yml)

A cross-platform desktop word processor in C++20 and Qt 6 Widgets, with its own document engine.
`.docx` is meant to be its primary format.

## Status

Early development. You can write on real pages with fonts, colours, styles, lists, borders, pictures, tables,
headers, footers, page numbers and page setup, find and replace text, copy, paste, undo and zoom. **It cannot open or save documents yet:** what you write is lost when you quit.

The design is in [docs/SPEC.md](docs/SPEC.md) and the milestones are in [docs/PLAN.md](docs/PLAN.md).

## Build

You need CMake 3.28 or later, Ninja, a C++20 compiler and Qt 6.8 or later (CI uses 6.12.1). The first
configure downloads utf8proc, and Catch2 for the tests.

Each command below configures, builds and tests. Use `release` instead of `debug` for an optimised build.
On macOS and Linux, the `asan` preset builds with AddressSanitizer and UndefinedBehaviorSanitizer.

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
