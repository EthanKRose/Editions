# Third-party software

Every dependency is pinned by version and SHA-256 in `cmake/Dependencies.cmake`. Licenses were read from the
fetched source of that version.

| Name | Version | License | Used for | Shipped in the app |
|---|---|---|---|---|
| [Catch2](https://github.com/catchorg/Catch2) | 3.16.1 | BSL-1.0 (`LICENSE.txt`) | Tests only | No |

The Catch2 source archive also holds a GPL-3.0 documentation script, `tools/scripts/updateDocumentToC.py`.
It is not built, run, linked or shipped by this project.
