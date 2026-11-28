# Session handoff

Written 2026-11-29 (session 47 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator. Subagents: cpp-dev x1, planning x1 (Opus), docs-keeper x1.
- Spawn count this session: 3. Main context at the end: about 150k tokens (limit for proposing a switch: 150k).

## Checks waiting on the user
Say what each one changes in plain words. Put checks in the LAST message of the turn (the user did not see a list posted before tool calls).
1. Model import window approval (gate 2). Pictures in `designs/proposals/model-import/prototype/`: `a-window-flatdark.png`, `real-dialog-flatdark.png`, `a-dialog-destructible-flatdark.png`, `a-done-flatdark.png`. Reply "approved" or what to change.
2. A texture that is both in the model's folder and a game file (e.g. `Textures\GenericGlow1.blp`). A (recommended): identical = use the game file; different = copy the folder's version under a new name used only by this model. B: copy to the same path (changes that texture everywhere in the map). C: never copy, use the game file (the model may look different from the preview).
3. Defaults used unless the user objects: texture names with non-English letters or `~` are listed as "Bad path" and not copied; a model over 256 MB is refused, a texture over 128 MB skipped, a whole import over 1 GB refused; a broken or empty texture is skipped with a warning; models loaded by effects (particle models, attachments) are not imported in version 1; the model folder box is editable and lists the map's folders; the result strip stays until closed or the next import; Game/Map tab models cannot use "Files only", so New doodad is preselected and not remembered; "Save As..." in the "Save the map first" box does not continue the import.

Passed or decided, do not relist: VS Code project Test Map real run (all passed, 2026-11-29, ticket closed); capture-only QA runs may use a copy of the app (yes, 2026-11-29); preview views GIF comparison; Test Map message box mockups; WarMash keeps running after HiveWE closes; Test Map starts WarMash (Lua copy); Model Browser folder picker; Storm R2 effects by eye; preview views gates 1 and 2; model import gate 1 (layout A, all defaults; textures come along; our own format later); Test Map `.exe` only; hover text; effect pack defaults; VFX Sandbox (recent files, dragging a bar moves "Remove at", target middle and caster 500 west); less Opus adopted; Magos check dropped; Asana column order.

Deferred by the user (do not relist): Asset Manager bulk-delete test, old-save script spot-check, former checks 6 to 15 of session 38, every Warcraft III load check until WarMash testing is done, and the World Editor save that shows which type byte it writes for item Equipment/Tag and unit Occlusion.

## State
- Model import 1220970799990460 (in "Next up"): gate 2 Qt prototype built, UNCOMMITTED in the working tree (new `src/model_editor/import_to_map_dialog.*`, `model_editor_import.cpp`, `model_import_bar.*`, plus changes in `model_editor`, `model_browser_panel`, `hivewe`, themes, `src/CMakeLists.txt`, ui-capture README). Agent build, ctest 756/756. Do not commit or deploy it alone: Import reports success but writes nothing. Waiting on check 1.
- Plan (Risky track): `.claude/plans/model_import_plan.md` (five Sonnet steps, format-specialist check before step 4, acceptance cases, reviewer attack list). Fold the answers to checks 2 and 3 into it. Prototype hook runner: scratch `proto\importshot.ps1`.
- Shipped 03c80579 (VS Code project Test Map), user check passed, ticket closed. CI run 46201707718 was still in progress: check it. Leftovers 1220985301974662 (Backlog).
- 5b2b3fdb: capture-only QA runs may use an app copy. The matching ui-capture README line is still uncommitted (same file as the prototype hooks).
- Preview views 1220963821078869 closed (pictures in `designs/references/storm-r3-compare/`, uncommitted). Not verified: HD, WarMash itself. Leftovers 1220971180496128. `designs/current/` baseline for the Model Editor is still NOT refreshed (one `designer` run).
- Effect packs 1220963798776370: format note `.claude/plans/wmpack_reader.md`; no code. Re-read WarMash `docs/formats/effect-pack.md` (amended in 21f4c325) before step 2.
- Asked VFX session `model-conversions-wip-d3` about the kunai effect's red-orange puff; no answer yet.
- VFX Sandbox 1220917410779541: source ONLY in the local git stash "vfx-sandbox gate-2 prototype" (24 files; do not drop it). Expect merge work in `main.cpp`, `hivewe.cpp`, theme, CMake and `model_editor` files; its `--qa-open-dialog vfx-sandbox` name still has to go into the ui-capture README. The "model-browser gate-2 prototype" stash is obsolete.
- `tools/stop-guard.ps1` does not list the 150k stop condition (a hook script, left unchanged).
- NCOW fix from session 35 still uncommitted in the user's own repos on purpose (`SasukeHebi.lua` sound path).
- Untracked `qa-*.png` and `map-protector-flat-*.png` in `designs/current/`, `designs/references/`, the prototype captures and stray `512684032` stay uncommitted on purpose.

## Next step
Model import 1220970799990460: with the user's answers to checks 1 to 3, apply prototype changes if any, then implement per `.claude/plans/model_import_plan.md`. Then effect packs 1220963798776370, then VFX Sandbox (stage 1 1220934951315968), then the rest of the Roadmap column.

## Backlog only, not next steps
Asana "Backlog" and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-11-29): capture-only QA runs may use a copy of the app (recorded in guardrails "Builds").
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
Session 47: 3 spawns. Closed the Test Map ticket; model import prototype and plan ready in about 30 min wall-clock. Rejections 0, QA failures 0, no code shipped (model-split guard unchanged: 1 of 5). Subagent minutes (tokens): prototype cpp-dev 26 (440k, over the 250k limit), planning Opus 7.4 (210k), docs 0.8 (68k). Cause: the prototype brief asked for every state in all four themes (88 captures). Proposal for `docs-keeper`: gate 2 prototype captures in Flat Dark and Flat Light only; QA still views all four themes, so no check is removed. The user missed a check list posted before tool calls (rule exists: put it in the last message). Kept: planning ran beside the prototype.

## Scratch
All may vanish. `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\c74dd8a2-3159-454f-bbef-7954aab5aa16\scratchpad` (`proto\importshot.ps1` import hook runner). Earlier, under `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a`: `d6ad9bc7-f03f-4add-97d5-c211a93c0945\scratchpad` (`tm-project\hookshot.ps1`), `b7c522c2-c9bc-4163-ad08-8f8bfad76cc6\scratchpad` (`protoshot.ps1`, `steps-mouse.txt`), `76b34cfd-066c-47b8-88e0-1a052b3562cf\scratchpad` (`tm\tmrun.ps1`, `r4\wmpack_ref.py`, `r4\real.jsonl`), `bff5ffb1-69f2-4028-a16e-c8d3be39a1a3\scratchpad` (`r2_note.md`, `r3` HD stock models), `d6918d91-0260-46ae-b7be-1e207f645b9e\scratchpad\qa-mb\stock-models` (702 SD units), `c2da2c4f-fdbc-4824-8512-571bf1879b9b\scratchpad` (`repro\NCOW_Spell_Dev.w3x`, `stock`). User check copies in `C:\Users\mauri\Desktop\HiveWE_TestMapCheck` are no longer needed (the user may delete them).
