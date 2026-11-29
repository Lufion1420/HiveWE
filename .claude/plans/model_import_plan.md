# Model Browser: Import to Map (Asana 1220970799990460)

Status: implemented 2026-11-29 (version 1). Mockups: `designs/proposals/model-import/` (layout A approved).

## Where the code is
- `src/file_formats/mdx/mdx_texture_paths.ixx`: TEXS scan and byte patch.
- `src/base/map/map_import_paths.ixx` (destination allowlist), `model_import.ixx` (planner, transactional executor),
  `import_object.ixx` (new doodad or destructible). `src/base/object_ids.ixx`: id rules.
- `src/model_editor/model_editor_import.cpp` (flow and `import*` QA script steps), with `import_to_map_dialog.*` and
  `model_import_bar.*`. Game-only reads: `Hierarchy::open_game_file`.
- Tests: `tests/model_import_{paths,plan,execute}_test.cpp`, `tests/import_object_test.cpp`.

## Behaviour contract (keep when changing)
- Refused: a new map and the `data/test map` HiveWE starts with. Map and map identity are checked again at Import (Save As closes
  nothing), and the plan is made again: if it differs, it is shown and needs a second click. The content hash taken at planning is
  carried to the write.
- Only `.mdx` (`.mdl` after v1). Map and game models are not copied; the object points at the existing path.
- The model is patched on its bytes, never re-serialized. A file from the model's folder named with a leading `.\` has its TEXS
  entry patched to the destination.
- Destinations pass the allowlist (it refuses `~` because of 8.3 aliases, and `war3map*` except a first folder `war3mapImported`).
- An existing map file shadows the game: Same in map, or Other file (Rename default, Replace, Skip).
- A texture in both the model folder and the game (user, 2026-11-29): identical bytes in every SD/HD view that has it means use the
  game file; different means copy under a name free in the map and the game and patch every TEXS entry for it. A model destination
  the game has follows the same rule (its `.mdl` there counts too). The game comparison runs before the image check.
- Game probe: exact name, then the same stem as `.dds`, `.blp`, `.tga`, also for unsupported extensions (stock HD `.tif` names);
  unsafe paths stay "Bad path".
- Executor: all files or none. No overwrite without Replace. Below the map folder (and below the model's folder on the source side)
  only name-surrogate reparse points (junction, symlink, mount point) are refused, so OneDrive placeholders work. The object is made
  only after the copy succeeded.
- Object: id free in doodads AND destructibles; `file` stored as `.mdl` (copied file and Copy Script Path stay `.mdx`, backslashes
  doubled); `numvar` 1; `tilesets` `*`; destructible `texid` 0, `texfile` empty, `lightweight` 0 (inferred, Needs verification).
  First-time base: `LOsp`, `LTbr`.
- Accepted defaults: non-ASCII names refused; caps in `ImportLimits`; a non-image `.blp`/`.dds` is not copied; nested models
  (particle emitter, attachment paths) are listed, not imported; Save As from the refusal box does not continue the import.

## Seams for later work
- `.wmpack` (`wmpack_reader.md`): another `ImportFileSource` (textures by TEXS name; model bytes from the MODL entry).
- Merge MDXs (1220968384151977): the planner takes `Origin::memory` with `to_mdx` bytes and a source that finds nothing, or none.
  The dialog only starts from a path (`read_model`) and replans the folder only for folder origin, so it needs a bytes entry point.

## Acceptance cases (qa-verifier, offscreen, sandbox map copies, Agent build)
1. Folder model with 18 plain-name BLPs, Files only: 19 byte-identical files; status "Unsaved changes"; after Save, war3map.imp
   lists all and no `.hivewe-tmp`.
2. New destructible (base LTbr): object under the chosen category with the fields above, in the palette for any tileset; placed by
   hook it draws the imported model without the base texture; Save and reload keep it.
3. New doodad: as 2.
4. Import again: all "Same in map"; Import disabled for Files only, enabled for a new object.
5. Different texture already in the map: Rename makes `_2`, the copied model names it, the map's file is untouched.
6. Replace and Skip behave as the dialog notes say.
7. Missing texture: warning row; import completes.
8. Hostile TEXS names (`..\`, drive, UNC, `CON.blp`, `WAR3MA~1.W3I`, `war3map.w3i`, `scripts\war3map.lua`, `(listfile)`, a stream,
   259 chars, non-ASCII): all "Bad path"; war3map files unchanged; nothing outside the sandbox.
9. Damaged MDX: refused; nothing written.
10. Startup map and New Map: refusal (logged); `data/test map` unchanged.
11. Injected commit failure: folder as before, no object, message shown.
12. Game-tab and Map-tab models: Files only disabled; nothing copied.
13. Copy Script Path doubles backslashes.
14. Folder texture also in the game: identical is not copied; different is renamed and patched.
15. Full `ctest --preset Agent`; `--qa-object-new-check` passes.

## Open
- User-only, after QA: load a map with an imported destructible in Warcraft III 3.0.1 (waits for the WarMash game testing; announce
  first).
- That WC3 reads no TIFF from a map: Needs verification.
