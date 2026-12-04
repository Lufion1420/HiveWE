# HiveWE: build protected WarMash files through `wmprotect` (planning run, 2026-12-03)

Asana 1220968666340981 (HiveWE side of WarMash Protection 4, parent 1220968779397723). Track: Risky (passwords, external process, file replacement). Scope of the planning run: plan and designer input only, no code.

## Status (2026-12-04)

Planning done. The user approved the mockups in `designs/proposals/protected-build/` (gate 1) and the Qt prototype of the build window (step 5, gate 2) on 2026-12-03. The prototype is reviewed and QA-passed. Step 1 (detection and refusal on open) shipped 2026-12-03 in commit 478433f1, and step 2 (client logic module) the same day in commit ff7c21bb. Step 3 (process runner) shipped 2026-12-04 in commit 1d7bb9ca. Step 6 (build flow) shipped 2026-12-04 (6634a2d3 logic, 4a4e2327 dialog wiring). Step 7 shipped 2026-12-04 (7a 09f750a7, 7b ffb11f4f), tested with the stub packer only. Step 8 shipped 2026-12-04 (6f6b1e60), tested with the stub packer only. Step 9 (check with the real packer) is done in bff963cb (ctest 1056/1056, hook 126/0). Step 10 is open.

Still unverified:
- Loading a built map in WarMash or the game.
- Building with the release engine key.
- Map and output paths over 260 characters.

Minor leftovers from step 7:
- No "waiting" text while Build waits up to 30 s for another packer run.
- A doc comment in `hivewe.h` is misplaced above `open_warmash_build` (it belongs to `warmash_build_context`).

User decisions 2026-12-03 ("ok to all"):
- D1: maps in a VS Code project are refused for now.
- D2: hidden top-level files and folders and HiveWE temp files are skipped; a key, backup or protected file in the map folder blocks the build.
- D3: the test key is used until the real release key exists.
- D4: source backup is on by default, with its own password.
- D5: HiveWE may create the developer key and shows its fingerprint.

Proposed with the mockups and not objected to when the user approved them: a wrong key password empties all password fields; the build form scrolls on short screens; a "cannot build" reason shows inside the build window, not in a message box.

"Warn once" is protection decision 2 (not D2 above): when a map is signed by a different developer key, the game warns and the player confirms once. It is game-side (WarMash) behaviour, answered 2026-11-28 (ticket comment, relayed by a WarMash session). HiveWE builds nothing for it.

Sources (read only):
- Spec: `D:\Stuff\Warcraft_3_All_Assets\Projects\WarMash\docs\formats\protection.md`, cited `P:<line>` (state at WarMash `28031bd7`).
- Envelope: `...\WarMash\docs\formats\effect-pack.md`, cited `E:<line>`.
- Packer plan: `...\WarMash\.claude\plans\protection-2-packer.md` (slices 1 to 10 landed, slice 11 open).
- HiveWE code cited as `file:line` at `17f5c56e`.

## 1. Facts found

