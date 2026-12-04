---
name: hivewe-build-and-debug
description: >-
  Guides HiveWE local build, test, and debug on Windows with CMake presets and vcpkg.
  Use when diagnosing compile/link errors, preset issues, dependency failures, or
  Tracy profiling — or when asked to build or test.
---

# HiveWE Build and Debug

## Key files

`CMakeLists.txt`, `CMakePresets.json`, `vcpkg.json`, `overlay-ports/`, `.github/workflows/compile.yml`, `tests/`

## Workflow

1. Prerequisites: VS 2022 17.14+, `VCPKG_ROOT` set.
2. Agents build and test **only with the `Agent` preset** (`build/Agent`, no auto-launch):
   - `cmake --preset Agent` / `cmake --build --preset Agent`
   - `ctest --preset Agent`
3. **Never build `Release` as an agent:** its auto-run step force-kills a running `HiveWE.exe`. One build at a time. Rules: `.claude/rules/harness-guardrails.md`.
4. `Debug` (runtime issues) and `ReleaseTracing` (Tracy profiling) are for the user to run. Pasted build errors from the user: fix those first.
5. Dependency failures → inspect `vcpkg.json` and `overlay-ports/` before source changes.
6. VS open-folder: post-build `data/` symlink may need Administrator.
7. `LNK1104` on `HiveWE.exe` → often a running editor holding the lock.

## Running HiveWE and CI

- `main()` in `src/main.cpp` always loads `data/test map/` (`startup_map`) relative to the working directory and writes `data/tools/` (`common.j`, `blizzard.j`). **Never launch HiveWE with the repo as working directory.** Use a sandbox folder with a FULL copy of `data/` (`robocopy data <sandbox>\data /E`): without `data/warcraft` the app aborts at startup (0xc0000409) in `Terrain::load` on `data/warcraft/Cliffs.slk`. `build/Agent/Release/data` is a symlink to the repo `data/`; when copying the exe and DLLs into a sandbox, exclude `data` or the repo's test map overwrites the map under test. A sandbox for `--qa-*` runs needs the exe, DLLs, `platforms/`, `styles/`, `imageformats/` and the `data/` copy including `data/warcraft`; otherwise "Opening map failed" blocks on a message box and the run hangs.
- To test any map without UI driving, replace the sandbox's `data/test map/` with the unpacked map. A stock 3.0 map (e.g. `(1)ForgottenHollow`) used to crash HiveWE (0xc0000409) about 2 seconds after start; it now shows the refusal dialog and exits with code 1 (see `rules/hivewe-file-formats.md`).
- Crash debugging: the `Agent` preset produces no PDB. `cdbX64.exe` from the WindowsApps alias works, and `.exr -1` names the C++ exception class.
- 0xc0000409 crashes leave minidumps in `%LOCALAPPDATA%\CrashDumps`. In cdb, `!peb` shows the working dir, `s -d @rsp L?8000 e06d7363` then `.exr <addr>` recovers the C++ exception type, and `ub HiveWE+0x<ret>` finds the throwing call without a PDB.
- A first-chance `std::out_of_range` "Trying to read out of range of buffer" on a GL pool thread is normal (caught in `ResourceManager::load_impl`).
- StormLib via ctypes: `SFILE_FIND_DATA.cFileName` is `[260]`. `SFileFindFirstFile` looped forever on one archive; extracting by names from `(listfile)` works. `SFileOpenFileEx` returns a 1-byte C++ `bool`: set `restype = ctypes.c_bool`, or absent files look present.
- Run the stock ctest suite without `-j`: `ctest -j` with the CASC stock test failed once with error 2 (Needs verification).
- On a saturated machine `resave_smoke` can exceed its 300 s timeout and `--resave` takes minutes: compare builds only at normal load.
- An orphaned `HiveWE_tests.exe` from a background `ctest` can lock the link (LNK1104) while `ctest` passes on the stale exe: check the link line in the build output. QA must stop its own ctest children.
- Use PowerShell for `reg`: Git Bash rewrites `HKCU\Software\HiveWE` into an invalid key.
- `CloseMainWindow` can be swallowed by an open ribbon popup, so confirm the process really exited.
- QSettings lives in `HKCU\Software\HiveWE` and holds the user's real layout and recent maps, so running HiveWE changes it. `reg export` before, `reg import` after.
- CI (`.github/workflows/compile.yml`) builds and tests on every push to `main` and publishes nothing. New pushes cancel running ones. On a cold vcpkg cache, Configure CMake took about an hour on 2026-11-08.

