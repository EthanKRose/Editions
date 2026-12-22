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
