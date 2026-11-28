# Session handoff

Written 2026-11-28 (session 42 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator. Subagents: cpp-dev x4 (Opus), reviewer x2 (Opus), qa-verifier x3, release-manager x1, docs-keeper x1.
- Spawn count this session: 11 (resumes not counted).

## Checks waiting on the user
1. Model Browser folder picker (2 min, the only part automation cannot drive). In the HiveWE of the Tools folder: open a map, open the Model Editor, click "Model Browser", click the folder button, pick `C:\Users\mauri\Desktop\Model -Conversions WIP\Storm_VFX`. Expected: its folders and models are listed and clicking one previews it.
2. VFX Sandbox, needed before stage 4, no deadline. What does the "Composition" drop-down list when setups have no fixed folder: recent files (default), or remove the drop-down?
3. VFX Sandbox, same. Dragging an effect's bar on the timeline: does its "Remove at" time move with it? Default: yes.
4. VFX Sandbox, needed in stage 2. Starting positions: default is the target in the middle and the caster 500 map units west of it.
5. Optional, 3 min: Model Editor, open `...\Storm_VFX\fire\Madara_DragonFlame_Projectile\Madara_M09_DragonHeadProjectile.mdx` and `...\fire\Shisui_BurningKunai_Glow\Shisui_BurningKunai_Glow.mdx`, play Stand and Death. Flames should step; the glow looking split from some angles is known until R2. Do they look like WarMash (reference: right side of `designs/references/kunai/kunai_without_vs_with_glow.gif`)?
6. Optional, explains Magos only: play Stand on the kunai in Magos. Blade visible with an orange tint = Magos ignored the layer fade; solid orange = probably draws the inner shell over the blade.
7. Optional, 10 seconds: in Asana drag the columns into the order Next up, Roadmap, Backlog, Follow-ups, Done.

Deferred by the user (do not relist): Asset Manager bulk-delete test, old-save script spot-check, former checks 6 to 15 of session 38, every Warcraft III load check until WarMash testing is done, and (manual testing deferred) the World Editor save that shows which type byte it writes for item Equipment/Tag and unit Occlusion.

## State
- Shipped 19fab4c: 1220965115652992 Doodad "Merge MDXs" crash and broken output. Review APPROVE, QA PASS, ctest 652/652, CI run 46149586705 passed, deployed.
- Shipped 2bfd576: 1220964773977292 Model Browser (docked panel: disk folders, Game, Map; previews; damaged files refused instead of crashing). Review APPROVE (3rd round), QA PASS, ctest 665/665, stock SD sweep 2862 of 2868 (6 cursor files, never drew). Deployed to the Tools folder 2026-11-28 (HiveWE was not running). CI run 46163100053 was still in progress at handoff: check it first (the handoff commit carries `[skip ci]`).
- Designer has NOT refreshed `designs/current/` for the Model Editor yet (spawn budget); do it early next session.
- Incident 2026-11-28 16:58: a QA copy of the app without Qt plugins showed an error box on the user's screen and took focus; guard rule added to the ui-capture README and `qa-verifier`.
- Filed: 1220968470261119 (about 0.6 MB memory growth per preview), 1220969552319271 (browser leftovers, blank no-sequence .mdl), 1220968197774658 (TXAN reader), 1220964946930693 comment (merge leftovers), 1220968384151977 (merge: add to map, user idea), 1220968384439857 (merge: keep animations, user request, bottom).
- Git stash "model-browser gate-2 prototype" is now contained in the shipped commit (obsolete, left in place). VFX Sandbox 1220917410779541: source ONLY in the local git stash "vfx-sandbox gate-2 prototype" (24 files; do not drop it). Expect merge work in `main.cpp`, `hivewe.cpp`, theme and CMake files; its `--qa-open-dialog vfx-sandbox` name still has to go into the ui-capture README.
- Other sessions: WarMash and the two Model-Conversions sessions were told the roadmap. VFX replied: nothing blocks them, rank R2, R3, R4; test files are in comments on those tickets. WarMash: needs nothing more now; R4 is unblocked (.wmpack "encrypted" flag, comment on 1220963798776370); protected-files ticket 1220968666340981 waits for their Protection 1 and 2; Test Map ticket waits for their verified launch command.
- Not verified: any game, WarMash or World Editor load; native folder picker; merge export loading in the SD game; Object Editor model grid beyond the picker.
- NCOW fix from session 35 still uncommitted in the user's own repos on purpose (`SasukeHebi.lua` sound path).
- Untracked `qa-*.png` and `map-protector-flat-*.png` in `designs/current/`, `designs/references/` (includes game and effect art) and stray `512684032` stay uncommitted on purpose.

## Next step
First read the comments on 1220968779948100: if the WarMash launch command is there, build "Test Map starts WarMash" first. Otherwise 1220963921514005 (Storm VFX R2). Move the chosen ticket to "Next up" while working. Roadmap order after that: R3 1220963821078869, R4 1220963798776370, VFX Sandbox 1220917410779541 (stage 1 1220934951315968), then the rest of the Roadmap column.

## Backlog only, not next steps
Asana "Backlog" and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-11-28): roadmap focus is WarMash compatibility and formats, Storm VFX plus model browser/viewer/editor, and map encryption, aligned with the WarMash and VFX sessions; "Next up" holds only work in progress; other tickets go to Backlog.
User (2026-11-28): Test Map starting WarMash goes ahead of Storm VFX R2 onward as soon as WarMash's verified launch command is on the ticket (also requested on their ticket 1220968665709307).
User (2026-11-28): keep fixing bugs in features they never mentioned, without asking first.
User (2026-11-28): model browser gate 2 approved with the three defaults.
Relayed by the WarMash session, not confirmed here (2026-11-28): the user confirmed the roadmap there and said HiveWE and WarMash working together comes first.
Orchestrator (2026-11-28): old Map Protector bugs are not in the roadmap, because the new protection uses a different container (user may overrule).
Orchestrator (2026-11-28): merge export ran on the Standard track with Opus, no format specialist (no layout change).
Orchestrator (2026-11-28): the 0.6 MB per preview memory growth and the blank no-sequence .mdl (pre-existing) were filed, not fixed.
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
User (2026-11-26): remove the `.codegraph` index.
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
Session 42: 11 spawns (budget 8 to 10, exceeded to finish the running ticket). Shipped 2 tickets: merge export about 1 h 45 min (2 rounds), model browser about 3 h (3 rounds). Subagent minutes (peak tokens): merge cpp-dev about 90 over 4 runs (349k), review 3, QA 17 (299k); browser cpp-dev 44 + 34 + 15 (373k), review 6 (196k), QA 31 + 21 + 17 (486k, over the 400k limit, then a fresh QA). No build-lock waits except one lock left behind by a developer (minutes). Causes: browsing parses files unasked and the first brief only demanded parser-level safety; first QA missed one theme's invisible message; a new hook hung (about 10 min); one on-screen error box from an incomplete app copy. Accepted proposals (in HARNESS.md): consumer-level safety and sweeps in first-round briefs, all-theme state captures in round one, hooks run once by cpp-dev. Quality: no review, test or QA step removed. Main context was high: many user and cross-session messages plus large reports.

## Scratch
`C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\d6918d91-0260-46ae-b7be-1e207f645b9e\scratchpad` (may vanish; `qa-mb` browser evidence and stock models, `qamerge`). Earlier: `...\c2da2c4f-fdbc-4824-8512-571bf1879b9b\scratchpad\repro\NCOW_Spell_Dev.w3x` (NCOW map copy) and `...\stock`, under `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a`.
