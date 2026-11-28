# Model Browser: Import to Map (Asana 1220970799990460), Risky track spec

Planning run 2026-11-29, read-only. Sources read: rules hivewe-core, harness-guardrails, hivewe-file-formats, hivewe-qt-ui,
hivewe-cpp-modules, hivewe-rendering; skill hivewe-warcraft3-data-formats; approved mockups designs/proposals/model-import/
(a-dialog, a-dialog-clash, a-states, a-done, a-window, import.js). Tags: [verified] = read in code this run (file, symbol),
[decided] = user decision handed in, "Needs verification" = not proven.

Reuse target: ticket 1220968384151977 (Merge MDXs: add merged model as doodad/destructible) must call the same planner, executor
and dialog with an in-memory model. Later: .wmpack import (plan .claude/plans/wmpack_reader.md) plugs in as another file source.

---------------------------------------------------------------------------------------------------------------------------------
## 1. Verified facts

### Map folder, imports, saving
- Maps are always folders. Open Map (MPQ) unpacks the archive into a folder first (`HiveWE::open_mpq`, src/main_window/hivewe.cpp
  ~1147-1250) and then `load_map`s that folder. So "MPQ map" = an unpacked folder; import never writes into an archive. [verified]
- `Map::load` sets `hierarchy.map_directory = path` and `Map::filesystem_path = fs::absolute(path) / ""` (map.ixx ~156-160). [verified]
- Save As (`Map::save` with another path, map.ixx ~651-669) copies the folder and moves `filesystem_path`; `HiveWE::save_current_map_as`
  sets `hierarchy.map_directory` before (hivewe-qt-ui.md). Save As closes no windows: re-check the map at Import time. [verified, rule]
- New Map (`hivewe.cpp` ~1654-1670) and the blank fallback (`hivewe.cpp` ~964-977) load `data/test map` and then clear
  `filesystem_path`, while `hierarchy.map_directory` still points at `data/test map`. [verified]
- Startup (`src/main.cpp` ~533-547): `map->load("data/test map/")`, so `filesystem_path` is NOT empty but is the bundled template
  (a symlink into the repo, hivewe.cpp comment ~3848). Import must refuse both: empty `filesystem_path`, and a folder
  `fs::equivalent` to `fs::absolute("data/test map")` (with error_code). [verified]
- HiveWE keeps no import list in memory. `Imports::save(filesystem_path)` (src/base/imports.ixx) rebuilds `war3map.imp` from a
  recursive folder listing on every Save (`Map::save` ~746), skipping `Imports::blacklist` names (exact, case-sensitive, any folder)
  and `*.hivewe-tmp`. A copied file is therefore in the map folder at once and in war3map.imp after the next Save. [verified]
- Unsaved-changes check: `Map::serialized_state` (map.ixx ~530) includes `imports.save(filesystem_path)` (the listing) and every
  object table's `serialized_shadow_data()`. A copied file or a new object therefore makes `differs_from_saved_state()` true, so
  `HiveWE::has_unsaved_work` (hivewe.cpp ~2603) asks on close/open. BUT the status bar "Unsaved changes" (flat_chrome.cpp ~614) and
  the cheap first check only read `world_undo.has_changes_since_save()`: Import must call `map->world_undo.mark_changed()`
  (world_undo_manager.ixx ~91, same as tile_setter.cpp ~791). No undo step. [verified]
- `Hierarchy::map_file_add(source, destination)` (hierarchy.ixx ~221) copies to `<target>.hivewe-tmp`, checks size, then
  `fs::rename` over the target (REPLACES an existing file; MSVC rename = MoveFileExW with REPLACE_EXISTING, Needs verification but
  documented behaviour). It does NOT create parent folders, does not check reparse points, and works on the global
  `map_directory`. Not suitable as is for import (no "create only if absent", no folder creation, no containment check). Only
  callers today: map_script.cpp ~1195, ~1255. [verified]
- Folder loops must skip `is_map_write_temp_file` (`*.hivewe-tmp`): Imports::save, Export MPQ, backups, Asset Manager scan and more
  (hivewe-file-formats.md "Save temp files"). Staging files with that suffix keeps a crashed import out of war3map.imp. [verified]
- Asset Manager (src/asset_manager/) has no import function; it lists, finds unused and trashes files. A Files-only import nothing
  references shows as "unused" there (by design of that tool). [verified]