## Tool quirks

- Bash tool heredocs eat backslashes (a double backslash collapses) and apostrophes: write sources and Windows paths with Write or Edit, or build them with `chr(92)` (also in generated Python) / `string.char(92)`. A Python heredoc can also turn `\n` in the Python source into a real newline: write C++ escapes with Edit (a lost backslash gives C4129). `cat > f` without a heredoc waits on stdin.
- PowerShell: aliases shadow function names (`R`, `Diff`) and variables are case-insensitive (`$Repo` is `$repo`); `Start-Process -ArgumentList` drops quoting; `run_in_background` on a wrapper returns when `Start-Process` returns, so background the runner script itself and poll for its output file.
- Never chain `sed` or other steps after a command that can hang (a hung app blocks the whole chain).
- `ctest -R` matches ctest test names, not doctest case names (there is no prefix): use `HiveWE_tests.exe -tc="*name*"` or `ctest -R` on a keyword in the name. `git diff --stat` omits untracked new test files, so list them with `git status`.
- The first `ctest` after adding a test file listed the old count (observed once on 2026-11-28, cause Needs verification): check that the new tests are listed.
- A stale `build.lock` (no build processes running, file older than about 10 minutes) is reported by the agent that finds it and cleared by the orchestrator; one cost about 740 s of waiting on 2026-11-24.
- Git Bash `sed -i` strips CRLF from CRLF files; check `git ls-files --eol` after edits.
- Tests must never construct a `QApplication` or `QWidget`: `HiveWE_tests` has no Qt platform plugin and the failure shows a modal Windows error on the user's desktop (happened 2026-11-22).
- `hivewe.h` is CRLF while `hivewe.cpp` is LF; keep each as it is.
- `doctest.h` forward-declares `std::char_traits`, so a test that only has `import std` and uses `std::string` needs `#include <string>` before `doctest.h`.
- After restoring a source file from a backup copy (PowerShell `Copy-Item` keeps the source timestamp), touch it (set `LastWriteTime` to now) before rebuilding: the restored file can keep an old timestamp and the build skips it.
- A `--clean-first` build once failed with C1060 (out of heap) while the user's 3D tools held memory; resuming the cleaned build (without `--clean-first`) passed (observed once).
- Asana MCP calls can time out: check with `get_task` whether the change landed before retrying.

## Verification checklist

- [ ] Reconfigure after CMake/dependency edits
- [ ] Narrowest test first, then full preset if feasible
- [ ] Runtime/UI: the user launches the app and opens affected workflow
- [ ] If the user pastes errors: interpret them, give a targeted next fix

## Common mistakes

- Custom CMake flags when a preset already encodes the config.
- Forgetting vcpkg overlay ports.
- Assuming Linux/macOS primary workflow — docs and CI are Windows-focused.

## Decision timeline

One line per ICE or overlay-port decision: date, what failed, what was decided and why. Check here before reopening one.

- 2026-11-08: MSVC LTCG hit an ICE on `HiveWE_tests`; IPO is off for that target.
- 2026-12-03: incremental LTCG was suspected of a crashing `HiveWE.exe` after a module layout change; the exe now links with plain `/LTCG` (28bb55a9). Status: `rules/hivewe-build-policy.md` "Stale incremental link".
