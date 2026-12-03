# Session handoff

Written 2026-12-03 (session 55 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator, all subagents Sonnet: cpp-dev x2, reviewer x1, qa-verifier x1, release-manager x2, docs-keeper x1.
- Spawn count this session: 7. Main context at the last measurement: about 156k tokens.

## Checks waiting on the user
1. Optional: with the build deployed on 2026-12-03 (b8965713), open your map and check whether the waterfalls move now, and that placed units and doodads still select on click.

Deferred by the user: the `SetUnitAnimationByIndex` in-game index check (they will do it when next working on the map; do not relist).

Passed or decided, and earlier deferrals: see this file at 55eabdbe. Every Warcraft III load check waits until WarMash testing is done.

## State
- Map view layer rules 1220965197328565: SHIPPED b8965713, pushed, deployed, closed. Review APPROVE, QA PASS (954/954). Follow-up 1221152123256081 (AMD/Intel flipbooks, not tested there). CI run for b8965713: check it. CI of ef3d40e3 (47187822477) passed.
- Ticket 1220746915086260 verified fixed and closed (code read only).
- Protected build 1220968666340981: Qt prototype of the build window done, APPROVED by the user 2026-12-03, still UNCOMMITTED (needs review and QA first): `src/menus/warmash_build_dialog.{h,cpp}` (untracked), `data/themes/Flat.qss.in`, `src/CMakeLists.txt`, `src/main.cpp`, `src/main_window/hivewe.cpp`, and `designs/proposals/protected-build/prototype/*.png`. Do not discard. `ctest` 954/954 by cpp-dev; no review or QA yet. Nothing in the UI opens it (hook `--qa-open-dialog warmash-build-b1|b4|b8|b10|b1-short`; add the names to the ui-capture README at commit). Differences from mockups: greyed ok icons and a blue radio dot when disabled; backup checkbox does not grey its fields yet.
- Two scratch-copy incidents rule: a copied exe needs `platforms\qwindows.dll` before any launch (7e83e96c; a QA run showed an error box on the user's screen on 2026-12-03).
- Other open items (ticket 1221126841967568 rest, VFX Sandbox stash "vfx-sandbox gate-2 prototype" (do not drop), `designs/current/` baseline run, NCOW uncommitted `SasukeHebi.lua` fix in the user's repos, untracked png files and stray `512684032` staying uncommitted): see this file at 55eabdbe.

## Next step
Proposal for the next session plan; start nothing without the user's OK.
1. Protected build 1220968666340981: the window prototype is APPROVED (gate 2, user 2026-12-03). Run review and QA, commit it, then plan steps 1 and 2 (detection/refusal, client logic).
2. Investigate 1221153570007035 (new, user report): some placed models/VFX do not animate on the map view (waterfalls, smoke, wind).

## Backlog only, not next steps
Asana "Backlog" (includes 1220988768248125) and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-12-03, session 55): protected-build window prototype screenshots approved (gate 2); filed 1221153570007035 for map models that do not animate.
User (2026-12-03, session 55): approved map view layer rules, protected-build prototype and closing the stale ticket.
Orchestrator (2026-12-03, user may overrule): the AMD/Intel flipbook concern and the extra CPU cost of animated map instances are filed, not fixed (verified on NVIDIA only).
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
Session 55: 7 spawns, 1 change shipped, 1 prototype, 1 ticket closed; 0 rejections, 0 QA failures. Minutes (tokens): cpp-dev 19 (301k) and 17 (210k), reviewer 2 (156k), QA 14 (247k), docs and release under 1 each. Slow or wrong: QA launched a copied exe before its plugin folder (error box on the user's screen); README rule extended, no step removed. Model-split guard: 7th counted task, 1 rejection and 0 QA failures in total. Kept: review and QA in parallel.
Previous session 54: 8 spawns, 1 rejection, 0 QA failures.

## Scratch
Session 55 (may vanish, nothing needed): C:/Users/mauri/AppData/Local/Temp/claude/s/647043910058/scratchpad (before/after renders, QA contact sheets under qa/sheets).
All may vanish. Session 54: scratchpad folder 064285953770 under the user temp claude/s directory (QA logs and captures; nothing needed). Session 53: `C:\Users\mauri\AppData\Local\Temp\claude\s\104028949517\scratchpad` (build and QA logs; nothing needed). Session 52: `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\f186ff2f-0747-44ed-927f-8ca44df3d675\scratchpad` (`vfx_stage1_spec.md`, `old_app\` = build c3fbdf8d, `qa\` = crash dumps and logs). Session 51: `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\b9d3eac8-902a-4ec3-9a4b-c98b06eb4e81\scratchpad` (`wmpack2_spec.md`, `b2tools\`, `c1tools\`, `dtools\`, `qa\`). Session 50: `...\c5377b42-c6a4-4432-a6a7-ef7332720deb\scratchpad` (`import2_spec.md`, `qa2\`). Session 49: `...\d4de8c4b-d67d-4b8b-a494-08ced0c40305\scratchpad` (`b5\scripts\qa-import.ps1`). Earlier, under `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a`: `76b34cfd-066c-47b8-88e0-1a052b3562cf\scratchpad` (`r4\wmpack_ref.py`, `r4\real.jsonl`, `tm\tmrun.ps1`), `d6918d91-0260-46ae-b7be-1e207f645b9e\scratchpad\qa-mb\stock-models` (SD stock models), `bff5ffb1-69f2-4028-a16e-c8d3be39a1a3\scratchpad` (`r2_note.md`, `r3\stock-hd`), `c2da2c4f-fdbc-4824-8512-571bf1879b9b\scratchpad` (`repro\NCOW_Spell_Dev.w3x`, `stock`).