### Object data: new doodads and destructibles
- Object Editor "New object" (`ObjectEditor::build_new_object_dialog`, object_editor.cpp ~2191-2353): id from
  `next_sequential_custom_id(table, source_id)` (object_editor.cpp ~191, file-local, not exported), validated by
  `Units::is_valid_new_object_id` (exactly 4 ASCII letters/digits, units.ixx ~166), duplicate check ONLY in the same table
  (`table->slk->row_headers.contains`), then `table->copyRow(base, new_id)`. [verified]
- `TableModel::copyRow` (src/models/table_model.ixx ~329) wraps `slk::SLK::copy_row(base, new, true)` in begin/endInsertRows;
  `copy_row` (slk.ixx ~485) copies base_data, shadow and raw_modifications and sets `oldid` only when absent. `TableModel::addRow(f)`
  (~323) wraps any lambda in one insert. `setData(EditRole)` -> `set_shadow_data` + `dataChanged`. [verified]
- Who follows the tables: `BaseTreeModel::rowsInserted` (base_tree_model.ixx ~138) reads the row's category at insert time
  (`DoodadTreeModel::getFolderParent`, `DestructibleTreeModel::getFolderParent` -> `categories.at(category.front())`: an empty or
  unknown destructible category THROWS/UB; doodads fall back). Doodad palette lists are `QIdentityProxyModel` over
  `doodads_table`/`destructibles_table` (doodad_palette.cpp ~115-128) and filter by `tilesets` containing `*` or the map tileset
  (doodad_list_model.ixx ~86). `Map::load` connects `dataChanged` to `Doodads::process_doodad_field_change` /
  `process_destructible_field_change` (map.ixx ~423-467), which reload meshes of PLACED instances only. A new object has none, so
  the viewport needs nothing. Placing it later goes through `Doodads::get_mesh`. [verified]
- `Doodads::get_mesh` (doodads.ixx ~593-655): reads `file`, `numvar`; destructibles also `texid` and `texfile`. Path = stem +
  (numvar == "1" ? "" : variation) + ".mdx" (extension forced). With `is_number(texid) && texfile != "_"` the replaceable texture of
  that id is overridden by `texfile`. So: numvar must be "1" [decided], and a destructible base's replaceable texture must not leak
  into the imported model [decided]; the exact field values that mean "no override" in WC3 (texID 0/empty, texFile "_" or ""):
  Needs verification (wc3-format-specialist note before brief 4). `mesh_path.stem().string()` throws for non-code-page names, one
  more reason for ASCII-only names.
- Categories come from `world_edit_data` sections `DoodadCategories` / `DestructibleCategories` (tree models ~77). [verified]
- `find_unwritable_object_data` / `Map::ensure_object_data_serializes` (map.ixx ~60, ~498): every field set must have a meta id or the
  save is refused. Fields to set: name, file, numvar, category, tilesets (+ texid/texfile for destructibles): all stock meta fields
  (Needs verification of the lowercase column names against the meta SLK; test asserts it).
- Object ids: placed doodads and destructibles share war3map.doo, and `get_mesh` prefers `doodads_slk` when an id is in both, so the
  import id must be free in BOTH tables (stricter than the Object Editor; orchestrator call). `get_unique_id` (map.ixx ~890) checks
  all seven tables but makes random lowercase ids; reuse `next_sequential_custom_id` instead (moved to an exported module).

### MDX texture references
- `mdx::Texture { replaceable_id, file_name, flags }` (mdx.ixx ~385). TEXS entry = u32 replaceable id + 260-byte NUL-padded name +
  u32 flags = 268 bytes; reader loops `size / 268` and silently drops a remainder (`read_TEXS`, mdx_reader.cpp ~348); writer
  `write_TEXS` (mdx_writer.cpp ~325). Name read with `read_string(260)` (cut at first NUL) into `fs::path` (code-page widening).
- Every texture a material layer, a ParticleEmitter2 (`texture_id`) or a ribbon (via `material_id`) uses is an index into
  `mdx.textures`, so TEXS is the complete texture list. HD materials (extra slots: normal, ORM, emissive...) are also TEXS entries.
- `replaceable_id != 0` = game texture by id (team colour, trees...) via `mdx::replaceable_id_to_texture`: never a file to copy.
- Nested references that are NOT textures: `ParticleEmitter1::path` (a model, or a TGA with a flag), `Attachment::path`,
  `FaceFX::path`, `MDX::animation_filename`, `MDX::face_path` (mdx.ixx ~468-487, 683, 762). Event objects (SPN/SPL/UBR/SND) name SLK
  rows, not files. v1 lists non-empty PRE1/ATCH paths as "Not imported (nested model)" warnings.
