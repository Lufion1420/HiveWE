# Session handoff

Written 2026-11-29 (session 48 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator. Subagents: cpp-dev x1, reviewer x1 (Opus), qa-verifier x1.
- Spawn count this session: 3. Main context at the end: about 145k tokens (limit for proposing a switch: 150k).

## Checks waiting on the user
None. (Say so in chat at session start, in the LAST message of the turn.)

Passed or decided, do not relist: model import window (gate 2), texture question = A, import defaults (all 2026-11-29); VS Code project Test Map real run (ticket closed); capture-only QA runs may use a copy of the app; preview views GIF comparison; Test Map message box mockups; WarMash keeps running after HiveWE closes; Test Map starts WarMash (Lua copy); Model Browser folder picker; Storm R2 effects by eye; preview views gates 1 and 2; model import gate 1 (layout A, textures come along; our own format later); effect pack defaults; Test Map `.exe` only; hover text; VFX Sandbox (recent files, dragging a bar moves "Remove at", target middle and caster 500 west); less Opus adopted; Magos check dropped; Asana column order.

Deferred by the user (do not relist): Asset Manager bulk-delete test, old-save script spot-check, former checks 6 to 15 of session 38, every Warcraft III load check until WarMash testing is done, and the World Editor save that shows which type byte it writes for item Equipment/Tag and unit Occlusion.

## State
- Model import 1220970799990460: APPROVED, not started beyond the prototype. The prototype is in the local git stash "model-import gate-2 prototype (awaiting user approval, session 47)" (16 files; the name is old, it is approved). Start with `git stash list`, then `git stash pop` that entry (it and ccc28358 both change `src/CMakeLists.txt`). A backup of the same changes is in the session 48 scratch `proto-backup\`. Do not commit or deploy the prototype alone: Import reports success but writes nothing.
- Plan (Risky track): `.claude/plans/model_import_plan.md` (five Sonnet steps, format-specialist check "Brief 0" before step 4, acceptance cases, reviewer attack list). Fold in: textures = option A; the defaults accepted. Prototype hook runner: session 47 scratch `proto\importshot.ps1`.
- Model import v2 1220986694091496 (nested models: particle emitter and attachment paths): directly after version 1 (told to the user 2026-11-29).
- Effect packs 1220963798776370: step 1 (pure reader) shipped ccc28358, review APPROVE, QA PASS, 775/775, deployed to the Tools folder. No changelog entry (not user-visible). Step 2 not started; read the ticket's last comment and `.claude/plans/wmpack_reader.md` section 4 first (its section 7 defaults are accepted, whatever its status line says).
- CI: pushing ccc28358 cancels the unfinished run 46201707718 (03c80579). Take the result from the newer ccc28358 run (`gh run list`), which covers both commits.
- VS Code project Test Map leftovers 1220985301974662 (Backlog).
- Preview views 1220963821078869 closed (pictures in `designs/references/storm-r3-compare/`, uncommitted). Not verified: HD, WarMash itself. Leftovers 1220971180496128. `designs/current/` baseline for the Model Editor is still NOT refreshed (one `designer` run).
- Asked VFX session `model-conversions-wip-d3` about the kunai effect's red-orange puff; no answer yet. Not sent: WarMash checks for a bare pack path before "an exact file wins" (spec rule 3 before 7); worth one message to the WarMash session at step 2.
- VFX Sandbox 1220917410779541: source ONLY in the local git stash "vfx-sandbox gate-2 prototype" (24 files; do not drop it). Expect merge work in `main.cpp`, `hivewe.cpp`, theme, CMake and `model_editor` files; its `--qa-open-dialog vfx-sandbox` name still has to go into the ui-capture README. The "model-browser gate-2 prototype" stash is obsolete.
- `tools/stop-guard.ps1` does not list the 150k stop condition (a hook script, left unchanged).
- NCOW fix from session 35 still uncommitted in the user's own repos on purpose (`SasukeHebi.lua` sound path).
- Untracked `qa-*.png` and `map-protector-flat-*.png` in `designs/current/`, `designs/references/`, the prototype captures and stray `512684032` stay uncommitted on purpose.
- The completed-ticket sweep of the board (HARNESS.md "Choosing work") was skipped this session to save context.

## Next step
Model import 1220970799990460 (move it to "Next up"), implement per the plan. Then v2 1220986694091496, then effect packs step 2 (1220963798776370), then VFX Sandbox (stage 1 1220934951315968), then the rest of the Roadmap column.

## Backlog only, not next steps
Asana "Backlog" and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-11-29): model import window approved; a texture in both the model folder and the game = A (identical: use the game file; different: copy under a new name used only by this model); import defaults accepted.
Orchestrator (2026-11-29, user may overrule): nested models come directly after import v1, before effect packs step 2. `split_pack_path` keeps "an existing file wins" for a bare `.wmpack`.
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
Session 48: 3 spawns, about 30 min wall-clock, effect packs step 1 shipped. Subagent minutes (tokens): cpp-dev Sonnet 19.6 (219k), reviewer Opus 1.7 (103k), qa-verifier 4.2 (119k, build reused). Rejections 0, QA failures 0 (model-split guard unchanged: 1 of 5, ticket not finished). Slow points: none worth a rule change; the plan said 44 test packs, there are 43. Kept: the format note made the first build pass review; QA reuse mode. No rule proposals.

## Scratch
All may vanish. Session 48: `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\a99f8c31-6b1e-4ee8-9625-14254b25b600\scratchpad` (`proto-backup\`, QA logs). Session 47: `...\c74dd8a2-3159-454f-bbef-7954aab5aa16\scratchpad` (`proto\importshot.ps1` import hook runner). Earlier, under `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a`: `d6ad9bc7-f03f-4add-97d5-c211a93c0945\scratchpad` (`tm-project\hookshot.ps1`), `b7c522c2-c9bc-4163-ad08-8f8bfad76cc6\scratchpad` (`protoshot.ps1`, `steps-mouse.txt`), `76b34cfd-066c-47b8-88e0-1a052b3562cf\scratchpad` (`tm\tmrun.ps1`, `r4\wmpack_ref.py`, `r4\real.jsonl`), `bff5ffb1-69f2-4028-a16e-c8d3be39a1a3\scratchpad` (`r2_note.md`, `r3` HD stock models), `d6918d91-0260-46ae-b7be-1e207f645b9e\scratchpad\qa-mb\stock-models` (702 SD units), `c2da2c4f-fdbc-4824-8512-571bf1879b9b\scratchpad` (`repro\NCOW_Spell_Dev.w3x`, `stock`). User check copies in `C:\Users\mauri\Desktop\HiveWE_TestMapCheck` are no longer needed (the user may delete them).
