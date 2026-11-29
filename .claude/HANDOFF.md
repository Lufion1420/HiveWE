# Session handoff

Written 2026-11-29 (session 52 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator. Subagents: planning run x1 (general-purpose, Sonnet), cpp-dev x4 (step 3 Opus), reviewer x1, qa-verifier x1, release-manager x1, docs-keeper x1.
- Spawn count this session: 9. Main context at the last measurement: about 157k tokens.

## Checks waiting on the user
1. Only if the user builds the `Release` preset themselves: make the next build a clean one (save and close HiveWE first, then `cmake --build --preset Release --clean-first`, or Rebuild All in Visual Studio). Until ticket 1220986754221972 is fixed, an incremental build after 63a72b0d may crash (inferred; seen on the Agent build). The deployed Tools copy is a clean build.

2. Decision (asked 2026-11-29): may the clean-build rules be added to `.claude/rules/hivewe-build-policy.md` (that file changes only when the user asks)? They only add restrictions: clean build and app smoke run after an `.ixx` layout change, build the app before the final `ctest`, never name `build/Agent/Release` on a `cmake --preset` line. "yes" or "no". Until answered the file is unchanged; `qa-verifier.md`, `cpp-dev.md` and HARNESS.md already carry the new steps. Patch: session 52 scratch `build_policy.patch`.

Say this in chat at session start, in the LAST message of the turn.

Passed or decided, do not relist: extra effect files are not found by file name (answered 2026-11-29); model import window (gate 2), texture question = A, import defaults, effect pack defaults (all 2026-11-29 or earlier); VS Code project Test Map real run (ticket closed); capture-only QA runs may use a copy of the app; preview views GIF comparison; Test Map message box mockups; WarMash keeps running after HiveWE closes; Test Map starts WarMash (Lua copy); Model Browser folder picker; Storm R2 effects by eye; preview views gates 1 and 2; model import gate 1 (layout A, textures come along; our own format later); Test Map `.exe` only; hover text; VFX Sandbox (recent files, dragging a bar moves "Remove at", target middle and caster 500 west); less Opus adopted; Magos check dropped; Asana column order.

Deferred by the user (do not relist): Asset Manager bulk-delete test, old-save script spot-check, former checks 6 to 15 of session 38, every Warcraft III load check until WarMash testing is done (includes: imported emitter and attachment child models show in 3.0.1), and the World Editor save that shows which type byte it writes for item Equipment/Tag and unit Occlusion.

## State
- VFX Sandbox stage 1 1220934951315968: SHIPPED 63a72b0d, pushed, deployed to the Tools folder (clean build, smoke exit 0), ticket in "Done". Review APPROVE, QA PASS on a clean rebuild (ctest 945/945, old and new pictures identical). Not verified: game behaviour, map view pixels, mesh cache across a GL context change, `Release` preset. Leftovers 1220985363725593 (subtask of 1220917410779541; read before stages 2 and 3), 1220987381313351 (Backlog).
- Build trap 1220986754221972 (Roadmap column): incrementally linked exe crashed after an `.ixx` class layout change; tests stayed green. Until fixed, QA builds with `--clean-first` after layout changes and only such a build is deployed.
- CI: c3fbdf8d run 46270788569 passed. Check run 46283117125 (63a72b0d).
- "Next up" is empty. No completed tasks were left outside "Done" (checked at session start).
- Stage 1 spec (design, per-step results, hook usage; has what stage 2 needs): session 52 scratch `vfx_stage1_spec.md`.
- `designs/current/`: no `designer` baseline run yet for the Model Editor with Import to Map, preview views and pack tabs or rows (one `designer` run).
- Check `git fetch` and the build lock before building (other sessions run on this machine). An old `HOLD` file from 2026-11-17 sits in another project's scratchpad and does not apply.
- No VFX session was open at the end: tell one (when one is listed) that stage 1 shipped (63a72b0d) and that tint, opacity and speed follow WarMash (no effect on particles).
- Model-split quality guard: this was the 5th counted task (0 rejections, 0 code defects found by QA, 0 after approval). The five-task total is not yet judged: compare the `Retro` lines in this file's git history.
- VS Code project Test Map leftovers 1220985301974662, model import leftovers 1220987330965047 and 1220987361786713 (all Backlog).
- Preview views 1220963821078869 closed; leftovers 1220971180496128. Not verified: HD, WarMash itself.
- VFX session was asked about the kunai effect's red-orange puff (session 48); no answer recorded.
- VFX Sandbox 1220917410779541: source ONLY in the local git stash "vfx-sandbox gate-2 prototype" (do not drop it). Expect merge work in `main.cpp`, `hivewe.cpp`, `hivewe.h`, theme, CMake and `model_editor` files (session 51 changed several of them again); its `--qa-open-dialog vfx-sandbox` name still has to go into the ui-capture README. The "model-browser gate-2 prototype" stash is obsolete.
- `tools/stop-guard.ps1` does not list the 150k stop condition (a hook script, left unchanged).
- NCOW fix from session 35 still uncommitted in the user's own repos on purpose (`SasukeHebi.lua` sound path).
- Untracked `qa-*.png` and `map-protector-flat-*.png` in `designs/current/`, `designs/references/`, `designs/proposals/*/prototype/` and stray `512684032` stay uncommitted on purpose.

## Next step
Build fix 1220986754221972 (move it to "Next up"; `build-engineer`). Then VFX Sandbox stage 2 (subtask of 1220917410779541; restores the "vfx-sandbox gate-2 prototype" stash), the later stages, then the rest of the Roadmap column.

## Backlog only, not next steps
Asana "Backlog" (includes 1220988768248125) and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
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
Session 52: 9 spawns, about 2 h 20 min, VFX Sandbox stage 1 shipped. Subagent minutes (tokens): plan 9 (380k); cpp-dev 1: 14 (220k), 2: 14 (148k), 3 Opus: 23 (265k), 4: 58 over two runs (497k, estimate 220k); reviewer 4 (210k); QA 25 (423k); release 0.4 (38k). Rounds: 0 rejections, 0 fix rounds; QA found the reused incremental exe crashing and passed the clean rebuild. Slow points: step 4 (sweeps added to its brief, one denied command line, a narrowed hook check), QA rerunning sweeps after the broken exe. Kept: spec file in scratch, old-app copy before the first build (it proved rendering unchanged and exposed the bad exe), review and QA in parallel. Accepted (HARNESS.md): extra sweeps get their own run or estimate; replace, not resume, a cpp-dev over its limit (one was resumed at 366k). Removes no review, test or QA step.
Previous session 51: 9 spawns, about 1 h 45 min, effect packs step 2 shipped. Subagent minutes (tokens): plan Opus 9 (223k); cpp-dev A 25 (340k), B 21 (352k), C 11 (213k), D 15 (250k); reviewer Opus 3 (107k); QA 20 (240k); release+deploy 2 (63k); docs 2 (158k). Rounds: 0 fix rounds, 0 rejections, 0 QA failures, 0 defects after approval (model-split guard: 4 of 5). Waiting on the build lock: none. Slow points: four build steps run in sequence (they share `build/Agent`; kept); steps used about 3x the planned tokens; main context reached 121k by the end of planning (this file, HARNESS, the old plan note and the board lists were read there; next time leave plan notes to the planner). Kept: spec file in scratch, review and QA in parallel, QA build reuse, the deployed copy as the "previous build" for comparison. Accepted proposal (HARNESS.md): planner estimates are expected totals, split above about 300k. Removes no review, test or QA step.

## Scratch
All may vanish. Session 52: `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\f186ff2f-0747-44ed-927f-8ca44df3d675\scratchpad` (`vfx_stage1_spec.md`, `old_app\` = build c3fbdf8d, `qa\` = crash dumps and logs). Session 51: `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\b9d3eac8-902a-4ec3-9a4b-c98b06eb4e81\scratchpad` (`wmpack2_spec.md`, `b2tools\`, `c1tools\`, `dtools\`, `qa\`). Session 50: `...\c5377b42-c6a4-4432-a6a7-ef7332720deb\scratchpad` (`import2_spec.md`, `qa2\`). Session 49: `...\d4de8c4b-d67d-4b8b-a494-08ced0c40305\scratchpad` (`b5\scripts\qa-import.ps1`). Earlier, under `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a`: `76b34cfd-066c-47b8-88e0-1a052b3562cf\scratchpad` (`r4\wmpack_ref.py`, `r4\real.jsonl`, `tm\tmrun.ps1`), `d6918d91-0260-46ae-b7be-1e207f645b9e\scratchpad\qa-mb\stock-models` (SD stock models), `bff5ffb1-69f2-4028-a16e-c8d3be39a1a3\scratchpad` (`r2_note.md`, `r3\stock-hd`), `c2da2c4f-fdbc-4824-8512-571bf1879b9b\scratchpad` (`repro\NCOW_Spell_Dev.w3x`, `stock`).
