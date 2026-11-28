# Session handoff

Written 2026-11-29 (session 46 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator. Subagents: qa-verifier x2, planning x1 (Opus), designer x1, cpp-dev x2, reviewer x1 (Opus), release-manager x1, docs-keeper x1.
- Spawn count this session: 9 (resumes not counted). Main context at the end: over 215k tokens (limit for proposing a switch: 150k).

## Checks waiting on the user
Say what each one changes in plain words; the user wants quick, simple steps with files prepared for them.
1. VS Code project Test Map, real run (closes 1220983037699003). Start the Tools folder HiveWE.
   1. Settings, Testing: "Another program" set up for WarMash (if not: Set Up WarMash, folder `D:\Stuff\Warcraft_3_All_Assets\Projects\WarMash`, Java 21, Fill In, OK).
   2. Open Map Directory `C:\Users\mauri\Desktop\HiveWE_TestMapCheck\NCOW-project\NCOW_Spell_Dev.w3x`, Ctrl+T: WarMash opens with the Lua code active, no console window, no message box. Ctrl+T again while it runs: "still running" box.
   3. Close the game: no box.
   4. Add `local x = = 3` as the first line of `...\NCOW-project\src\main.lua`, Ctrl+T: box names `src/main.lua` line 1. Remove the line.
   5. Ctrl+T, close HiveWE while the game runs: the game keeps running.

Passed or decided, do not relist: preview views GIF comparison (user approved, 2026-11-28); Test Map message box mockups; WarMash keeps running after HiveWE closes; Test Map starts WarMash (Lua copy); Model Browser folder picker; Storm R2 effects by eye; preview views gates 1 and 2; model import gate 1 (layout A, all defaults; textures come along; our own format later); Test Map `.exe` only; hover text; effect pack defaults; VFX Sandbox (recent files, dragging a bar moves "Remove at", target middle and caster 500 west); less Opus adopted; Magos check dropped; Asana column order.

Deferred by the user (do not relist): Asset Manager bulk-delete test, old-save script spot-check, former checks 6 to 15 of session 38, every Warcraft III load check until WarMash testing is done, and the World Editor save that shows which type byte it writes for item Equipment/Tag and unit Occlusion.

## State
- Shipped 03c80579 (1220983037699003 VS Code project Test Map): review APPROVE, QA PASS, ctest 756/756, deployed to the Tools folder. Ticket OPEN in the Roadmap column until check 1 passes. CI run 46201707718 was in progress: check it. CI run 46193140531 (4b0836e8) passed. Leftovers 1220985301974662 (Backlog). Mockups committed 84863146.
- WarMash extension 0.3.0 is installed (warmash-vscode 1ae5c3b). It adds `run --map` and exit codes 1/3/4; HiveWE uses `--project` and treats every code except 0 and 2 as a failed run.
- Preview views 1220963821078869 CLOSED (pictures in `designs/references/storm-r3-compare/`, uncommitted). Not verified: HD, WarMash itself. Leftovers 1220971180496128. `designs/current/` baseline for the Model Editor is still NOT refreshed (one `designer` run). Prototype captures in `designs/proposals/storm-preview-views/prototype/` are untracked.
- Model import 1220970799990460: mockups committed (3852ad6a), next is the gate 2 Qt prototype.
- Effect packs 1220963798776370: format note `.claude/plans/wmpack_reader.md`; no code. Re-read WarMash `docs/formats/effect-pack.md` (amended in 21f4c325) before step 2.
- Asked VFX session `model-conversions-wip-d3` about the kunai effect's red-orange puff and told it the comparison findings; no answer yet.
- VFX Sandbox 1220917410779541: source ONLY in the local git stash "vfx-sandbox gate-2 prototype" (24 files; do not drop it). Expect merge work in `main.cpp`, `hivewe.cpp`, theme, CMake and now `model_editor` files; its `--qa-open-dialog vfx-sandbox` name still has to go into the ui-capture README. The "model-browser gate-2 prototype" stash is obsolete, left in place.
- `tools/stop-guard.ps1` does not list the 150k stop condition (a hook script, left unchanged).
- NCOW fix from session 35 still uncommitted in the user's own repos on purpose (`SasukeHebi.lua` sound path).
- Untracked `qa-*.png` and `map-protector-flat-*.png` in `designs/current/`, `designs/references/` and stray `512684032` stay uncommitted on purpose.

## Next step
Model import 1220970799990460 "Model Browser: import a previewed model into the open map": move it to "Next up"; first step is the gate 2 Qt prototype. First check CI run 46201707718, and close 1220983037699003 if the user passed check 1. Then effect packs 1220963798776370, then VFX Sandbox (stage 1 1220934951315968), then the rest of the Roadmap column.

## Backlog only, not next steps
Asana "Backlog" and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-11-28): preview views GIF comparison approved. VS Code project Test Map: the extension ships its command line and HiveWE finds the installed extension (no new setting); Warcraft III preset on a project map unchanged; no `-nolog`; a late failure shows a box; mockups approved.
Orchestrator (2026-11-28, user may overrule): unmocked warcraft.json errors reuse the mocked wording (not an object = "no mapdir", too deep = "not valid JSON", over 1 MiB = "It cannot be read: It is larger than 1 MiB.").
User (2026-11-28, "order ok"): preview views, then VS Code project Test Map, then model import, then effect packs.
User (2026-11-28): less Opus (rules in HARNESS.md); measure session context and propose a switch from about 150k.
User (2026-11-28): Test Map starts `.exe` only for now. Asana columns stay as they are. Preview views: framing margin kept, Arrow/Figure toggles do not re-frame.
Orchestrator (2026-11-28, user may overrule): Test Map starts `.exe` with no cmd.exe escaping; effect-pack test files are copied into the repo and pack tables are read in a stream.
User (2026-11-28): Test Map settings layout A; billboard fix does not apply to the map view yet; send VFX messages to one of the two VFX sessions only.
User (2026-11-28): roadmap focus is WarMash compatibility and formats, Storm VFX plus model browser/viewer/editor, and map encryption; "Next up" holds only work in progress.
User (2026-11-28): keep fixing bugs in features they never mentioned, without asking first.
Relayed by WarMash sessions, not confirmed here (2026-11-28): protection decisions 1 = WarMash key only in official builds (for now), 2 = warn once for another signer, 3 = key handover waits for the server layer, 4 = HiveWE restores the developer's own source backup after confirmation, shipped files stay closed; spec agreed (WarMash 21f4c325), HiveWE must call the packer with `--stdin-args`.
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
Session 46: 9 spawns (budget 8 to 10). Closed preview views and shipped VS Code project Test Map in about 1 h 45 min. Rejections 0, QA failures 0, defects found after approval 0 so far (model-split guard: 1 of 5 shipped tasks). Subagent minutes (tokens): GIF QA 39 (546k, over limit), planning Opus 8 (149k), designer 3 + 3.5 (142k), cpp-dev 20 (253k) and 28 (290k, over the 250k limit), reviewer Opus 3.6 (105k), QA 8.5 (224k), release 0.4 + 0.4, docs 1.1. Causes: Test Map code waited about 30 min for the GIF QA to release `build/Agent`; main context passed 150k from a long plan returned and rewritten as a spec, many WarMash peer messages and picture checks. Accepted (HARNESS.md): planning writes a spec file and returns 30 lines; large visual comparisons capped or split. Open question to the user: may a capture-only QA run use a copy of the app so the next build can start (changes the build lock rule)? No review, test or QA step removed. Kept: mockups and user checks handled while agents ran; first-round hook coverage (no fix round).

