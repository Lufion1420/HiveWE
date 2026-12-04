---
description: HiveWE architecture boundaries, safe-change rules, workflows, and agent pitfalls
---

# HiveWE Core

HiveWE is a C++23 Warcraft III World Editor replacement (`.ixx` modules + Qt `.cpp`/`.h`). Preserve WC3 map/editor compatibility — not a generic game engine.

## Architecture boundaries

- File formats: `src/file_formats/` or owning `src/base/` component — not UI classes.
- Qt/editors: `src/main_window/`, `src/menus/`, `src/object_editor/`, `src/trigger_editor/`, `src/model_editor/`.
- Rendering/resources: `src/resources/`, `src/base/render_manager.ixx`, `src/main_window/glwidget.cpp`.
- `Map` (`src/base/map/map.ixx`) orchestrates load/save order, undo, rendering wiring.
- `Hierarchy` owns asset lookup order (overrides → local → map → CASC). Do not bypass.
- `ResourceManager` caches shared resources. Do not duplicate loading ad hoc.
- `GLThreadPool` and post-load `glFinish()` are intentional sync points.

## Safe changes

- Small edits in the owning subsystem. Preserve `Map` load/save order unless verified.
- Reuse Qt models, docks, palettes — no parallel UI state.
- Verify Qt parent ownership before changing lifetimes.
- Verify main-thread GL assumptions when touching async loading.

## Unsaved-changes check

- It compares `Map::serialized_state()`: the real writers captured in memory (`MapWriteCapture` in `hierarchy.ixx`), object data and gameplay constants as sorted edits.
- A new writer in `Map::save` must be added there too. Writers stay const and write only through `Hierarchy::map_file_write`.
- Editor windows must not write widget content back or normalise data unless the user edited it, or maps show as unsaved.
- A dialog that must normalise map data on open does it through `Map::apply_as_unchanged`, never `remember_saved_state` (that also clears pending edits and resets the kept-script warning baseline).

## Saving into a temporary folder

- `Map::save` rewrites `info.players[].starting_position` from the start location units. A temporary-folder save must put `map->info.players` back itself: `run_sync_save_and_restore` does not. Known gap, not fixed: Map Protector's save step does not restore it either.
- `Imports::save` lists every file of the saved folder in `war3map.imp`, hidden root folders included: a caller that packs only part of the folder must filter that list too.

## Starting external programs

- Every start of an external program must hold `test_launch::process_start_mutex()`. A handle list (`PROC_THREAD_ATTRIBUTE_HANDLE_LIST`) does not stop another thread's `CreateProcess` call from inheriting an inheritable pipe handle.
- A job's `ActiveProcesses` reaches 0 before Windows closes a killed process's handles: deleting a file it held needs a short retry.
- The packaged WarMash `wmprotect.exe` respawns itself without end when started from a folder whose path contains `;`: never probe it outside a Job object. HiveWE refuses such a packer path; keep that refusal.

## Project Test Map (VS Code)

- For a map in a VS Code (`warcraft.json`) project, HiveWE runs the installed WarMash extension: `node main.js run --project= --warmash= --java-home=`. Every exit code other than 0 and 2 is a failed run.
- Extension side (from reading its `cli/main.ts`; Needs verification): 0.3.0 exits 0 closed, 1 build or setup, 2 usage, 3 game failed; a failure ends with a single `error:` line (0.2.0 added `Run failed.`); it ignores pipe errors; killing node ends the game.

## Workflows

**Bug fix:** Identify layer (UI / map / render / format) → read owner first → narrowest test → broader verification.

**Feature:** Extend existing subsystem → match undo/save flows → identify WC3 files → add tests for parsers.

## Verification

- Parser changes: `ctest --preset Agent`; MDL/MDX round-trip tests.
- UI: open affected editor, check shortcuts/docking/persistence.
- Map save: `data/test map/` load/save smoke test.
- Say explicitly if build/tests were not run.

## Pitfalls

- Do not break `Map` load/save sequencing or `Hierarchy` lookup order.
- Do not remove `glFinish()` / GL thread-pool sync without proof.
- No broad abstractions for one-off editor behavior.
- Regions/player starts/palettes are recent — check viewport AND save/script paths.
- Watch Qt ownership, `QProcess`, GL resources on map reload.
- HiveWE starts with the bundled `data/test map` open and `map->filesystem_path` set to it (`startup_map` in `src/main.cpp`): a feature that writes into "the open map" must exclude it.
- `HiveWE.exe` has no `longPathAware` manifest entry: a file at 260 characters or more is visible to it only through a `\\?\` path.

## Keeping guidance current

Update `.claude/rules/` or `.claude/skills/` (via `docs-keeper`) when you learn durable repo facts. Label uncertain conventions `Needs verification`.
