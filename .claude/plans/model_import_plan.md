# Model Browser: Import to Map (Asana 1220970799990460)

Status: version 1 and version 2 (child models, Asana 1220986694091496) implemented 2026-11-29. Mockups:
`designs/proposals/model-import/` (layout A approved).

## Where the code is
- `src/file_formats/mdx/mdx_texture_paths.ixx`: TEXS scan and byte patch. `mdx_model_paths.ixx`: the same for PREM and ATCH paths
  (CORN read only).
- `src/base/map/map_import_paths.ixx` (destination allowlist), `model_import.ixx` (planner, transactional executor),
  `import_object.ixx` (new doodad or destructible). `src/base/object_ids.ixx`: id rules.
- `src/model_editor/model_editor_import.cpp` (flow and `import*` QA script steps), with `import_to_map_dialog.*` and
  `model_import_bar.*`. Game-only reads: `Hierarchy::open_game_file`.
- Tests: `tests/model_import_{paths,plan,execute}_test.cpp`, `tests/mdx_model_paths_test.cpp`, `tests/import_object_test.cpp`.

## Behaviour contract (keep when changing)
- Refused: a new map and the `data/test map` HiveWE starts with. Map and map identity are checked again at Import (Save As closes
  nothing), and the plan is made again: if it differs, it is shown and needs a second click. The content hash taken at planning is
  carried to the write.
- Only `.mdx` (`.mdl` after v1). Map and game models are not copied; the object points at the existing path.
- Models are patched on their bytes, never re-serialized. A file from the model's folder named with a leading `.\` has the field
  that names it patched to the destination.
- Destinations pass the allowlist (it refuses `~` because of 8.3 aliases, and `war3map*` except a first folder `war3mapImported`).
- An existing map file shadows the game: Same in map, or Other file (Rename default, Replace, Skip).
- A texture in both the model folder and the game (user, 2026-11-29): identical bytes in every SD/HD view that has it means use the
  game file; different means copy under a name free in the map and the game and patch every TEXS entry naming it. A model destination
  the game has follows the same rule (its `.mdl` there counts too). The game comparison runs before the image check.
- Game probe: exact name, then the same stem as `.dds`, `.blp`, `.tga`, also for unsupported extensions (stock HD `.tif` names);
  unsafe paths stay "Bad path".
- Executor: all files or none. No overwrite without Replace. Below the map folder (and below the model's folder on the source side)
  only name-surrogate reparse points (junction, symlink, mount point) are refused, so OneDrive placeholders work. The object is made
  only after the copy succeeded.
- Object: id free in doodads AND destructibles; `file` stored as `.mdl` (copied file and Copy Script Path stay `.mdx`, backslashes
  doubled); `numvar` 1; `tilesets` `*`; destructible `texid` 0, `texfile` empty, `lightweight` 0 (inferred, Needs verification).
  First-time base: `LOsp`, `LTbr`.
- Accepted defaults: non-ASCII names refused; caps in `ImportLimits`; a non-image `.blp`/`.dds` is not copied; Save As from
  the refusal box does not continue the import.

## Child models (v2)
- Models named by particle emitters (PREM) and attachments (ATCH) are copied recursively, with their textures, under the v1 file
  rules. One row and one copy per destination.
- Lookup is the exact path below the imported model's folder (it stands for the map root at every level), with no file-name
  fallback (orchestrator default 2026-11-29, user may overrule).
- How the game resolves these paths (`.mdl` read as `.mdx`, relative to the map root, map before game) follows WarMash and is NOT
  verified in the game: Needs verification. Keep these rules in `model_import::child_model_destination` (pinned by a test).
- A rename patches only the field that names the file and keeps the stored extension.
- Listed only, never copied or patched: a reference back to a model that leads here (loop), deeper than 4 levels, past 64 child
  model rows, an emitter that shows an image (TGA flag without the MDL flag), popcorn effects.
- A missing, damaged or hostile child gets its own row, its reference stays as stored and the import goes on. The imported model is
  refused on no new ground: if only its reference scan fails, it imports without children, with a row saying so.
- QA `import-action` takes row numbers: the order is documented on `ImportPlan::rows`.

## Seams for later work
- `.wmpack` (`wmpack_reader.md`): another `ImportFileSource` (the model bytes from its MODL entry; `find` is asked for textures by
  TEXS name and for child models by their `.mdx` destination).
- Merge MDXs (1220968384151977): the planner takes `Origin::memory` with `to_mdx` bytes and a source that finds nothing, or none.
  Child models the source does not find resolve to the map's or the game's file, or Missing. The dialog only starts from a path
  (`read_model`) and replans the folder only for folder origin, so it needs a bytes entry point.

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
15. Full `ctest --preset Agent`; `--qa-object-new-check` passes. For parser changes also the stock sweeps (`HIVEWE_MDX_DIR`; a
    printed count of 0 means not run).
16. Parent with a PREM child and an ATCH child, one texture each, Files only: 5 byte-identical files, all in war3map.imp after Save.
17. A grandchild is copied; `import-dump` shows the documented row order.
18. Missing child, and a loop A->B->A: their rows show, import completes, copied files byte-identical.
19. Child already in the map with other bytes: Rename writes `_2` and patches the parent's field only; Replace and Skip as the notes
    say.
20. Child at a stock model path: a different copy is renamed and the parent patched; an identical one is not copied.
21. Damaged child and hostile child names: "Unreadable" / "Bad path"; nothing outside the sandbox.
22. Injected commit failure with children: folder as before, no object.
23. New destructible from a parent with children: the object points at the parent only and draws.

## Open
- User-only, after QA: load a map with an imported destructible in Warcraft III 3.0.1 (waits for the WarMash game testing; announce
  first).
- User-only, same wait: an imported effect whose PREM child and ATCH child were renamed `_2` shows both in 3.0.1.
- That WC3 reads no TIFF from a map: Needs verification.

## Leftovers
- Known in v2 (Asana "Model import v2 leftovers" 1220987361786713, Backlog): depth is counted along the first depth-first path (a deeper reference is neither
  linked nor revisited); a skipped child's textures and children are still copied; each replan re-reads and re-parses all children
  on the UI thread; a name like `dir\.mdx` needs checking.
- Not imported: `.mdl` children, image emitter textures, MODL animation file, FAFX and CORN `.pkfx` paths.
- A child that names the imported model's own file name copies it a second time, at the map root.
- Map Protector rewrites ATCH/PREM paths by re-serializing the model; `mdx::patch_model_reference` could do it byte-exact.
