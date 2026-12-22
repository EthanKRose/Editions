# Editions

A cross-platform desktop word processor in C++20 and Qt 6 Widgets, with its own document engine. `.docx` is the primary format. Owner and only commit author: Ethan Rose.

**Session start:** read this file and `docs/PROGRESS.md`, check `git status` and the last commit, run the build and tests, then continue from the recorded next action. Do not re-read the whole repository.

## Where things are

| File | Holds |
|---|---|
| `docs/PROGRESS.md` | Current milestone and task, last verified commit, next action, known problems |
| `.claude/BRIEF.local.md` | The full build brief from Ethan (local, not in git). The authority when documents disagree |
| `docs/SPEC.md` | The design. Interfaces agreed here before two agents build on them |
| `docs/PLAN.md`, `docs/plans/M<n>.md` | Milestones with exit criteria; detailed tasks for each milestone |
| `docs/DECISIONS.md` | Every decision and its reason |
| `docs/ROADMAP.md` | Deferred work. Build nothing for it |
| `docs/MANUAL_CHECKS.md` | Things only Ethan can check |
| `docs/DOCX_SUPPORT.md` | What `.docx` support really covers (from M4) |

## Build and test

```sh
cmake --workflow --preset debug      # configure, build, test. Also: release, asan
cmake --build --preset debug         # build only
ctest --preset debug -R '^ui'        # one group of tests
cmake --build --preset debug --target format-check tidy
open build/debug/Editions.app
```

- All of these must pass before a commit. CI runs debug and release on macOS, Windows and Linux, and asan, format-check and tidy on Linux only: `gh run list --branch <branch>`.
- New library: `de_add_library` in `cmake/AddLibrary.cmake`. Include rules per directory: `cmake/CheckIncludes.cmake`.
- Qt 6 comes from Homebrew (`qtbase`, `qtsvg`) under `/opt/homebrew`.
- `clang-format` and `clang-tidy` are at `/opt/homebrew/opt/llvm/bin/`, not on `PATH`. The compiler is Apple clang.
- Show only errors and failures from builds and tests, never full logs.

## Architecture rules

```
src/core/     Model, styles, commands, undo, anchors, revisions. No Qt.
src/layout/   Line breaking, pagination, tables, floats, columns, footnotes. No Qt; fonts only through TextShaper.
src/io/       One target per format, behind Importer/Exporter. Only the PDF target may use Qt.
src/platform/ Qt implementations: TextShaper, images, spelling, file access.
src/app/      Windows, canvas, toolbars, dialogs. No document logic.
tests/        unit/ property/ golden/ roundtrip/ fuzz/ perf/ ui/ fixtures/
```

1. All edits are commands: reversible transactions. The UI never mutates the model.
2. Tracked changes are attributes of the model from M1.
3. Anchors (comments, bookmarks, footnotes, cross-references) survive edits and undo.
4. Layout flows content into regions; a page is a set of regions.
5. Layout is incremental, stops once pagination stabilises, and never blocks typing.
6. Unknown `.docx` content is preserved where safe. Warn before a save that loses something.
7. One documented text encoding and offset unit. Caret movement and deletion work on grapheme clusters. Bidirectional text and IME work.

Never use `QTextDocument`, `QTextEdit` or `QTextCursor` for the document. CMake targets enforce the dependency rules.

**Safety:** saves are atomic; autosave with recovery; opened files are hostile (limit size, depth and part count, reject path traversal, no external entities, no remote fetch); no telemetry and no network calls.

**Performance** (Release, Ethan's M3 Pro, generated 100-page document): keystroke to paint p95 < 16 ms; first page < 2 s; no scroll frame > 33 ms. Never remove a benchmark.

**Licenses:** our code is MIT; Qt is dynamically linked under LGPLv3; nothing GPL-only. Record every dependency in `THIRD_PARTY.md`.

## Code style

- RAII and clear ownership; no owning raw pointers outside Qt's parent-child system. Warnings are errors for our code.
- Every public class and function has a short comment on purpose and ownership. Other comments explain why, not what.
- Consider splitting a file past about 500 lines.

## How work is done

- The main session orchestrates: plan, delegate, integrate, keep records. Do one-file edits directly.
- Agents in `.claude/agents/` own directories; see each file. Run one implementer at a time unless files do not overlap and it saves real time. Give each the task text, its spec section and exact paths.
- Superpowers skills: `brainstorming` (design), `writing-plans`, `subagent-driven-development` (always the execution style), `test-driven-development` (all production code), `systematic-debugging`, `verification-before-completion`, `finishing-a-development-branch` (merge to `main` when exit criteria pass). One feature branch at a time, no worktrees.
- Per task: query the graph, delegate, test first, build, run tests, review for spec then quality, fix, commit, update `PROGRESS.md`.
- Workflows are only for `design-review`, `milestone-review` and `docx-audit`, with fewer than 5 agents each. Update `PROGRESS.md` before starting one.
- Commit after every passing task: small, clear message, authored only by Ethan, with **no Claude credit or co-author line**. Never force-push.
- After the approval gate, make ordinary choices alone and log them in `DECISIONS.md`. Stop only if: a settled decision or 1.0 feature must change; three properly diagnosed fixes failed; money, credentials, accounts or certificates are needed; something would be deleted or published beyond what was approved; a license is unclear.
- When a milestone ends, suggest a fresh session.

## Honesty rules

- Never say something works unless you ran it this session. Quote the command and result.
- Never weaken, skip or delete a test to make it pass. If a test is wrong, explain why in the commit.
- No silent stubs. Hide unfinished features and list them in `PROGRESS.md`.
- Never claim "Word-compatible" in general; point to `docs/DOCX_SUPPORT.md`.

## graphify

This project has a knowledge graph at graphify-out/ with god nodes, community structure, and cross-file relationships.

Rules:
- When graphify-out/graph.json exists, run `graphify query "<question>"` before your first grep, search or source-file read for a codebase question, and put this rule in every subagent prompt that explores code. Read raw files only for lines the graph or an earlier read already located. Use `graphify path "<A>" "<B>"` for relationships and `graphify explain "<concept>"` for focused concepts. These return a scoped subgraph, usually much smaller than GRAPH_REPORT.md or raw grep output.
- If graphify-out/wiki/index.md exists, use it for broad navigation instead of raw source browsing.
- Read graphify-out/GRAPH_REPORT.md only for broad architecture review or when query/path/explain do not surface enough context.
- After modifying code, run `graphify update .` to keep the graph current (AST-only, no API cost).
- A committed graphify-out/graph.json is rewritten whole on every build, so a large diff to it in a pull request is expected. Do not flag it as churn or suggest skipping the graph rebuild or its hooks.
