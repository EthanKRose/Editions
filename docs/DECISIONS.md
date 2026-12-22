# Decisions

Newest last. Each entry: what, and why. The settled decisions in the build brief are not repeated here.

| Date | Decision | Reason |
|---|---|---|
| 2026-12-21 | Qt from Homebrew `qtbase` and `qtsvg`, not the full `qt` package | Only Widgets, PrintSupport and Svg are needed |
| 2026-12-21 | `clang-format` and `clang-tidy` from Homebrew LLVM by full path; Apple clang stays the compiler | Avoids changing the system toolchain |
| 2026-12-21 | Agents use a tool allowlist without `Agent` | They cannot spawn more agents |
