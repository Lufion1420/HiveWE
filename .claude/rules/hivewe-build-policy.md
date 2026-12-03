---
description: HiveWE build, test, and dependency workflow on Windows
---

# HiveWE Build Policy

Windows-first: Visual Studio 2022 17.14+, `VCPKG_ROOT`, overlay ports in `overlay-ports/`.

## Agent behavior

- Agents may build and test, **only with the `Agent` preset** (`build/Agent`, no auto-launch): `cmake --preset Agent`, `cmake --build --preset Agent`, `ctest --preset Agent`. See `.claude/rules/harness-guardrails.md`.
- **Never build `Release` as an agent:** with `HIVEWE_AUTO_RUN_AFTER_BUILD=ON` it force-kills a running `HiveWE.exe`, losing unsaved map work. `.claude/settings.json` denies it.
- One build at a time: agents share `build/Agent`.
- The `*cmake*--preset*Release*` deny pattern matches the whole command line, so an Agent build line that also names the `build/Agent/Release` path is denied: run build, `ctest` and log checks as separate commands, and every brief that builds says never to put both on one line. Object paths such as `HiveWE.dir/Release` on such a line match too. A denial still means stop and report to the user (on 2026-11-29 the user's go-ahead to run the steps separately covered that one denial only). Do not edit settings files.
- Build the app, not only `HiveWE_tests`, before the final `ctest`: `resave_smoke` runs `HiveWE.exe`, so a tests-only build tests an old exe.
- The MSBuild console log does not show the actual link flags: read them in `build\Agent\HiveWE.dir\Release\HiveWE.tlog\link.command.1.tlog`.
- Prefer fixing compile issues from pasted build errors first when the user pastes them.

## Stale incremental link (until the fix is confirmed)

- After an `.ixx` class or struct layout change, build with `cmake --build --preset Agent --clean-first` and smoke-run the app. QA does not use build mode `reuse` then (the orchestrator says so in the QA brief). Deploy only such a build.
- Why: on 2026-11-29 an incrementally linked `HiveWE.exe` crashed and drew a wrong view after a class layout change while `ctest` stayed green (tests build with IPO off). Commit 28bb55a9 (2026-12-03) links `HiveWE.exe` with plain `/LTCG` instead of `/LTCG:incremental`. The cause is still inferred (Needs verification): the crash was not reproduced after QA's original sighting, though in a layout experiment all 67 importers recompiled while the old incremental link recompiled only 1154 of 69828 functions. A one-file rebuild went from 70 s to 104 s (one sample).
- Drop this section once one real `.ixx` class layout change has been built incrementally and passed an offscreen smoke run, with no functions "copied" in the linker log.

## Presets

`Debug`, `Release`, `ReleaseTracing` (Tracy profiling) are for the user. `Agent` is Release settings for automated builds.

## Dependency / CI notes

- Custom vcpkg overlay ports are intentional patches — inspect before changing source.
- CI reference: `.github/workflows/compile.yml`.
- VS open-folder builds may need Administrator (post-build `data/` symlink).
- `LNK1104` on `HiveWE.exe` is often a running editor holding the file lock.

## Verification

- Reconfigure after CMake or dependency changes.
- Narrowest test first, then full preset if feasible.
- For runtime/UI changes, `qa-verifier` first drives the built app itself (ui-capture method, sandbox working directory, Agent build). It hands the user only what it cannot do, with exact steps. The Release preset ban and sandbox rules are unchanged.