## Scratch
All may vanish. `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\d6ad9bc7-f03f-4add-97d5-c211a93c0945\scratchpad` (`tm-project-spec.md`, `tm-project\hookshot.ps1` Test Map hook runner, `qa-tmproj` evidence). Earlier, under `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a`: `b7c522c2-c9bc-4163-ad08-8f8bfad76cc6\scratchpad` (`protoshot.ps1`, `steps-mouse.txt` Model Editor hook runner), `76b34cfd-066c-47b8-88e0-1a052b3562cf\scratchpad` (`tm\tmrun.ps1`, `r4\wmpack_ref.py`, `r4\real.jsonl`), `bff5ffb1-69f2-4028-a16e-c8d3be39a1a3\scratchpad` (`r2_note.md`, `r3` HD stock models), `d6918d91-0260-46ae-b7be-1e207f645b9e\scratchpad\qa-mb\stock-models` (702 SD units), `c2da2c4f-fdbc-4824-8512-571bf1879b9b\scratchpad\repro\NCOW_Spell_Dev.w3x` and `...\stock`. User check copies: `C:\Users\mauri\Desktop\HiveWE_TestMapCheck` (`NCOW-project` for check 1, `TestMapCheck.w3x`, `NcowCheck.w3x`; the user may delete them after check 1).