- Renderer texture resolution (HiveWE only): EditableMesh (editable_mesh.ixx ~265-282): replaceable -> game; else
  `ModelTextureSource::find` (exact file in the model's folder, no other extension); else `GPUTexture(path)` which tries .tga, .blp,
  .dds in that order through the Hierarchy (gpu_texture.ixx ~37-58). `Texture` (terrain/UI) adds `_diffuse` in HD. What the GAME
  tries when a model names X.blp and only X.dds exists, SD vs HD: Needs verification. Decision stands: copy the exact named file.
- Hierarchy order (hierarchy.ixx `open_file`): data/overrides -> local files -> map `_hd.w3mod:` (HD) -> map -> CASC (HD tileset,
  HD teen, HD, tileset, locale, teen, base, deprecated) -> filealiases.json (.blp/.tga also try .dds). `game_file_exists` is the same
  without the map's own files. [verified]
- `ModelTextureSource::contained_name` (model_texture_source.ixx ~31) already refuses drive/colon/NUL, rooted, UNC, empty parts and
  parts ending in dot or space; it does NOT refuse device names, `~` short names, non-ASCII, over-long names or war3map* names. Its
  comment marks `find()` as the .wmpack seam. [verified]
- Model Browser picks: absolute path = Folder source (disk); relative = Hierarchy path (Map or Game tab) (`load_browser_model`,
  model_folder.ixx ~165). `parse_drawable_mdx` refuses non-MDLX and `render_problem` models. [verified]
- The open model in the editor may be modified in memory (`MDX::validate` renumbers nodes, rendering-rules note), so import re-reads
  the file bytes, never writes the in-memory MDX.

---------------------------------------------------------------------------------------------------------------------------------
## 2. Design

### 2.1 Layers (keep logic out of widgets, GL-free and Qt-free so doctest can cover it)
1. `MdxTexturePaths` (new, src/file_formats/mdx/mdx_texture_paths.ixx): raw chunk walk of MDX bytes. `scan_textures(bytes)` ->
   expected<vector<RawTexture{ offset, replaceable_id, name_bytes }>>: checks "MDLX", walks tag+u32 size chunks with bounds, refuses
   a TEXS size not a multiple of 268, a chunk past the end, a second TEXS chunk, and a name without NUL inside 260 bytes.
   `patch_texture_name(bytes&, entry, new_name)` rewrites one 260-byte field (NUL-padded, <= 259 bytes). Byte patch, not a
   re-serialize: the writer drops data the reader does not keep (MDL camera tracks, etc.), the copy must stay byte-exact otherwise.
2. `MapImportPaths` (new, src/base/map/map_import_paths.ixx): the allowlist. `validate_map_path(string_view utf8)` ->
   expected<MapPath{ display (backslashes), key (lowercase, backslashes) }, reason>. Rules (all must pass):
   - 1..200 bytes total; at most 8 components; each component 1..100 bytes. (TEXS limit 259, MAX_PATH headroom for the map folder +
     `.hivewe-tmp`; the executor also checks the absolute length, see 3.)
   - ASCII only; each char in `[A-Za-z0-9 _\-.()\[\]+,'&!#@$%=]`; separators `\` or `/` (normalised to `\`). Excluded on purpose:
     `~` (8.3 short-name aliasing: `WAR3MA~1.W3I` could hit war3map.w3i), `:` (streams, drives), `<>"|?*`, control chars, non-ASCII.
   - No empty component, no `.`/`..`, no component starting with space or ending in dot or space.
   - Stem before the first dot, trailing spaces trimmed, case-insensitive, not CON PRN AUX NUL COM0-9 LPT0-9 CONIN$ CONOUT$ CLOCK$.
   - No component that, case-insensitively, starts with `war3map` (covers every war3map*/war3mapSkin*/war3mapMap/Preview/Path, and
     `scripts\war3map.lua`), EXCEPT a first component exactly equal (case-insensitive) to `war3mapImported`. No component equal to
     `(listfile)`, `(attributes)`, `(signature)`, `conversation.json`, `.git`, `.svn`; no name in `Imports::blacklist`; no name ending
     in `.hivewe-tmp`; first component not `_hd.w3mod` or anything ending in `.w3mod`.
   - Extension allowlist by role: model `.mdx` (v1); texture `.blp`, `.dds`, `.tga` (case-insensitive). `.tif` and anything else:
     "Not supported" (WC3 reads no TIFF: Needs verification; the row says so, nothing copied).
   - The source name comes from the model's TEXS bytes: decode as UTF-8 only if valid (as contained_name does); invalid or non-ASCII
     -> "Bad path".
3. `ModelImport` (new, src/base/map/model_import.ixx), the planner and executor. Free functions, no globals: the map root and the
   lookups are parameters.
   - Inputs: `ImportRequest { model_name (file name), model_bytes, origin (Folder | Map | Game | Memory), file_source,
     model_folder ("war3mapImported" default, validated like a path, may be "") }`.
   - `ImportFileSource` = the seam. v1 implementation `FolderFileSource(model_folder_on_disk)` resolves a referenced name inside the
     folder (reuse `ModelTextureSource::contained_name` rules, then refuse reparse points on every component and the file) and
     returns `SourceFile { size, read() -> bytes }`. Later `.wmpack` and Merge MDXs (in-memory) implement the same interface; keep it
     a small struct of std::function members or a pure virtual class, no Qt.
   - `MapLookup { exists_in_map(key) -> optional<size/hash/bytes reader>, game_has_texture(path) }`, production wired to
     `hierarchy.game_file_exists` (exact path; plus same stem .blp/.dds/.tga since HiveWE's GPUTexture probes those) and the map root.
   - `plan_import(request, lookup, map_root) -> ImportPlan` rows, one per destination:
     | State | When | Copied |
     |---|---|---|
     | Will copy | source found, destination free | yes |
     | Same in map | destination exists with identical bytes | no (object points there) |
     | Other file | destination exists, different bytes; action Rename (default), Replace, Skip | per action |
     | Game files | not in source folder, game has it | no |
     | Game file (source also has one) | path exists in game AND in source folder | no (default; see Q1) |
     | Missing | found nowhere | no, warning, import continues [decided] |
     | Bad path | allowlist refuses it | no, warning |
     | Not supported | extension outside allowlist | no, warning |
     | Not an image | `.blp` not starting `BLP1`/`BLP2`, `.dds` not starting `DDS `, size 0 | no, warning (see Q4) |
     | Too large | over cap (Q3) | no; for the model itself: import refused |
     | Replaceable | replaceable_id != 0 | not listed (or listed muted) |
     | Nested model | non-empty PRE1/ATCH path | no, warning |
     Dedupe destinations by lowercase key (two TEXS names differing only in case or slash = one file). The model row: destination
     `<model_folder>\<model_name>`; a model name that fails the allowlist is sanitised (disallowed chars -> `_`), since HiveWE picks
     that name, not the model.
   - Rename: `<stem>_2<ext>`, `_3`, ... until free on disk (case-insensitive) and among planned rows, and still valid (length).
     A renamed texture means the model copy gets `patch_texture_name` for EVERY TEXS entry with that key. A renamed model only changes
     its destination. Origin Map/Game: no copy at all; the object points at the existing path [mockup a-states r3].
   - `execute_import(plan, map_root) -> expected<ImportResult, ImportError>`, transactional:
     1. Re-check: map_root is a directory and not a reparse point is NOT required (user's own folder may be a link), but every
        component BELOW map_root on each destination must be a real directory or absent (GetFileAttributesW,
        FILE_ATTRIBUTE_REPARSE_POINT => refuse; MSVC `fs::symlink_status` reports junctions as `file_type::junction`, Needs
        verification, so use the attribute). A destination that exists as a directory: refuse. Absolute target path +
        `.hivewe-tmp` must be < 260 wchar (StormLib and older tools; hivewe-file-formats.md MAX_PATH notes).
     2. Stage: create missing folders (remember which were created), write each file to `<target>.hivewe-tmp` from bytes (model, with
        patches) or by chunked copy from the source, check size.
     3. Commit: Will copy / Rename -> `MoveFileExW(tmp, target, 0)` (no REPLACE_EXISTING: fails if a file appeared meanwhile, no
        TOCTOU overwrite). Replace -> first rename the old file to `<target>.import-old.hivewe-tmp`, then move the new one in.
     4. On any failure: remove staged temps, remove committed new files, move `.import-old` files back, remove folders this run
        created if empty. Report "No object was created. The N new files already copied were removed." [mockup a-states r2]
     5. On success delete the `.import-old` files. The object step runs only after step 5 succeeded [decided: failed copy => no object].
4. `ObjectIds` (new or inside an existing GL-free module): `next_sequential_custom_id(const slk::SLK&, optional<string_view> source)`
   moved out of object_editor.cpp unchanged (Object Editor calls the moved one). Plus `id_free_for_doodads(id)` = valid and in
   neither doodads_slk nor destructibles_slk.
5. `new_object_fields(kind, base_id, model_path, name, category) -> vector<pair<field, value>>` (pure) and
   `create_imported_object(TableModel&, slk::SLK&, base, id, fields)` = `table.addRow([&]{ slk.copy_row(base, id, true); for f:
   slk.set_shadow_data(f) })`, so the tree inserts the row already in the right category. Fields: `name`, `file` (destination with
   backslashes, `.mdx`), `numvar` "1", `category` (combo), `tilesets` "*", destructibles: the no-override values for `texid`/`texfile`
   (from the wc3-format-specialist note). Base row's other fields are kept [decided: pathing etc. copied from base].
6. UI (`ImportToMapDialog`, src/model_editor/, on top of the cpp-dev prototype now being built; layout A approved):
   - Toolbar "Import to Map..." and list menu entry (Ctrl+I, as mockup a-window). Disabled with tooltip: no model / failed load;
     `.mdl` ("Only .mdx can be imported. Use Save to MDX, then open that file.") [decided: .mdl after v1].
   - On click: refuse new/startup map with the a-states message box "Save the map first." [Save As..., Cancel]; Save As... runs the
     normal save-as entry point and does not continue the import automatically (simplest; Q-none, orchestrator call).
   - Kind radios: Files only (disabled for Map/Game origin), New doodad, New destructible. Start "Files only", then last used
     (QSettings key `model_import/kind`; QA uses its settings file) [decided]. Object form: Name (model stem, `_` -> space),
     Based on (combo; last used base per kind; first-time default from the format note), Category (from WorldEdit categories,
     default the base's), ID (next_sequential_custom_id; red + tooltip + Import off as in Object Editor when invalid or taken).
   - Model folder combo: `war3mapImported` plus existing top-level folders of the map; editable; validated.
   - File table: Path in map / Source / State / Action (Action column only when some row is "Other file"). Notes under the table as
     in a-dialog-clash. Footer: "N files to copy, X MB. Written to the map folder at once."; Import off when nothing to do and no
     object (a-states r4 "Everything is already in the map").
   - Import: re-check the map (same `Map*`, same `filesystem_path`, `hierarchy.map_directory` equivalent to it, not template), re-plan
     (files may have changed since the dialog opened; if the plan differs, show it and require a second click), execute, create the
     object, `map->world_undo.mark_changed()`, close, show the result strip (a-done): text + "Copy Script Path" (+ "Show in Object
     Editor" for objects -> `window_handler.create_or_raise<ObjectEditor>` then `select_id(Category::doodad|destructible, id)`).
   - Copy Script Path: destination with each `\` doubled [decided] (`war3mapImported\\Fire_FI105_Fireball.mdx`).
   - All message boxes go through one reporter that, under `--qa-offscreen`, logs instead of opening a box (silent-checks rule).
   - The import runs on the UI thread with a wait cursor (sizes are capped). Asset Manager, if open, is not refreshed (it has its
     own rescan; filed, not chased).

### 2.2 Seams for later work
- .wmpack: a `PackFileSource` implementing `ImportFileSource` (textures by TEXS name from the pack table; model bytes from the MODL
  entry). Nothing else changes.
- Merge MDXs (1220968384151977): call the dialog with `origin = Memory`, `model_bytes = merged.to_mdx(version)`, a source that finds
  nothing (merged models use game/map textures), Files only disabled or allowed as the user prefers there.

---------------------------------------------------------------------------------------------------------------------------------
## 3. Implementation briefs (in order; each one Sonnet cpp-dev run; build only with the Agent preset, lock file rules apply)

Every brief: read `.claude/rules/hivewe-cpp-modules.md`, `hivewe-file-formats.md`; UI briefs also `hivewe-qt-ui.md`,
`hivewe-rendering.md` and skill `hivewe-ui-development`. New modules go in `src/CMakeLists.txt`, tests in `tests/CMakeLists.txt`.
Tests never construct QApplication/QWidget. `.ixx` line endings: check with `git ls-files --eol`, use Edit.

### Brief 0 (before 4): wc3-format-specialist note (read-only, short)
Answer with sources: (a) the lowercase SLK column names and meta ids for doodad/destructible name, file, numVar, category, tilesets,
texID, texFile; (b) which texID/texFile values mean "no replaceable override" in WC3 and in `Doodads::get_mesh`; (c) a stock doodad
with no pathing texture, all tilesets, 1-variation-safe, as the first-time doodad base, and confirm Barrel (LTbr) as destructible
base; (d) whether the game loads `file` paths stored with `.mdx` (the World Editor usually stores `.mdl`); (e) whether SD 3.0.1 tries
.dds when a model names .blp (for the "Game files" probe).

### Brief 1: `MdxTexturePaths` + `MapImportPaths` (pure, no UI)
- Implement 2.1 items 1 and 2.
- Tests (new `tests/model_import_paths_test.cpp`):
  - scan: real fixture `tests/fixtures/` small MDX (reuse an existing fixture if one has TEXS; else build bytes by hand AND read the same
    bytes through `mdx::MDX` and assert equal texture lists); replaceable ids kept; HD-style multi-slot list.
  - damaged: no MDLX; TEXS size 267/269; TEXS past end; chunk size 0xFFFFFFFF; truncated header; name with no NUL in 260 bytes;
    two TEXS chunks; empty file. Each returns an error, never throws, never reads past the buffer.
  - patch: patched bytes differ only inside the one 260-byte field; re-scan reads the new name; 259-byte name ok, 260 refused.
  - validate: accept `FI105_fire01_1.blp`, `Textures\x.blp`, `war3mapImported\a.mdx`, `a/b.dds` (normalised). Refuse each:
    `..\x.blp`, `a\..\x.blp`, `a\.\x.blp` (one leading `.\` is stripped by the planner before validation, Q8), `C:\x.blp`, `\x.blp`,
    `\\srv\s\x.blp`, `x.blp:ads`, `CON.blp`, `con .blp`, `Lpt9.dds`, `CONIN$.blp`, `x.blp.` , `x.blp `, ` x.blp`, `a\\b.blp` (empty
    component), `WAR3MA~1.W3I`, `war3map.w3e`, `War3Map.LUA`, `scripts\war3map.lua`, `war3mapSkin.txt`, `sub\war3map.j`,
    `(listfile)`, `.git\config`, `x.hivewe-tmp`, `conversation.json`, `_hd.w3mod\x.blp`, non-ASCII `ö.blp`, 201-byte path, 9 levels,
    `x.tif` (Not supported), `x.exe`, `x` (no extension), NUL inside.
  - RED (cheap): first add one test asserting `ModelTextureSource` style containment alone would accept `CON.blp` and
    `WAR3MA~1.W3I` (documents why the allowlist exists), then the validator tests.
- Acceptance: `ctest --preset Agent -R "import paths"` green; no change to existing behaviour.

### Brief 2: `ModelImport` planner + `ImportFileSource` (no writes)
- Implement 2.1 item 3 `plan_import` with `FolderFileSource` and an injectable `MapLookup`; caps from Q3.
- Tests (`tests/model_import_plan_test.cpp`, temp folders under `std::filesystem::temp_directory_path()`, removed after):
  - FI105-like case: model + 18 plain-name BLPs in a folder -> 19 Will copy rows, model under war3mapImported, textures at root.
  - Same in map (identical bytes), Other file (different bytes) -> Rename default `_2`, then `_3` when `_2` exists too, rename
    respects case-insensitive matches and planned rows; Replace/Skip settable.
  - Game files via a fake lookup; game + folder both -> "Game file" not copied.
  - Missing; Bad path (`..\..\shared\glow.blp`, absolute, UNC); Not supported (`.tif`); Not an image (BLP named file with DDS bytes,
    0-byte file); Nested model (PRE1 path); replaceable rows excluded; duplicate names differing in case/slash -> one row.
  - Source-side hostility: a texture that is a symlink/junction in the model folder (create with `fs::create_symlink` /
    `create_directory_symlink`; if creation fails for lack of privilege, `WARN` and skip that check, printing that it was skipped),
    a texture name that is a directory, a 0xFFFFFFFF-size claim is impossible here but a file over the cap -> Too large.
  - Origin Map/Game -> no rows to copy; object path = the Hierarchy path given.
  - Model name sanitising: `Fire Ball (v2)ö.mdx` -> allowed chars kept, `ö` -> `_`.
- Acceptance: tests green; planner touches no file (assert folder listing unchanged before/after).

### Brief 3: executor (writes)
- Implement `execute_import` (2.1 item 3 steps 1-5). Windows calls through a small wrapper so tests can inject one failure
  (e.g. `ImportFileOps` with a "fail on Nth commit" test hook; production = real calls).
- Tests (`tests/model_import_execute_test.cpp`, temp map folders):
  - happy path: files appear with exact bytes; no `.hivewe-tmp` left; `Imports` listing (call `Imports::save` under
    `MapWriteCapture` with the temp folder as filesystem_path) now lists them and no temp/old file.
  - Rename: model bytes on disk equal source bytes except the patched TEXS fields; the renamed texture file exists; the user's
    existing file is byte-identical to before.
  - Replace: old content replaced; on injected failure after the replace, the old content is back.
  - Failure in staging, in the 1st commit, in the last commit: map folder listing and every byte equal to before (snapshot compare),
    created folders gone, no temp files.
  - A file appears at a Will-copy target between plan and commit -> commit fails, nothing overwritten, rollback.
  - Destination parent is a junction/symlink inside the map folder (create if privilege allows; else WARN skipped) -> refused before
    any write. Destination exists as a directory -> refused. Absolute path too long (deep temp folder) -> refused.
  - Read-only existing target with Replace -> clear error, rollback.
- RED: run the "file appears between plan and commit" test once against a version using `fs::rename` (overwrites) to show it fails,
  then the MoveFileExW version.
- Acceptance: tests green; never writes outside the temp map root (assert with a sibling sentinel folder).

### Brief 4: object creation (after Brief 0)
- Move `next_sequential_custom_id` to an exported GL-free module taking `const slk::SLK&` (Object Editor uses it; no behaviour
  change); add the both-tables free-id check; implement `new_object_fields` and `create_imported_object` (2.1 items 4-5).
- Tests: on SLKs built in the test (pattern of `tests/modification_tables_test.cpp`; stock `data/overrides` reads need the working
  directory caveat in hivewe-file-formats.md): fields set, `oldid` = base, numvar 1 even when base has 3, tilesets `*`, destructible
  texid/texfile per note, a base-equal value stays (set_shadow_data drops it: assert the effective value, not the shadow), id taken
  in the OTHER table -> refused, invalid ids (`L00`, `L0000`, `L-00`, `ÄB12`) refused, category unknown -> refused before insert
  (protects `categories.at`). Serialize with `save_modification_table` and re-load: the object and its fields round-trip and
  `find_unwritable_object_data`-style check finds nothing.
- Acceptance: Object Editor new-object QA hook (`--qa-object-new-check`) still passes.

### Brief 5: dialog wiring on the prototype (Qt)
- Replace prototype stubs with the planner/executor/object calls (2.1 item 6); refusal paths; QSettings last-used kind and base;
  result strip; Copy Script Path; Show in Object Editor; `mark_changed`; offscreen-safe reporter.
- QA script steps in `ModelEditor::run_qa_script` (in-process, no simulated input): `import-map <sandbox folder>` (loads a copy via
  `HiveWE::load_map` like `editor-map-change`), `import-open`, `import-kind files|doodad|destructible`, `import-field name|base|
  category|id|folder <value>` (calls the widget setters), `import-action <row> rename|replace|skip`, `import-dump` (rows, states,
  footer, Import enabled), `import-accept`, `import-cancel`, `import-clipboard` (logs clipboard text), `import-object <id>` (logs
  the row's fields from the table), `import-unsaved` (logs `has_changes_since_save` and `differs_from_saved_state`).
- In-process coverage required: every dialog path INCLUDING the accepted path for each kind; cancel writes nothing; startup-map and
  new-map refusal; `.mdl` disabled; Map- and Game-origin (Files only disabled, no copy); invalid/taken id disables Import; clash
  rename/replace/skip; failure rollback via the test hook (no object created); map changed via Save As between open and accept is
  refused.
- Acceptance: the QA script passes on a sandbox copy; designer screenshot of the real dialog matches layout A (gate 2 already
  handled by the prototype run).

---------------------------------------------------------------------------------------------------------------------------------
## 4. Acceptance cases for QA (qa-verifier, offscreen, sandbox map copies, Agent build)
1. Folder model with 18 plain-name BLPs, Files only: 19 files in the sandbox map at the planned paths, byte-identical; status bar
   "Unsaved changes"; after Save, war3map.imp lists all 19 and no `.hivewe-tmp`; reload lists them as map files.
2. Same model as New destructible (base LTbr): object L000 (or next free) in Object Editor custom tree under the chosen category,
   `file` = `war3mapImported\Fire_FI105_Fireball.mdx`, numvar 1; it appears in the doodad palette for any tileset; place it via an
   in-process hook and the viewport mesh is the imported model (not Invalidmodel, no base replaceable texture); Save + reload keeps it.
3. New doodad: same as 2 for doodads.
4. Import again: all rows "Same in map", Import disabled for Files only, enabled for a new object (pointing at existing files).
5. Clash: a different `FI105_fire01_1.blp` already in the map -> default Rename creates `FI105_fire01_1_2.blp`, the map's model copy
   names it (scan TEXS of the copied file), the original map file untouched.
6. Replace and Skip each behave per the dialog notes.
7. Missing texture: warning row, import completes, model copied.
8. Hostile model fixture (TEXS names: `..\..\evil.blp`, `C:\Windows\evil.blp`, `\\server\share\evil.blp`, `CON.blp`,
   `WAR3MA~1.W3I`, `war3map.w3i`, `scripts\war3map.lua`, `(listfile)`, `x.blp:stream`, a 259-char name, non-ASCII): every row
   "Bad path"; after Import the map folder listing and every war3map* file hash are unchanged except the allowed copies; nothing
   written outside the sandbox (sentinel sibling folder unchanged).
9. Damaged MDX (cut TEXS, wrong magic): Import disabled or refused with a message; nothing written.
10. Startup map and New Map: refusal message (logged), nothing written to data/test map (hash before/after).
11. Failure rollback hook: injected commit failure -> folder identical to before, no object, message text as a-states.
12. Game-tab and Map-tab models: Files only disabled; object points at the existing path; nothing copied.
13. Copy Script Path gives doubled backslashes.
14. Full `ctest --preset Agent` green; `--qa-object-new-check` still passes.
Truly user-only (after QA): load a map with an imported destructible in Warcraft III 3.0.1 (blocked until WarMash game testing is
done; then announced first).

## 5. What the reviewer must attack
- Any write path that does not go through the allowlist + reparse check + no-overwrite commit; any `fs::rename` used for a new file.
- Path normalisation order: validate AFTER slash normalisation and UTF-8 decode, compare case-insensitively, dedupe by key.
- 8.3 short names, device names with extensions and trailing spaces, `war3map` prefix bypass via `War3Map` or a subfolder,
  `war3mapImported` exception only as FIRST component.
- Rollback completeness: temps, committed files, `.import-old` restore, created folders; what happens if rollback itself fails
  (must report, never claim success).
- TEXS scanner bounds (u32 size arithmetic in 64 bits, overflow on `offset + size`), patch writes only inside the field.
- Re-plan at Import time; map identity re-check (Save As, map change, template).
- Object: id free in both tables; category validated before `addRow` (destructible `categories.at`); fields have meta ids; no
  inherited replaceable texture; Object Editor id generator behaviour unchanged after the move.
- No QMessageBox under `--qa-offscreen`; no exception escaping a slot (rule: it ends the program).
- `.string()` on paths (code-page throw) anywhere in the new code; `toStdString` into fs::path.
- Unsaved flag: `mark_changed` called only after a successful import, not on cancel.

## 6. Open questions (recommended default in brackets)
Q1 (user) A model's own folder has a texture whose path is also a game file (e.g. `Textures\GenericGlow1.blp`). Copying it would
   change that texture for everything in the map. [Do not copy; use the game file; the row says so.]
Q2 (user) Texture names with non-ASCII letters (e.g. `ö`) or `~`. [Refuse as "Bad path", not copied, warned; the model still imports.]
Q3 (user) Size limits. [Refuse a model over 256 MB; skip a texture over 128 MB with a warning; whole import over 1 GB refused.]
Q4 (user) A texture file that is not a real image (wrong header or empty). [Not copied, warned like a missing texture.]
Q5 (user) Nested models (particle emitter models, attachment paths) inside an effect. [Not imported in v1; listed as a warning row.]
Q6 (orchestrator) New object id must be free in both doodads and destructibles (stricter than the Object Editor). [Yes.]
Q7 (orchestrator) Save As... from the refusal box does not continue the import. [Yes, user clicks Import again.]
Q8 (orchestrator) Leading `.\` in a texture name: preview accepts it (contained_name); import destination [strip one leading `.\`,
   like the preview, then validate].
Q9 (format note) texID/texFile "no override" values; first-time doodad base; `.mdx` vs `.mdl` in `file`. [Per Brief 0.]
