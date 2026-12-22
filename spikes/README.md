# Throwaway experiments

Not production code, never merged into `src/`. Run on 2026-12-21, Apple M3 Pro, Qt 6.12.1.

## shaping

`cmake -G Ninja -S spikes/shaping -B build/spike-shaping -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/opt/homebrew && cmake --build build/spike-shaping && build/spike-shaping/shaping`

All checks pass. Our own line breaking over a Qt-free interface; carets and hit-testing correct through emoji, Hebrew and Arabic; 0 of 500,000 pixels differ from Qt's own drawing; shaping on a worker thread gives identical output. `result.png` shows the render, with a caret in the Hebrew.

| Paragraph being typed in | p50 | p95 |
|---|---|---|
| 400 characters | 2.7 ms | 3.3 ms |
| 2,000 characters | 4.9 ms | 5.3 ms |
| 10,000 characters | 21.1 ms | 21.3 ms |

Measured from key event to the end of `paintEvent` for one 700 x 900 page. It excludes the window compositor, pagination, undo and the rest of a real document. The traps found are in `docs/SPEC.md` 7.2.

## docx-preserve

`cmake -G Ninja -S spikes/docx-preserve -B build/spike-docx && cmake --build build/spike-docx && python3 -I spikes/docx-preserve/check.py build/spike-docx/docx_edit build/spike-docx/out`

All checks pass. Paragraphs and runs are rebuilt from a small model, with unknown content held as opaque nodes. After changing one word, that word is the only difference in canonical XML, and every other part is byte-identical. The fixture has equations, content controls, tracked changes, fields, VML, unknown namespaces and an unknown binary part. LibreOffice 26.8 reads both files as the same text apart from the word (`lo.sh`, ODT output). Not tested: real Word, and edits next to or across opaque content.
