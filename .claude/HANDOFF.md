# Session handoff

Written 2026-12-03 (session 54 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator. Subagents Sonnet, planning run Opus: cpp-dev x1, planner x1, designer x1, reviewer x1, qa-verifier x1, docs-keeper x2, release-manager x1 (resumes not counted).
- Spawn count this session: 8. Main context at the last measurement: about 147k tokens.

## Checks waiting on the user
1. Optional, in game: next time you use an index in Lua, take the `#` number from the Model Editor for `SetUnitAnimationByIndex` and confirm the matching animation plays. Not checked by the agent (no game launches).

Passed or decided, do not relist: build policy rules added (user "sure, go ahead", 2026-11-29); the user typically does not build, the AI does (2026-11-29), so no build steps for the user; extra effect files are not found by file name (answered 2026-11-29); model import window (gate 2), texture question = A, import defaults, effect pack defaults (all 2026-11-29 or earlier); VS Code project Test Map real run (ticket closed); capture-only QA runs may use a copy of the app; preview views GIF comparison; Test Map message box mockups; WarMash keeps running after HiveWE closes; Test Map starts WarMash (Lua copy); Model Browser folder picker; Storm R2 effects by eye; preview views gates 1 and 2; model import gate 1 (layout A, textures come along; our own format later); Test Map `.exe` only; hover text; VFX Sandbox (recent files, dragging a bar moves "Remove at", target middle and caster 500 west); less Opus adopted; Magos check dropped; Asana column order.

Deferred by the user (do not relist): Asset Manager bulk-delete test, old-save script spot-check, former checks 6 to 15 of session 38, every Warcraft III load check until WarMash testing is done (includes: imported emitter and attachment child models show in 3.0.1), and the World Editor save that shows which type byte it writes for item Equipment/Tag and unit Occlusion.

## State
- Animation index in the Model Editor plus keeping file animation order on MDX/MDL save: SHIPPED ef3d40e3, pushed, deployed. Review REJECT then APPROVE, QA PASS (949/949). CI run 47187822477 was still running at handoff: check it. CI of 28bb55a9 (run 47176486195) passed. Not checked: Edit MDL write path in the app, index order in game.
- Ticket 1221126841967568: only the index part is done; texture paths, sequence manager, material editor, calculate extents are not started. Back in the roadmap column.
- Protected WarMash build 1220968666340981: plan `.claude/plans/protected_build_plan.md` and mockups `designs/proposals/protected-build/` approved (gate 1), committed. No implementation approved. Next step there is gate 2 (Qt prototype). Nothing can open the output yet (WarMash Protection 3 and release key missing); WarMash slice 11 verifier open.
- Ticket 1220746915086260 looks already fixed (`save_restoring_state`), per the planner: verify and close.
- "Next up" is empty.
- Model-split quality guard: this was the 6th counted task (1 review rejection, a real defect; 0 QA failures). The five-task total is not yet judged: compare the `Retro` lines in this file's git history.
- VFX Sandbox stage 1 shipped 63a72b0d (CI run 46283117125 passed). VFX Sandbox is now LAST in the roadmap column; its stages and stash wait.
- `designs/current/`: no `designer` baseline run yet for the Model Editor with Import to Map, preview views and pack tabs or rows (one `designer` run).
- Check `git fetch` and the build lock before building (other sessions run on this machine). An old `HOLD` file from 2026-11-17 sits in another project's scratchpad and does not apply.
- No VFX session was open at the end: tell one (when one is listed) that stage 1 shipped (63a72b0d) and that tint, opacity and speed follow WarMash (no effect on particles).
- VS Code project Test Map leftovers 1220985301974662, model import leftovers 1220987330965047 and 1220987361786713 (all Backlog).
- Preview views 1220963821078869 closed; leftovers 1220971180496128. Not verified: HD, WarMash itself.
- VFX session was asked about the kunai effect's red-orange puff (session 48); no answer recorded.
- VFX Sandbox 1220917410779541: source ONLY in the local git stash "vfx-sandbox gate-2 prototype" (do not drop it). Expect merge work in `main.cpp`, `hivewe.cpp`, `hivewe.h`, theme, CMake and `model_editor` files (session 51 changed several of them again); its `--qa-open-dialog vfx-sandbox` name still has to go into the ui-capture README. The "model-browser gate-2 prototype" stash is obsolete.
- NCOW fix from session 35 still uncommitted in the user's own repos on purpose (`SasukeHebi.lua` sound path).
- Untracked `qa-*.png` and `map-protector-flat-*.png` in `designs/current/`, `designs/references/`, `designs/proposals/*/prototype/` and stray `512684032` stay uncommitted on purpose.

## Next step
Proposal for the next session plan; start nothing without the user's OK. WarMash integration and Storm VFX first (roadmap column order): protected build 1220968666340981, step "Qt prototype" (gate 2); or map view layer rules 1220965197328565; or the next part of 1221126841967568 (feature requests). VFX Sandbox comes last.

## Backlog only, not next steps
Asana "Backlog" (includes 1220988768248125) and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-12-03, session 54): protected-build mockups approved; refuse VS Code project maps for now; skip hidden and temp files and refuse key/backup/protected files in the map folder; test key until the release key exists; source backup on by default with its own password; HiveWE may create the developer key.
Orchestrator (2026-12-03, user may overrule): MDX/MDL save keeps the file's animation order (bytes change only for models whose animations were not in time order); a model with no animations still shows the placeholder as 0.
User (2026-12-03): VFX Sandbox moves to the end of the roadmap column; WarMash integration and Storm VFX have priority. After the denied build line, continue with commands on separate lines (that time only).
User (2026-11-29): Import to Map does not search for extra effect files by file name; VFX Sandbox follows WarMash (tint, opacity and speed do not change particles); after the denied build line, run the steps separately (that time only).
Orchestrator (2026-11-29, user may overrule): "After animation" ends after one pass, then Death, then particles drain for at most 5 s; delay capped at 599.99 s and "Remove at" at 600 s; an effect over 2,000,000 particle slots is refused.
Orchestrator (2026-11-29, effect packs step 2, user may overrule): pack paths inside map or game data and pack rows in the Map source are not done; a refused or empty pack gets no browser row (Open shows the reason); at most 16 tabs per Open; a pack texture over 64 MiB comes from map or game data instead; Import to Map supports pack models.
Orchestrator (2026-11-29, user may overrule): import v2 finds a child model by its exact path only, no file-name fallback (see check 1).
User (2026-11-29): model import window approved; a texture in both the model folder and the game = A (identical: use the game file; different: copy under a new name used only by this model); import defaults accepted.
Orchestrator (2026-11-29, user may overrule): an imported object stores its model path ending `.mdl` (the copied file stays `.mdx`); OneDrive cloud files are accepted as import sources, links and junctions refused; a `.\` texture name is rewritten in the copied model; a model that differs from a game model at the same path is copied under a new name; a DDS-in-`.blp` texture identical to the game's counts as the game file, other non-images are not copied.
User (2026-11-29): capture-only QA runs may use a copy of the app (recorded in guardrails "Builds").
User (2026-11-28): preview views GIF comparison approved. VS Code project Test Map: the extension ships its command line and HiveWE finds the installed extension (no new setting); Warcraft III preset on a project map unchanged; no `-nolog`; a late failure shows a box; mockups approved.
Orchestrator (2026-11-28, user may overrule): unmocked warcraft.json errors reuse the mocked wording (not an object = "no mapdir", too deep = "not valid JSON", over 1 MiB = "It cannot be read: It is larger than 1 MiB.").
User (2026-11-28, "order ok"): preview views, then VS Code project Test Map, then model import, then effect packs.
User (2026-11-28): less Opus (rules in HARNESS.md); measure session context and propose a switch from about 150k.
User (2026-11-28): Test Map starts `.exe` only for now. Asana columns stay as they are. Preview views: framing margin kept, Arrow/Figure toggles do not re-frame.
Orchestrator (2026-11-28, user may overrule): Test Map starts `.exe` with no cmd.exe escaping; effect-pack test files are copied into the repo and pack tables are read in a stream.
User (2026-11-28): Test Map settings layout A; billboard fix does not apply to the map view yet; send VFX messages to one of the two VFX sessions only.
User (2026-11-28): roadmap focus is WarMash compatibility and formats, Storm VFX plus model browser/viewer/editor, and map encryption; "Next up" holds only work in progress.
User (2026-12-03): bugs belonging to an approved item need no separate approval (orchestrator decides: fix now or file a follow-up); unrelated work is not started; ask before the work grows notably.
Relayed by WarMash sessions, not confirmed here (2026-11-28): protection decisions 1 = WarMash key only in official builds (for now), 2 = warn once for another signer, 3 = key handover waits for the server layer, 4 = HiveWE restores the developer's own source backup after confirmation, shipped files stay closed; spec agreed (WarMash 21f4c325), HiveWE must call the packer with `--stdin-args`.
Orchestrator (2026-11-28): old Map Protector bugs are not in the roadmap, because the new protection uses a different container (user may overrule).
User (2026-11-24): no Warcraft III launches until the user says the WarMash game tests are done.
User (2026-11-24): never ask the user to close HiveWE or assume it is open; check `Get-Process HiveWE`.
User (2026-12-03): each session starts with a short proposal and waits for approval; keep working through the approved items without "continue", then stop; no done-summary or paste-ready prompt at the end, the new session starts with `/start`.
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
Session 54: 8 spawns, one change shipped plus one plan and mockups. Subagent minutes (tokens): cpp-dev about 25 over three runs (166k); planner Opus 6.5 (224k); designer 3.6 (129k); reviewer 0.8 (99k); QA 29 over two runs (149k); docs and release about 3 (40k to 72k each). Rounds: 1 rejection, 0 QA failures. Slow point: cpp-dev flagged the sequence-order concern and the orchestrator ran QA anyway, costing a second clean-build QA round; rule added to HARNESS.md (no step removed). Kept: planning, designing and building two items in parallel.
Previous session 53: 5 spawns, build crash fix shipped, 0 rejections; slow point was one denied command.

## Scratch
All may vanish. Session 54: scratchpad folder 064285953770 under the user temp claude/s directory (QA logs and captures; nothing needed). Session 53: `C:\Users\mauri\AppData\Local\Temp\claude\s\104028949517\scratchpad` (build and QA logs; nothing needed). Session 52: `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\f186ff2f-0747-44ed-927f-8ca44df3d675\scratchpad` (`vfx_stage1_spec.md`, `old_app\` = build c3fbdf8d, `qa\` = crash dumps and logs). Session 51: `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\b9d3eac8-902a-4ec3-9a4b-c98b06eb4e81\scratchpad` (`wmpack2_spec.md`, `b2tools\`, `c1tools\`, `dtools\`, `qa\`). Session 50: `...\c5377b42-c6a4-4432-a6a7-ef7332720deb\scratchpad` (`import2_spec.md`, `qa2\`). Session 49: `...\d4de8c4b-d67d-4b8b-a494-08ced0c40305\scratchpad` (`b5\scripts\qa-import.ps1`). Earlier, under `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a`: `76b34cfd-066c-47b8-88e0-1a052b3562cf\scratchpad` (`r4\wmpack_ref.py`, `r4\real.jsonl`, `tm\tmrun.ps1`), `d6918d91-0260-46ae-b7be-1e207f645b9e\scratchpad\qa-mb\stock-models` (SD stock models), `bff5ffb1-69f2-4028-a16e-c8d3be39a1a3\scratchpad` (`r2_note.md`, `r3\stock-hd`), `c2da2c4f-fdbc-4824-8512-571bf1879b9b\scratchpad` (`repro\NCOW_Spell_Dev.w3x`, `stock`).
