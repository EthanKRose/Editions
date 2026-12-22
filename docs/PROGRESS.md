# Progress

**Milestone:** M0, foundation, finished on 2026-12-21. Next: M1, document core.
**Current task:** M1.1 in `docs/PLAN.md`
**Last verified commit:** 7021018 (see M0 below)
**Next action:** create the branch `m1-document-core` from `main` and start M1.1 with `core-engineer`.

## M0: foundation

**What works now:** the app builds on macOS, Windows and Linux and opens an empty window. It cannot edit, open or save yet.

**How to try it:** `cmake --workflow --preset debug`, then `open build/debug/Editions.app`.

**Check by hand:** press Cmd+Q in the app, and look at the menu bar (`docs/MANUAL_CHECKS.md`).

| Exit criterion | How it was checked | Result |
|---|---|---|
| Builds and tests pass in CI on three systems | CI run 50976095164: macOS, Windows and Linux in debug and release, Linux with sanitizers, format and tidy | Passed |
| Dependency rules are enforced | `ctest --preset debug -R build_rules`. Also CI run 50973973550, with a forbidden Qt include in core on purpose | Tests pass; the wrong include failed all five jobs with the right message |
| Graphify checked against C++ | `graphify explain "MainWindow"` | Works; limits are in `docs/DECISIONS.md` |

The milestone review confirmed 8 minor findings. All are fixed.

## Done before M0

- Tools, repository, settings, agents, Graphify hooks and living documents.
- Both experiments (`spikes/README.md`), the design review (`docs/reviews/design-review.md`), the spec and the plan. Approved on 2026-12-21.

## Known problems

- Installing Qt for Windows in CI needs an unreleased aqtinstall commit, pinned in `.github/workflows/ci.yml`. Return to a release when one supports Qt 6.12.
- The minimum Qt version, 6.8, is stated but not tested. CI and this Mac use 6.12.1.