### 1.1 The packer image
- Exists now: `D:\Stuff\Warcraft_3_All_Assets\Projects\WarMash\wmprotect\build\jpackage\wmprotect\wmprotect.exe` (452,096 bytes, 2026-11-29 16:56; `app\`, `runtime\`; `runtime\release`: `JAVA_VERSION="21.0.12.1"`, `MODULES="java.base jdk.crypto.ec warmash.wmformat warmash.wmprotect"`). Built by `:wmprotect:packageApp` at WarMash `07e8ea70` (last `wmprotect/` change). `PackerVersion`: `VERSION = "0.0.0"`, `INTERFACE = 1`.
- It is a build output in the WarMash dev tree (git-ignored). No installer, no copy in the VS Code extension, no copy beside a packaged WarMash. Shipping it is open WarMash work ("release packaging", packer plan lines 243-267). Not checked here: running it (not needed for planning).
- Image facts that matter to HiveWE: `--win-console` launcher (has stdio), UTF-8 `activeCodePage` manifest, starts from Cyrillic and emoji folders (P:374, P:394; packer plan slice 10 QA). Qt/HiveWE as a caller was never tested (P:396).

### 1.2 How HiveWE should find it
Test Map today (read in `src/base/test_launch.ixx`):
- "Another program" is a user-chosen exe, checked with `is_exe_program` (`test_launch.ixx:414`: path must end `.exe`, so `.bat`/`.cmd` never run) and `program_exists` (absolute and a file, `:362`).
- The WarMash folder is recognised from those settings (`recognise_warmash`, `:641`; "Set Up WarMash" in Settings, `test_launch_dialogs.cpp:88`).
- The VS Code extension CLI is auto-detected from `extensions.json` (`find_extension_cli`, `:740`); node from PATH (`find_node`, `:683`).

Proposal (orchestrator call, see "Decisions"): one Settings value `WarMash/wmprotectPath`, shown in the build dialog and in Settings > Testing next to "Set Up WarMash".
- Auto-fill when empty: `<recognised WarMash folder>\wmprotect\build\jpackage\wmprotect\wmprotect.exe` if it is a file. Later, when release packaging ships the image somewhere fixed (for example next to a packaged WarMash or in the extension), add that location as a second candidate. No PATH search (a PATH hit can be anything).
- Allowlist, not filtering: absolute, drive-letter path without `;` (see `hivewe-core.md` "Starting external programs"; no UNC: a check on an offline UNC path blocks about 21 s, `hivewe-qt-ui.md`), `is_exe_program`, file name exactly `wmprotect.exe` (ASCII case-insensitive), file exists, and `--version --json` answers one JSON object with string `packerVersion` and integer `interface` equal to 1. Anything else: "not a usable wmprotect", nothing else is run.
- Interface rule: P:450 says only "callers refuse a packer below the number they need". A higher number means an incompatible change (P:450), so HiveWE refuses `interface != 1` with "This wmprotect is newer than HiveWE supports" (spec gap G4).

### 1.3 Commands HiveWE runs (P:400-410), all as `wmprotect.exe --stdin-args`
The only command-line argument is `--stdin-args` (P:383, P:449). stdin: line 1 = JSON array of strings (the argument list), UTF-8 without BOM, LF; then password lines in the fixed prompt order (P:345, P:406); HiveWE then closes stdin.

| Use | Argument array (line 1) | Password lines after it | stdout |
|---|---|---|---|
| version check | `["--version","--json"]` | none | one JSON object `{"packerVersion": "...", "interface": n}` (P:407) |
| build | `["pack", <staging folder>, <target .wmmap>, "--key", <key file>, "--project", <project file>, "--kind", "map", "--engine-key", "test"\|"release"]` plus `"--backup", <file.wmbak>` when on | key password; with backup: backup password, backup password again | `progress <done> <total>` lines (P:447) |
| details of a file | `["inspect", <file>, "--json"]` | none | one JSON object (P:462-488) |
| restore backup | `["restore", <file.wmbak>, <empty or missing folder>]` | backup password | nothing (P:410) |
| new developer key | `["keygen", "--out", <file.wmdevkey>, "--name", <display name>]` (`--name` only when not empty) | password, password again | the fingerprint |
| key fingerprint | `["fingerprint", <key file>]` | none | the fingerprint |
| new project file | `["project-init", <project file>, "--kind", "map"]` | none | (not specified; ignore) |
| optional check after build | `["verify", <target>]` | none | nothing (P:409) |

- HiveWE always passes `--kind map` with `--project`: a project file whose kind is `mod` then fails clearly with `kind_mismatch` (exit 1, P:524) instead of building a mod.
- `--engine-key release` is the default and fails today with exit 3 `no_release_key` before any password is read (P:379, P:428). Until the owner makes the release key, every build needs `test`, which prints exactly one `warning test_engine_key` (P:435).

### 1.4 Output contract HiveWE must handle
- Exit codes (P:412-431): 0 success; 1 usage (`usage`, `unsafe_argument`, `bad_stdin_args`, `stdin_bom`, `kind_mismatch`, `unsupported_kind`); 2 input; 3 key (`bad_key_file`, `wrong_password`, `no_release_key`, `password_eof`, `password_empty`, `password_mismatch`, `password_encoding`); 4 output (`output_exists`, `output_not_empty`, `output_failed`, `target_not_replaced`); 5 verification (reader codes, `not_protected`); 6 internal.
- Exit 1 with no `error ` line = the packer did not start (JVM or launcher failure, P:422). Any other exit code (for example after HiveWE killed it) = "stopped".
- stderr (P:446): LF lines; `warning <code>: <message>` any number; on failure exactly one `error <code>: <message>`; the JVM may print other lines. Parse only lines that start with `error ` / `warning `; the code is `[a-z_]+` up to the first `: `. Note the format differs from the extension CLI's `error: ` that `last_cli_error` (`test_launch.ixx:873`) parses: do not reuse that parser.
- stdout (P:447): `progress <done> <total>`, raw input bytes over both passes (total = 2 x input bytes), about 10 lines/s plus a last line with done == total that comes BEFORE the renames, so only exit 0 means success. JSON commands print one object and nothing else.
- Warnings (P:433-437): `test_engine_key` (show as a note), `empty_input` (cannot happen for a map, treat as failure-worthy note), `temp_file_left` (names a path: show it).
- Text is always UTF-8 (P:443). Decode as UTF-8 with replacement; never through the local code page.
- `inspect --json` (P:462-488): exit 0 also for refused files (`refusal`), 2 when the file cannot be read; fields after `refusal` are null when their check did not pass; for a non-protected file `protected: false`. `fileSize` may exceed 2^53 (read as u64).
- `restore` (P:503-513): folder empty or missing with an existing parent; `wrong_kind` (exit 5) before the password for anything not a backup; `output_not_empty` exit 4.
- Cancel (P:494-499): the caller kills the process; afterwards HiveWE may delete `<file name>.wmprotect-*.tmp` of its target and backup while no packer of its own runs; restore leaves `wmprotect-<16 hex>.tmp` and verified files (a rerun needs an emptied folder).
- Two renames (P:500-501): with `--backup` a kill or failure between the renames leaves new backup + old target and exit 4 `target_not_replaced`. HiveWE must say that plainly ("the backup was updated, the map file was not: it is in use, for example by WarMash").
- Concurrent runs are not coordinated (P:499): HiveWE allows one packer run at a time, app-wide.

### 1.5 Passwords
- Typed by the user in HiveWE's dialogs for each run: the developer key password (every build), the backup password twice (builds with backup; restore asks once), a new key password twice (keygen). Spec: stdin only, never an argument or file (P:345); never in the JSON argument line (P:292 of the packer plan).
- HiveWE never stores them (no QSettings, no file, no log, no QA log, no message text, no crash text), clears the fields after every run and when the dialog closes, keeps them in memory only until written to the pipe, then zeroes its UTF-8 buffer (`SecureZeroMemory`; QString copies cannot be wiped: best effort, documented).
- HiveWE checks before starting: not empty, no CR, LF or NUL, at most 1024 UTF-8 bytes, no lone surrogate (else the packer gives `password_empty` / `password_encoding`, P:455-458). Repeat fields compared in HiveWE first (the packer checks again, `password_mismatch`). NFC normalisation is the packer's job (P:345): HiveWE sends the text as typed.
- The child gets no `JAVA_TOOL_OPTIONS`, `_JAVA_OPTIONS`, `JDK_JAVA_OPTIONS` from HiveWE's environment: a user-set `-XX:+HeapDumpOnOutOfMemoryError` would write the passwords to disk, and the packer cannot prevent it (packer plan line 292).
- The stdin pipe must not leak to other processes HiveWE starts at the same time: see "Starting external programs" in `hivewe-core.md` (Asana 1220970633044765). A leaked read end of the password pipe lets another program read the passwords. Handled in step 3.
- Wrong password costs one PBKDF2 run (about 165 ms, P:350): no retry delay needed; the dialog stays open with the field marked and all password fields emptied.

### 1.6 Developer key and project id files
- Key file `.wmdevkey` (P:324-350): anywhere outside every project folder (P:346); the path is not secret and may be remembered in QSettings (`WarMash/devKeyPath`). The packer refuses a key inside its input (P:496) but only for the same file (hard link); HiveWE's input is a COPY of the map folder, so a key file inside the map folder would be copied and packed undetected. HiveWE must refuse a key file inside the map folder and refuse to build when the map folder contains any `*.wmdevkey` (see 1.8).
- Project file (P:515-525): `<map folder name>.wmproject.json` next to the map folder, outside it, for example `NCOW_Spell_Dev.w3x.wmproject.json` beside `NCOW_Spell_Dev.w3x\`. HiveWE computes this from `map->filesystem_path` (the map folder; strip the trailing separator, take its name, append `.wmproject.json`, place it in the parent). Created only by `wmprotect project-init` (P:523), never written by HiveWE. HiveWE may read it for display only (project id), with a capped SAX parse as `vscode_project.ixx` does; the packer is the validator.
- The VS Code extension and HiveWE share that file (P:519). The extension's protected build is not implemented yet (WarMash `.claude/plans/vscode-extension.md:123`).

### 1.7 Map load paths that need protected-file detection
Detection = the first 16 bytes: `WMPK`, u16 major 1, u32 flags bit 0 set (P:241-248, E:45-55). A file shorter than 16 bytes or without `WMPK` is not protected. `.wmbak` (kind SOURCE) and `.wmmap` (kind MAP) look the same in those 16 bytes; the kind is at offset 24 but the spec reserves everything past 16 bytes to `wmprotect inspect` for HiveWE (P:231): HiveWE asks `inspect --json` for the kind when a packer is configured, else uses the extension as a hint only.

The table is the state before step 1 (commit 478433f1), which added the refusal to the first two rows.

| Path | Code | Before step 1, with a protected file | Needed |
|---|---|---|---|
| Open Map (MPQ) | `HiveWE::load_mpq` (`hivewe.cpp:1130`, filter `*.w3m *.w3x`) then `open_mpq` (`:1147`) | `mpq.open` fails: "Opening the map archive failed. It might be opened in another program. Error Code n" (misleading) | sniff before `mpq.open`; filter adds `Protected WarMash files (*.wmmap *.wmbak)`; refusal box, restore offer for a backup |
| Map Protector, external source "file" | `MapProtector::on_source_browse_file_clicked` (`map_protector.cpp:238`), `prepare_source_path` | StormLib failure text | sniff in `prepare_source_path` (Qt-free seam, testable) with the same refusal text |
| Open Map (Folder), recent maps, startup map | `load_folder` (`:1090`), `open_recent_map` (`:1063`) | folders only, need `war3map.w3i` | none (a protected file is never a folder) |
| `.wmpack` effect packs (Model Editor, model folder textures) | `wmpack.ixx:676-680` | already refused with `encrypted` | none; reuse its wording only |
| Command line | `main.cpp` | no map argument besides `--resave <folder>` | none |
| Drag and drop | none found (`dropEvent` absent in `hivewe.cpp`) | | none |

### 1.8 What the build packs
- `run_sync_save_and_restore(temp, ProtectionOptions{})` (`protection_pipeline.ixx:138`) saves the in-memory map to a temp folder on the UI thread with RAII restore of `filesystem_path`, `name`, `hierarchy.map_directory` and the w3i fields (`save_restoring_state`, `:106`). `Map::save` first copies the WHOLE map folder recursively (`map.ixx:651-655`), then writes the map files; it also shows modal boxes (Lua syntax, kept-script warnings) and sets `script_compile_failed` (refused, `:176`).
- Ticket 1220746915086260 (no try/RAII in that save) is already fixed in the code (`save_restoring_state`, and `hivewe-file-formats.md` says so). Orchestrator: spot-check and close the ticket; no work in this plan.
- The packer packs every regular file of its input (P:376) and wants a clean staging folder from callers. A recursive copy of a map folder can contain `.git\` (whole source history), `.svn\`, `.vscode\`, editor leftovers, earlier `.wmmap`/`.wmbak` outputs, a `.wmdevkey`. Decided (D2): HiveWE stages from the temp save, leaving out hidden root files and folders (names starting with `.`) and `*.hivewe-tmp`; it refuses to build if the map folder holds a `*.wmdevkey`, `*.wmbak` or `*.wmmap` anywhere (names them; the user moves them out). Links: the packer refuses links in its input (`input_link`, P:376); `fs::copy` follows symlinks, so the staging copy has none, but a junction in the temp folder would still be refused: report `input_link` with the path.
- The build packs what is open in HiveWE now, including unsaved edits, and changes nothing on disk except the target and backup. The dialog says so. Not touched: the map folder, the project file (except a first `project-init` the user asks for), the key file.

### 1.9 Map types the build must exclude
- No saved folder (`map->filesystem_path` empty, New Map / blank fallback) and the bundled `data/test map` (`startup_map`, `hivewe-core.md` pitfall): refuse, "Save the map to its own folder first".
- Maps in a VS Code (`warcraft.json`) project (`vscode_project.ixx:367`): the project's script is built by the extension from its sources; the map folder's `war3map.lua` may be stale or missing. Decided (D1): refused for now.

## 2. Spec, packer and HiveWE gaps

| # | Gap | Blocks | Proposed handling |
|---|---|---|---|
| G1 | No WarMash can open the output yet: the engine reader (Protection 3) is not implemented, and the default `release` engine key does not exist (P:379). | End-to-end "the built map runs in WarMash"; not the HiveWE build itself | HiveWE acceptance stops at `wmprotect verify` exit 0, `inspect --json` fields, and, once slice 11 lands, the independent Python verifier decrypting with the test key and matching the staging folder byte for byte. Re-test when Protection 3 ships. |
| G2 | Packer slice 11 (independent verifier) still open. | Strong byte-level proof of HiveWE output | Until it lands: QA decrypts nothing; checks `verify`, `inspect`, entry count. |
| G3 | The packer image has no shipped location; only the WarMash dev build tree. | Users other than the owner | Auto-detect from the WarMash folder now; add the shipped location later (release packaging). |
| G4 | P:450 says refuse below the needed interface, nothing about above. | No | HiveWE refuses `interface != 1`. Ask WarMash to state "callers refuse any other number" or to define compatible additions. |
| G5 | No way to ask the packer whether it holds a release key, except running `pack`. | No | HiveWE handles `no_release_key` with a clear message. Ask WarMash for a `--version --json` field (for example `releaseKeyLine`, null when none). |
| G6 | Map and output paths over 260 characters, UNC: untested (P:396). | No | HiveWE QA measures them (acceptance R5 to R9). |
| G7 | The spec status line (P:3) still says no packer command uses the library. | No | WarMash docs fix; tell the WarMash session. |
| G8 | Inheritable pipe handles leak between HiveWE threads (Asana 1220970633044765). | Runner slice (passwords) | Done in step 3 (1.5). |
| G9 | `project-init` stdout is not specified. | No | Ignore its stdout; success is exit 0 and the file existing. |
| G10 | Packer follow-ups that touch HiveWE: no lock file for concurrent runs; killed `keygen` can leave a 0-byte or complete key with a nonzero exit (packer plan line 152). | No | One run at a time in HiveWE; never kill `keygen`; after a failed keygen, tell the user if a file now exists at the path. |
| G11 | Output extension: `.wmmap` appears only in the engine table (P:538) and test vectors; nothing for mods. | No | HiveWE builds maps only, writes `.wmmap`. |
| G12 | Map folder content packed by a plain copy (1.8). | Build slice | Staging rule D2. |

## 3. UI needed

Menus (both themes: Flat menu via `flat_chrome.cpp` `link`, old themes via a ribbon button, as Map Protector does at `flat_chrome.cpp:115`):
- Tools: "Build Protected WarMash Map..." (next to "Map Protector...").
- File: "Restore Source Backup..." (decision 4 = A).
- Settings > Testing: "wmprotect" path row with Browse and state line, under "Set Up WarMash".
- Open Map (MPQ) file filter: add `Protected WarMash files (*.wmmap *.wmbak)`.

### 3.1 Build dialog (modal to the main window, one at a time)
The form scrolls on short screens. The reason a map cannot be built shows inside this window, not in a message box. A wrong key password empties all password fields.

Fields, top to bottom:
1. Summary line: map name and folder; "Builds what is open now, including unsaved changes. Your map folder is not changed."
2. Packer: path (read only) + Browse + state ("wmprotect 0.0.0, interface 1" / error).
3. Project id: project file path + state: "Project id 3f2a...c9" / "No project file yet" + button "Create Project Id".
4. Developer key: key file path + Browse + "New Key..." + fingerprint once known (8 groups, from `fingerprint`).
5. Key password (masked).
6. Engine key: radio "Release (official WarMash builds)" / "Test (WarMash development builds only)" + hint line.
7. Output file: path + Browse (default `<parent of map folder>\<map name without .w3x/.w3m>.wmmap`).
8. Source backup: checkbox "Also write a password-protected source backup" + path + Browse (default same stem `.wmbak`) + password + repeat + one-line warning "Without the backup and its password, the protected file cannot be turned back into a map."
9. Buttons: Build (default), Close. During a run: Cancel replaces Build; fields disabled.
10. Status area: progress bar (percent from `done/total`), status text, warnings list.

Checks before Build is enabled (inline, no box): packer usable; project file exists; key file exists and is outside the map folder; key password filled; output and backup paths absolute, outside the map folder, not equal to each other, the key file or the project file; backup passwords equal and valid; map saved to its own folder and not the startup test map.

### 3.2 Other windows
- Keygen ("New Developer Key"): file path (default outside project folders, e.g. `Documents\WarMash Keys\<name>.wmdevkey`), display name (max 64 UTF-8 bytes, no control or bidi characters, P:217), password + repeat, text about two offline copies; result shows the fingerprint with "write this down".
- Refusal box on opening a protected file (two variants): map/unknown kind; backup kind with a "Restore..." button.
- Restore dialog: backup file, target folder (must be empty or new), password, confirmation text ("This writes the map's source files into the folder. Only your own backups can be restored."), progress (indeterminate: restore prints nothing), result with "Open Restored Map" when the folder holds `war3map.w3i`.

## 4. For the designer

Done: approved mockups are in `designs/proposals/protected-build/`. The list below is the brief they were drawn from.

Mock up in `designs/proposals/protected-build/` (process: `designs/README.md`; Flat Dark and Flat Light; QSS-expressible CSS only; HTML pages, rendered PNGs). Gate 1 = user picks a direction from the PNGs; gate 2 = Qt prototype screenshot. Do not invent fields beyond 3.1/3.2. Use realistic but fake values: map `NCOW_Spell_Dev.w3x`, path `D:\Maps\NCOW-Arena\NCOW_Spell_Dev.w3x`, project id `3f2a9c1e5b7d4a0f8e6c2b1a9d7f5e3c`, fingerprint `ABCD-EFGH-IJKL-MNOP-QRST-UVWX-YZ23-4567`, signer "Lufion".

States to draw (one frame each):

| # | Window | State |
|---|---|---|
| B1 | Build | Ready: everything valid, test engine key chosen, backup on, Build enabled |
| B2 | Build | Packer missing (path empty, "wmprotect not found. Choose wmprotect.exe or set up WarMash first.") and Build disabled |
| B3 | Build | Packer unusable: "This file is not wmprotect" / "This wmprotect is newer than HiveWE supports (interface 2)" |
| B4 | Build | No project file: "No project id yet" + Create Project Id button |
| B5 | Build | No developer key chosen: New Key button prominent |
| B6 | Build | Inline errors: backup passwords differ; output inside the map folder; key file inside the map folder |
| B7 | Build | Saving step: "Saving map to a temporary folder..." (busy bar) |
| B8 | Build | Packing at 42 %: progress bar, Cancel, fields disabled |
| B9 | Build | Cancelling: "Stopping wmprotect..." |
| B10 | Build | Success: output path, size, "Signed by Lufion (fingerprint)", note "Test key: only WarMash development builds open this file", buttons Show in Explorer / Close |
| B11 | Build | Wrong key password: field marked, all password fields emptied, message "The key password is wrong." |
| B12 | Build | Failure box: target in use ("The map file is in use, for example by WarMash. Close it and build again. Nothing was replaced.") |
| B13 | Build | Failure: `target_not_replaced` ("The backup was written, but the map file was not replaced because it is in use.") |
| B14 | Build | Failure: no release key ("This wmprotect has no release engine key yet. Build with the test key.") |
| B15 | Build | Failure: packer did not start / internal error (exit 6) with "Details" (last stderr lines, no passwords) |
| B16 | Build | Refused map: project map (D1) / unsaved New Map / map folder holds a `.wmdevkey` |
| K1 | New Developer Key | empty form |
| K2 | New Developer Key | done: fingerprint shown, "write this down, keep two offline copies" |
| O1 | Refusal box | protected map: "This is a protected WarMash map. HiveWE cannot open protected maps; open the map's source folder instead." |
| O2 | Refusal box | source backup: same + "Restore..." button |
| R1 | Restore | form filled, confirmation text |
| R2 | Restore | running (busy) |
| R3 | Restore | done: "Restored 4080 files." + Open Restored Map |
| R4 | Restore | wrong password / folder not empty |
| S1 | Settings > Testing | wmprotect row with OK state and with "not found" state |

Text rules: plain English, no codes unless in Details; never show a password; paths wrapped (QMessageBox label width rule in `hivewe-qt-ui.md`).

## 5. Implementation steps (briefs)

Every brief: read `.claude/rules/hivewe-cpp-modules.md`, `hivewe-qt-ui.md` (UI and process steps), `hivewe-file-formats.md` (steps 1, 6), skills `hivewe-repo-navigation`, `hivewe-ui-development` (UI steps); build only with the Agent preset, build lock in the scratchpad, never Release; tests never construct `QApplication`/`QWidget`; GUI checks through an offscreen `--qa-...` hook (`.claude/tools/ui-capture/README.md`); no game launch; never run Gradle in WarMash; QA uses a scratchpad COPY of the packer image; never use the user's real key, maps or passwords; no password in any log, test name or report. Estimates are total tokens including reading, builds and hook runs.

| # | Step | Model | Est. | Needs | Kind |
|---|---|---|---|---|---|
| 1 | Detection and refusal on open | Sonnet | 150k | nothing | logic + small wiring |
| 2 | `WmProtect` client logic module (Qt-free) | Sonnet | 220k | nothing | logic |
| 3 | Process runner with stdin passwords | Opus | 260k | 2 | logic (Win32) |
| 4 | Designer mockups | designer | 120k | this file | design (gate 1) |
| 5 | Build dialog Qt prototype | Sonnet | 150k | 4 approved | UI (gate 2) |
| 6 | Build flow: save, staging, pack, progress, cancel, results | Sonnet (Opus review) | 280k | 3, 5 approved | wiring |
| 7 | Packer setting, version check, project id, keygen | Sonnet | 200k | 3, 5 | wiring |
| 8 | Restore and restore offer on open | Sonnet | 180k | 1, 3, 5 | wiring |
| 9 | Coverage hook with the real packer copy | Sonnet | 250k | 6, 7, 8 | coverage |
| 10 | Docs, CHANGELOG, Asana | docs-keeper, release-manager | 40k | 9 | docs |

Steps 1, 2 and 4 can start together (one build at a time: 1 and 2 build in turn). Total about 1.85M tokens.

### Step 1 (Sonnet): detection and refusal (shipped 2026-12-03, 478433f1)
Brief: new Qt-free module `src/file_formats/wm_protected.ixx` with `std::optional<ProtectedSniff> sniff_protected(const fs::path&)` reading exactly the first 16 bytes (`WMPK`, major 1, flags bit 0; P:241-248). In `HiveWE::open_mpq` sniff before `mpq.open`; in `prepare_source_path` (Map Protector) sniff before StormLib. Refusal box O1 (kind unknown without packer) with the `.wmbak` extension as hint for O2 text (restore button comes in step 8). Add `*.wmmap *.wmbak` filter to Open Map (MPQ). Reuse one text helper.
Acceptance:
1. Unit tests: the vector files `encrypted_flag`/`encrypted_opaque` from HiveWE's effect-pack fixtures (if present) and a synthetic 16-byte header are protected; 15 bytes, `WMPK` major 2, flags 0, `WMPC` are not; a locked or missing file is "cannot read", not "protected".
2. `prepare_source_path` on a protected file returns the refusal text and writes nothing to the temp folder.
3. Offscreen hook: `open_mpq` on a protected file shows the refusal (captured in `qa_dialog_log`), the open map is unchanged, no unpack folder was asked or created.
4. A plain `.w3x` still opens (existing Open Map (MPQ) QA unchanged).

### Step 2 (Sonnet): client logic module (shipped 2026-12-03, ff7c21bb)
Deviations from the brief below and from the precondition list in 3.1:
- `check_build_paths` also refuses an existing target or backup that is not a protected WarMash file. `pack` replaces an existing target or backup of any kind, so this is the only guard.
- Output paths also refuse a trailing dot or space, streams and `\\?\`.
- An unknown but well-formed error code gets the exit code's text. The `pack` `output_failed` text says the map file is in use or cannot be written.
- A map next to a broken `warcraft.json` is refused like a project map.

Left to later steps: fingerprint parser, reading the project id, display name check, warning texts, zeroed UTF-8 password buffer.

Brief: Qt-free module `src/base/wmprotect_client.ixx` (no process start). Contents: argument-array builders for every command of 1.3; JSON writer for an array of strings (UTF-8, escapes `"` `\` and control characters, refuses a lone surrogate and U+0000, refuses a line over 1 MiB); password validation (1.5); stdout parser (`progress` with u64, done <= total, monotonic), stderr parser (`warning`/`error` lines, other lines kept as tail for Details, capped 8 KiB like `OutputTail`); exit-code plus error-code to user text table (every code of P:426-431 and the reader codes); `--version --json` and `inspect --json` readers with nlohmann SAX, depth and size caps (pattern `vscode_project.ixx`); packer location: auto-detect candidate from a WarMash folder, allowlist of 1.2; path rules: project file path from the map folder, default output/backup names, "inside the map folder" check (via `fs::weakly_canonical` + case-insensitive prefix on segments, junction-safe with `fs::equivalent` on ancestors), equality checks between target, backup, key, project file; staging filter (D2) as a pure function over a listing; refusal of startup map / unsaved map / project map (D1).
Acceptance:
1. JSON: Cyrillic, Japanese, emoji, `"`, `\`, trailing `\`, `&|<>^%!` and spaces round-trip through a test JSON parser to the same strings; lone surrogate and U+0000 refused; 1 MiB + 1 refused.
2. Every exit and error code maps to a text; unknown code and exit 1 without `error ` line give "did not start"; exit -1 / killed gives "stopped".
3. Parsers: `progress 5 10`, CRLF, junk lines, `progress 11 10`, negative, 20-digit overflow, `error bad_key_file: ...` among JVM lines, two error lines (last wins, logged), `warning temp_file_left: C:\x.tmp` path kept.
4. Version JSON: interface 1 ok; 0, 2, string, missing, extra trailing data, BOM, depth 1000 refused.
5. Packer allowlist: `wmprotect.bat`, `wmprotect.cmd`, `wmprotect.exe.`, `wmprotect.exe ` , `wmprotect.exe:stream`, `other.exe`, relative path, `\\server\share\wmprotect.exe` refused; `D:\Тест\🧪\wmprotect.exe` accepted.
6. Paths: output inside the map folder (also different case, `..`, trailing dot form), backup = target, target = key file refused; project file name for `D:\a\NCOW.w3x\` is `D:\a\NCOW.w3x.wmproject.json`.
7. Staging filter: `.git\`, `.vscode\`, `x.hivewe-tmp` left out; `sub\.keep` kept (only root dot entries); `*.wmdevkey`, `*.wmbak` or `*.wmmap` anywhere refuses.

### Step 3 (Opus): process runner (shipped 2026-12-04, 1d7bb9ca)
The core is the Qt-free `src/base/wmprotect_process.ixx`; `src/menus/wmprotect_process.{h,cpp}` is only the GUI-thread wrapper (the brief below put the runner there).

Brief: `src/menus/wmprotect_process.{h,cpp}` (pattern `test_launch_process.cpp`): starts `wmprotect.exe --stdin-args` with three own pipes (stdin write end kept by HiveWE, stdout and stderr read ends), `CREATE_NO_WINDOW`, `STARTUPINFOEX` + `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` so only these handles are inherited (G8), environment copy without `JAVA_TOOL_OPTIONS`, `_JAVA_OPTIONS`, `JDK_JAVA_OPTIONS`; a Job object with kill-on-close so HiveWE's exit ends the packer; writes the argument line and password lines (LF, UTF-8, no BOM) on the program thread, closes stdin, zeroes the buffer; reads stdout/stderr continuously with caps, delivers progress and the end (exit code, error, warnings, tail) to the UI thread; `cancel()` kills the process, waits for it, then deletes `<target>.wmprotect-*.tmp` and `<backup>.wmprotect-*.tmp` (exact pattern, only those two folders); one run at a time app-wide (a second start returns "busy"). Test double: extend `--qa-test-stub` (`main.cpp:82`) or a tiny stub exe that records its stdin and arguments to a file and prints scripted lines and exit codes.
Acceptance:
1. With the stub: argument line and password lines arrive byte-exact (Cyrillic, emoji paths; password with spaces and `"`); stdin closed after the last line; only `--stdin-args` on the command line.
2. A second child started by Test Map's `start_program` during a run cannot read the stdin pipe (handle not inherited: the stub lists its inherited handles or tries to read a known handle value).
3. Stub that prints 50 MB without pause: memory stays capped; UI thread stays responsive (hook measures event-loop latency).
4. Cancel during a run: process ended within 2 s, temp files matching the pattern removed, other files in those folders untouched; cancel on an already-ended process is harmless.
5. Environment: stub reports no `JAVA_TOOL_OPTIONS` even when HiveWE's own environment has it.
6. HiveWE quit during a run: the stub process is gone afterwards (Job object).
7. No password bytes in any captured log, stderr tail shown to the user, or QA output (sentinel scan).

### Step 4 (designer): mockups
Brief: section 4 of this file. Frames B1 to B16, K1, K2, O1, O2, R1 to R4, S1, Flat Dark and Flat Light. Stop for gate 1.

### Step 5 (Sonnet): Qt prototype of the build dialog
Brief: the real `WarMashBuildDialog` (Qt Designer `.ui` or code, as `test_launch_dialogs.cpp` does) with no logic behind Build, opened by a `--qa-...` capture hook in states B1, B4, B8, B10 under Flat Dark and Flat Light; screenshot with `.claude/tools/ui-capture/`. Stop for gate 2.

### Step 6 (Sonnet, Opus review): build flow (shipped 2026-12-04, 6634a2d3, 4a4e2327)
Brief: wire the approved dialog: precondition checks (2), save via `run_sync_save_and_restore(temp, ProtectionOptions{})` in a `QTemporaryDir` on the UI thread (refuse on `script_compile_failed`), build the staging folder (D2 filter; copy, not move), start `pack` through step 3, progress, cancel, result frames B10 to B15; on success optional `inspect --json` of the output for the "Signed by" line; temp folders removed in every path (RAII). The map's unsaved state must not change (`has_unsaved_work()` before == after).
Acceptance:
1. Hook with the stub packer: happy path; each failure exit/code maps to its frame; cancel; `target_not_replaced` text; `temp_file_left` path shown.
2. The map folder's bytes and file list are unchanged after a build (hash before/after), and `has_unsaved_work()` is unchanged.
3. The staging folder holds no root dot entries and no `*.hivewe-tmp`; a `.wmdevkey` in the map folder refuses before saving.
4. Startup test map, New Map without folder, project map (per D1) refused before any save.
5. A modal box from `Map::save` (Lua syntax) still leaves the build refused cleanly.

Notes still open:
- `on_thread_of` (step 3) has no test or caller; its `context` must outlive the Run and destroy it on its own thread.
- Not verified: a real app quit during a run (no test).
- The lock around the game launch in `play_test` is verified by reading only.
- UNC output, backup and key paths are allowed: keep their disk checks off the UI thread.

### Step 7 (Sonnet): setting, version check, project id, keygen (shipped 2026-12-04, 09f750a7, ffb11f4f)
Brief: Settings > Testing row; auto-detect (1.2); version check on a worker thread with a 10 s timeout (kill after); "Create Project Id" runs `project-init` and re-reads the file; "New Key..." dialog runs `keygen` (never killed by HiveWE; on failure checks whether a file now exists and says so); key path remembered; `fingerprint` shown.
Acceptance:
1. Stub: version interface 1 ok, 2 refused, garbage refused, timeout refused; result cached per exe path and modification time.
2. `project-init` refuses an existing file (exit 4 `output_exists`): HiveWE then just reads it.
3. Keygen: name over 64 bytes / control or bidi characters refused before start; password mismatch caught in HiveWE.
4. No password ever stored: QSettings keys listed after the hook contain only paths.

Added to step 7 after step 6 (2026-12-04):
1. The menu entry (section 3; no step had it, orchestrator call).
2. Open the window with `window_handler.create_or_raise` and `WA_DeleteOnClose`, so `close_all` drops it on a map change.
3. After a refusal that is not about the map, call `check_now()` again, else Build stays disabled until the window is reopened (`Flow::finished`).
4. Before the menu entry ships: an in-process hook for the developer key, output and backup Browse pickers.
5. Check that the parentless editors (Trigger, Object Editor), which a WindowModal dialog does not block, cannot start a save or map load during a build.
6. Not shown yet: the mockups' green "ok" lines (packer version, project id, key fingerprint) and the newer-interface frame B3b. wmprotect Browse, New Key and Create Project Id are inert.
7. Missing tests: the "first outcome stands" guard and `temp_unchecked`. The QA hook's Lua-syntax check may pass for the wrong reason on a non-UTF-8 code page (`qputenv` `TMP` with an emoji path; check the details for "syntax").

### Step 8 (Sonnet): restore (shipped 2026-12-04, 6f6b1e60)
Brief: File > Restore Source Backup; refusal box O2 "Restore..." button; `inspect --json` to confirm kind `source` before asking for a password (if the packer is not set, say so); confirmation; target folder empty or new (check before start; packer checks again); run `restore`; offer to open the folder (normal `load_map` path, through `confirm_map_replacement`).
Acceptance:
1. Stub: kind `map` refused before the password; `wrong_password`, `output_not_empty`, `auth_failed` give their texts; success offers Open.
2. Restore into a folder inside the currently open map's folder refused.
3. The open map is untouched until the user picks Open Restored Map and confirms.

### Step 9 (Sonnet): coverage with the real packer (shipped 2026-12-04, bff963cb)
The hook's use is in `.claude/tools/ui-capture/README.md`. The brief below is as planned.

Brief: a QA hook `--qa-wmprotect-check <sandbox>` that uses a scratchpad copy of the packaged image (path passed in; never the WarMash tree), a test-only developer key made by `keygen` in the sandbox with a sentinel password, `--engine-key test`, a sandbox copy of `data/test map` saved to its own folder. Runs: build with backup, `verify` exit 0, `inspect --json` (kind map, testKey true, projectId equals the project file), restore of the backup into a new folder and a byte compare with the staging folder, wrong password, held target (`target_not_replaced` / `output_failed`), cancel at about 50 %, all with Cyrillic and emoji folder names for map, output, key and packer image; a packer path over 260 characters; a hostile packer path (`.bat`, `&` in the folder name) refused before start.
Acceptance: all checks pass offscreen, no sound, no window focus; sentinel password absent from every file the hook and the packer wrote except inside encrypted outputs; temp files gone.

## 6. Acceptance cases (whole feature)

| # | Case | Expected |
|---|---|---|
| A1 | Build a saved map with backup, test key | exit 0; `.wmmap` and `.wmbak` exist; `verify` exit 0; map folder unchanged; map still unsaved/saved as before |
| A2 | Restore that backup | folder holds the staged files byte for byte; Open Restored Map loads it |
| A3 | Open the `.wmmap` via Open Map (MPQ) | refusal O1; open map unchanged; nothing written |
| A4 | Open the `.wmbak` | refusal O2 with Restore |
| A5 | Wrong key password | B11, no output, no temp file |
| A6 | Default release key | B14 before any password is read |
| A7 | Target open in another program | B12 or B13; target bytes unchanged |
| A8 | Cancel at 50 % | process gone, temp files removed, target unchanged |
| A9 | Key file inside the map folder / `.wmdevkey` in the map folder | refused before saving |
| A10 | Unsaved New Map, startup test map | refused before saving |
| A11 | Packer not set, `.bat`, `.cmd`, wrong name, interface 2 | refused, nothing started |
| R1 | Paths with `& | < > ^ % ! " ;` spaces and trailing dots in map, output, key and packer folders (those Windows allows) | reach the packer unchanged or are refused by HiveWE's path rules; never interpreted |
| R2 | Cyrillic, Japanese, emoji in every path | build and restore work |
| R3 | Argument line close to 1 MiB (long paths) | HiveWE refuses above 1 MiB before start |
| R4 | Packer path making the command line 32767 characters or more (`command_line_length`) | refused before start |
| R5 | Paths over 260 characters (map, output) | work, or a clear refusal (measure; G6) |
| R6 | UNC packer path | refused without blocking the UI |
| R7 | `QProcess`/`TerminateProcess` kill of the launcher | JVM ends too (measure; G6) |
| R8 | Password with spaces, quotes, non-ASCII, 1024 bytes; 1025 bytes; containing LF | first three pass; last two refused by HiveWE |
| R9 | Concurrent Test Map start during a build | its child cannot read the password pipe |

## 7. Decisions

User decisions D1 to D5 are answered: see Status at the top.

Orchestrator calls (overrulable): wmprotect path as a Settings value with auto-detect from the WarMash folder; refuse interface != 1; menu places (Tools / File); one packer run at a time; passwords never remembered, not even per session; close Asana 1220746915086260 after a spot-check.
