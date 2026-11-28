# Session handoff

Written 2026-11-28 (session 44 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator. Subagents: designer x1, cpp-dev x3, wc3-format-specialist x1 (Opus), reviewer x1 (Opus), qa-verifier x1, release-manager x1, docs-keeper x1.
- Spawn count this session: 9 (resumes not counted).

## Checks waiting on the user
Say what each one changes in plain words; do not use ticket labels alone. The user wants quick, simple steps with files prepared for them.
1. Import mockups (`designs/proposals/model-import/`): layout A picked; defaults open. Reply "defaults" or name changes: starting choice "Files only" then last used (barrel / non-pathing prop as base); rename on same name with different content; textures at the path the model names; missing texture warns but imports, failed copy creates no object and removes new copies; version 1 without multi-import, `.mdl` and non-texture extras; Copy Script Path doubles backslashes.
Passed (do not relist): Test Map starts WarMash (second try, Lua copy; no project code, as expected). First try crashed in WarMash on `BlzCreateItemWithSkin` (their fix planned, ticket 1220971049661618).
2. Decision: should Ctrl+T also be able to start a `.bat` file such as WarMash's `welaunch.bat` (builds from source, then runs)? Default: no, `.exe` only.

Deferred by the user (do not relist): Asset Manager bulk-delete test, old-save script spot-check, former checks 6 to 15 of session 38, every Warcraft III load check until WarMash testing is done, and the World Editor save that shows which type byte it writes for item Equipment/Tag and unit Occlusion.

## State
- Shipped c0ed456b: 1220968779948100 Test Map can start another program such as WarMash. Review APPROVE (after one REJECT), QA PASS, ctest 711/711, `--qa-test-map-check` 173 PASS, deployed to the Tools folder. CI run 46185493554 was in progress when this was written: check it first. CI run 46174344176 (5f11415) passed. The Settings and Set Up WarMash baseline in `designs/current/` is refreshed.
- Storm preview views 1220963821078869: gate 1 approved (layout A), mockups in `designs/proposals/storm-preview-views/` (0c65f10). No code. In the Roadmap column.
- Effect packs 1220963798776370: format note `.claude/plans/wmpack_reader.md`. No code. WarMash loads packs now (be8e2dc5); re-read "Engines" in its `docs/formats/effect-pack.md` before step 2.
- Filed: 1220970633044765 (offline network path stalls Settings, handle inheritance, Settings window leak, no inline warning for non-`.exe`).
- Protection draft: all four owner decisions answered in the WarMash session (relayed). A new WarMash session (warmash-cf) was told HiveWE knows of no objection to marking it agreed, without a re-read; it is checking Unicode paths through the jpackage launcher and will send the result. Cross-session addresses go stale: use ListAgents.
- VFX Sandbox 1220917410779541: source ONLY in the local git stash "vfx-sandbox gate-2 prototype" (24 files; do not drop it). Expect merge work in `main.cpp`, `hivewe.cpp`, theme and CMake files, more since c0ed456b; its `--qa-open-dialog vfx-sandbox` name still has to go into the ui-capture README. The "model-browser gate-2 prototype" stash is obsolete, left in place.
- Not verified: any game, WarMash or World Editor load; eye comparison of the Storm effects against WarMash; native file and folder pickers; Object Editor model grid; merge export loading in the SD game.
- NCOW fix from session 35 still uncommitted in the user's own repos on purpose (`SasukeHebi.lua` sound path).
- Untracked `qa-*.png` and `map-protector-flat-*.png` in `designs/current/`, `designs/references/` and stray `512684032` stay uncommitted on purpose.

## Next step
1220963821078869 "Storm VFX R3: preview views, ground grid and size figure": move it to "Next up"; first `cpp-dev` step is the Qt prototype of layout A for gate 2 (screenshot, then the user approves). Account for the camera field-of-view finding in the ticket comment. Defaults approved: four flat (orthographic) views with hand orbit returning to perspective; Game and Front from +X, Side with forward right, Top with forward down; grey-green default with dark grey and grey in the list; grid, arrow, figure on, one remembered setting; figure stays screen-left; no ground ring. While the prototype waits for approval, effect pack step 1 (pure reader, 1220963798776370) is independent but shares the CMake files, so plan the commit order. Then VFX Sandbox 1220917410779541 (stage 1 1220934951315968), then the rest of the Roadmap column.

## Backlog only, not next steps
Asana "Backlog" and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-11-28, session 45): Model Browser folder picker passed (confirmed earlier; do not relist). Storm R2 effects approved by eye. Magos check dropped. Asana columns stay as they are (Backlog far right; do not ask again). Test Map hover text becomes "Save and test the map". Effect pack defaults accepted. VFX Sandbox: "Composition" lists recent files; dragging a bar moves "Remove at"; target in the middle, caster 500 west.
User (2026-11-28, session 45): new feature 1220970799990460, import a previewed model into the open map (doodad, destructible or files only).
User (2026-11-28, session 45, "order ok"): preview views 1220963821078869, then VS Code project Test Map 1220983037699003 (wait for the WarMash slice 5 commit hash), then model import 1220970799990460 (after mockup approval), then effect packs 1220963798776370. Test Map on `NCOW_Spell_Dev` runs without project code until 1220983037699003 ships.
User (2026-11-28): Test Map Qt prototype approved with its defaults (native message boxes; relative paths count as not found; outer quotes stripped; full Java version; "Java version unknown." keeps Fill In enabled; Java search JAVA_HOME and Program Files only).
User (2026-11-28): Storm preview views layout A approved with all defaults.
Relayed by WarMash sessions, not confirmed here (2026-11-28): protection decisions 1 = WarMash key only in official builds (for now), 2 = warn once for another signer, 3 = key handover waits for the server layer, 4 = HiveWE restores the developer's own source backup after confirmation, shipped files stay closed; HiveWE and WarMash working together comes first.
Orchestrator (2026-11-28, user may overrule): Test Map starts `.exe` only, no cmd.exe escaping; effect-pack test files are copied into the repo and pack tables are read in a stream.
User (2026-11-28): Test Map settings layout A; billboard fix does not apply to the map view yet; send VFX messages to one of the two VFX sessions only.
User (2026-11-28): roadmap focus is WarMash compatibility and formats, Storm VFX plus model browser/viewer/editor, and map encryption; "Next up" holds only work in progress.
User (2026-11-28): keep fixing bugs in features they never mentioned, without asking first.
Orchestrator (2026-11-28): old Map Protector bugs are not in the roadmap, because the new protection uses a different container (user may overrule).
User (2026-11-24): no Warcraft III launches until the user says the WarMash game tests are done.
User (2026-11-24): never ask the user to close HiveWE or assume it is open; check `Get-Process HiveWE`.
User (2026-11-24): keep working across tickets without waiting for "continue".
User (2026-11-24): redeploy to the Tools folder after every QA-PASS commit without asking; skip only if HiveWE runs and say so.
User (2026-11-24): move done tickets to "Done — shipped".
User (2026-11-24): hand off when context is high; offer it after a large ticket ships, before starting the next.
User (2026-11-25, twice): after a denied combined build command, chose "run steps separately". Not a standing approval: ask again if it happens.
User (2026-11-25): the WarMash script is the allowed standing method for game load checks; no retry chains. It may take window focus on announced runs.
User (2026-11-25): manual testing is deferred; map defects the agent can fix at the source are fixed, not handed back.
User (2026-11-25): keep `security-guidance` and `i-have-adhd` on; unused plugins and skills off per project.
User (2026-11-25): the full map sweep may be skipped under the three conditions in HARNESS.md.
User (2026-11-25): evaluate context size in main session and subagents in the retrospective.
User (2026-11-26): automated checks must make no sound; hidden or offscreen test windows never get simulated input.
User (2026-11-26): remove the `.codegraph` index. (A codegraph MCP server still connects; do not use it.)
User (2026-11-26): Export MPQ after a failed script generation still exports, with a warning.
User (2026-11-26): VFX Sandbox: one merged ticket, timeline playback, all per-effect settings, custom and stock sources with an easy filter, save setups then Lua copy; layout A; Save and Open with a folder picker; caster and target models chosen by the user; per-effect end "After animation" or "Remove at"; Qt prototype approved.
User (2026-11-27): Model Editor renderer first, map instances later; WarMash rules define "correct"; WarMash code for facts only; a texture next to the model beats same-named game or map files; particle bugs filed, not fixed.
User (2026-11-28): model browser layout A, `_` folders hidden behind a checkbox, remembered settings, old pop-up leaves the Model Editor, Object Editor picker unchanged.
Orchestrator (2026-11-28): HD "None" layers no longer discard low alpha; an undecodable map or game texture shows the placeholder and a log line.
Orchestrator (2026-11-26): ribbons: no drawing in version 1. VFX Sandbox is built in 6 stages; the menu entry appears only in the last.
Orchestrator (2026-11-26): unknown object fields are kept as raw records; `war3mapPostProcessing.txt` counts as a map file; a Lua syntax error keeps the previous `war3map.lua`; Trigger Explorer drag and drop stays off; Export MPQ shows a success message and refuses a read-only target.
Orchestrator (2026-11-25): backups cover the files Save can change and never block a save; Save As refuses a folder that holds files; the script is kept whenever wtg or wct is missing; in the Asset Manager an uncertain reference counts as used.
Orchestrator (2026-11-24): an unreadable trigger or script file refuses the map; new object ids are exactly 4 ASCII letters or digits; unsafe MPQ entry names are refused; `--resave` exit 5 means objects were dropped (exit 3 wins).

