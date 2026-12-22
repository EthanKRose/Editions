# Third-party software

Fetched dependencies are pinned by version and SHA-256 in `cmake/Dependencies.cmake`; Qt is installed on the
build machine, at least 6.8. Licenses were read from the source or headers of the version listed.

| Name | Version | License | Used for | Shipped in the app |
|---|---|---|---|---|
| [Catch2](https://github.com/catchorg/Catch2) | 3.16.1 | BSL-1.0 (`LICENSE.txt`) | Tests only | No |
| [Qt](https://www.qt.io) (Core, Gui, Widgets) | 6.12.1 | LGPL-3.0-only option, dynamically linked | User interface | Yes |
| [Qt](https://www.qt.io) (Test) | 6.12.1 | LGPL-3.0-only option | Tests only | No |

The Catch2 source archive also holds a GPL-3.0 documentation script, `tools/scripts/updateDocumentToC.py`.
It is not built, run, linked or shipped by this project.

## Used by CI only

Nothing here is linked into or shipped with the app. Actions are pinned by commit in `.github/workflows/ci.yml`;
the Python packages in `.github/lint-requirements.txt` are pinned with SHA-256.

| Name | Version | License |
|---|---|---|
| [actions/checkout](https://github.com/actions/checkout) | 7.0.1 | MIT |
| [jurplel/install-qt-action](https://github.com/jurplel/install-qt-action) | 4.5.0 | MIT |
| [actions/setup-python](https://github.com/actions/setup-python), run by install-qt-action | 6.3.0 | MIT |
| [ilammy/msvc-dev-cmd](https://github.com/ilammy/msvc-dev-cmd) | 1.13.0 | MIT |
| [aqtinstall](https://github.com/miurahr/aqtinstall), run by install-qt-action | commit 4c759852 | MIT |
| [clang-format, clang-tidy](https://pypi.org/project/clang-tidy/) wheels | 23.1.8 | Apache-2.0 |
