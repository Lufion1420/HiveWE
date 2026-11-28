# Session handoff

Written 2026-11-28 (session 45 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator. Subagents: cpp-dev x2, designer x1, reviewer x2 (Opus x1, Sonnet x1), qa-verifier x1, release-manager x1, docs-keeper x1.
- Spawn count this session: 8 (resumes not counted). Main context at the end: about 290k tokens (limit for proposing a switch: 150k).

## Checks waiting on the user
Say what each one changes in plain words; the user wants quick, simple steps with files prepared for them.
1. One yes/no: after closing HiveWE, did WarMash (started with Ctrl+T) keep running? Expected: yes. Neither was running when checked later, so the answer is unknown.

Passed or decided, do not relist: Test Map starts WarMash (Lua copy); Model Browser folder picker; Storm R2 effects by eye; preview views gates 1 and 2; model import gate 1 (layout A, all defaults; textures come along; our own format later); Test Map `.exe` only; hover text; effect pack defaults; VFX Sandbox (recent files, dragging a bar moves "Remove at", target middle and caster 500 west); less Opus adopted; Magos check dropped; Asana column order (Backlog far right, never ask again).

Deferred by the user (do not relist): Asset Manager bulk-delete test, old-save script spot-check, former checks 6 to 15 of session 38, every Warcraft III load check until WarMash testing is done, and the World Editor save that shows which type byte it writes for item Equipment/Tag and unit Occlusion.

## State
- Shipped b0d1f250 (Test Map hover text) and 4b0836e8 (1220963821078869 preview views). The preview views ticket is REOPENED (it was marked done too early): its accept line is open. Review APPROVE, QA PASS, ctest 720/720, deployed to the Tools folder. CI run 46193140531 was in progress: check it first. CI run 46185493554 (c0ed456b) passed.
- Preview views not verified: each model's GIF panel and the user's eye on the 10 acceptance models; HD. Leftovers 1220971180496128. `designs/current/` baseline for the Model Editor is NOT refreshed (one `designer` run). Prototype captures in `designs/proposals/storm-preview-views/prototype/` are untracked.
- VS Code project Test Map 1220983037699003: unblocked. WarMash 0a8a4279 pushed, extension 0cf45de; WarMash still had to run `gradlew desktop:installDist` and says when. Details in the ticket comments. Until it ships, Test Map runs a project map without its `src` code and imports.
- WarMash is fixing `Undefined function: BlzCreateItemWithSkin` (JASS maps saved by HiveWE with preplaced items crash it; their ticket 1220971049661618); fix hash pending, no HiveWE change.
- Model import 1220970799990460: mockups committed (3852ad6a), next is the gate 2 Qt prototype.
- Effect packs 1220963798776370: format note `.claude/plans/wmpack_reader.md`; no code. Re-read WarMash `docs/formats/effect-pack.md` (amended in 21f4c325) before step 2.
- Asked one VFX session (`model-conversions-wip-5d`) whether the kunai effect's large red-orange puff is meant to be there; no answer yet.
- VFX Sandbox 1220917410779541: source ONLY in the local git stash "vfx-sandbox gate-2 prototype" (24 files; do not drop it). Expect merge work in `main.cpp`, `hivewe.cpp`, theme, CMake and now `model_editor` files; its `--qa-open-dialog vfx-sandbox` name still has to go into the ui-capture README. The "model-browser gate-2 prototype" stash is obsolete, left in place.
- `tools/stop-guard.ps1` does not list the 150k stop condition (a hook script, left unchanged).
- NCOW fix from session 35 still uncommitted in the user's own repos on purpose (`SasukeHebi.lua` sound path).
- Untracked `qa-*.png` and `map-protector-flat-*.png` in `designs/current/`, `designs/references/` and stray `512684032` stay uncommitted on purpose.

## Next step
First finish 1220963821078869: `qa-verifier` compares the 10 acceptance models with their GIF panels (structure, colour, timing; not exact pixels) in the new views, old build against new where colour differs (blended layers look darker now). Find the model list in the ticket and its parent 1220963798672494 (location not checked). Then give the user side-by-side pictures to approve; close the ticket only after that. Then 1220983037699003 "Test Map runs a VS Code (warcraft.json) project through the WarMash command line": move it to "Next up". It launches an external program, so it is Risky: one Opus planning run (plan, briefs, acceptance cases, hostile-input launch cases), Sonnet writes the code, Opus review. Any Settings window change needs mockups and both approvals. Then model import 1220970799990460, effect packs 1220963798776370, then VFX Sandbox (stage 1 1220934951315968), then the rest of the Roadmap column.

## Backlog only, not next steps
Asana "Backlog" and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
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
Session 45: 8 spawns (budget 8 to 10). Shipped preview views and the hover text in about 1.5 h including two user answers; model import gate 1; WarMash Test Map checked with the user (crash cause found from WarMash logs in the main session). Subagent minutes (peak tokens): cpp-dev prototype 38 (371k, over the new 250k limit), designer 9 (255k), reviewer Opus 2.4 (93k), QA 33 + 1.4 (312k), release 0.5 + 0.3 (77k), docs 1.7 (92k) plus a resume, cpp-dev hook 7 (145k), reviewer Sonnet 0.8 (63k). No build-lock waits reported. Causes: one extra round (about 9 min, two spawns) because the first brief did not ask for mouse-routing coverage; main context far past 150k from many user questions and WarMash messages. Accepted: input-routing coverage in the first cpp-dev brief (in HARNESS.md). Quality: no review, test or QA step removed. Kept: mockups, relayed requests and user checks handled while cpp-dev and QA ran. Model quality guard: counting starts with the next shipped task (this one was built under the old model split).

## Scratch
`C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\b7c522c2-c9bc-4163-ad08-8f8bfad76cc6\scratchpad` (may vanish; `protoshot.ps1` and `steps-mouse.txt` Model Editor hook runner, `qa-r3\out` evidence). Earlier, under `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a`: `76b34cfd-066c-47b8-88e0-1a052b3562cf\scratchpad` (`tm\tmrun.ps1` Test Map hook runner, `r4\wmpack_ref.py`, `r4\real.jsonl`), `bff5ffb1-69f2-4028-a16e-c8d3be39a1a3\scratchpad` (`r2_note.md`, `r3` HD stock models), `d6918d91-0260-46ae-b7be-1e207f645b9e\scratchpad\qa-mb\stock-models` (702 SD units), `c2da2c4f-fdbc-4824-8512-571bf1879b9b\scratchpad\repro\NCOW_Spell_Dev.w3x` and `...\stock`. User check copies: `C:\Users\mauri\Desktop\HiveWE_TestMapCheck` (`TestMapCheck.w3x`, `NcowCheck.w3x`, 382 MB; the user may delete them).