## Retro
Session 44: 9 spawns (budget 8 to 10). Shipped Test Map in about 2 h including two user approvals, plus preview-views gate 1 and the pack format note. Subagent minutes (peak tokens): designer 6 (195k), cpp-dev prototype 23 + launch module 8 (293k), format note 12 (191k), cpp-dev wiring 28 + hooks 12 (379k, over the 350k limit after a resume at 329k), cpp-dev fix 10 (133k), review 3 + 1 + 0.5 (119k), QA 15 + 3.5 stopped + 8 (279k), release 1 (52k), docs 1 (94k). No build-lock waits. Causes of two extra rounds: batch-file command injection found only by the NEEDS_HOOK checks (the first brief had no hostile launch tests), then a character filter instead of an allowlist; QA ran 3.5 min on a diff the 50-second re-review rejected. Accepted (in HARNESS.md): hostile-input launch tests and allowlist in the first brief; short re-review before QA in small fix rounds. Quality: no review, test or QA step removed; the extra rounds caught a real security bug. Kept: independent work during approval waits (launch module, format note), parallel mockups. Main context was high: several images and long reports.

## Scratch
`C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\76b34cfd-066c-47b8-88e0-1a052b3562cf\scratchpad` (may vanish; `tm\tmrun.ps1` Test Map hook runner, `qa`, `r4\wmpack_ref.py`, `r4\real.jsonl`). Earlier, under `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a`: `bff5ffb1-69f2-4028-a16e-c8d3be39a1a3\scratchpad` (`r2_note.md`, `r3` HD stock models), `d6918d91-0260-46ae-b7be-1e207f645b9e\scratchpad\qa-mb\stock-models` (702 SD units), `c2da2c4f-fdbc-4824-8512-571bf1879b9b\scratchpad\repro\NCOW_Spell_Dev.w3x` and `...\stock`.
