# Session handoff

Written 2026-11-28 (session 43 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator. Subagents: designer x2, wc3-format-specialist x1 (Opus), cpp-dev x2 (Opus), reviewer x1 (Opus), qa-verifier x1, release-manager x1, docs-keeper x1.
- Spawn count this session: 9 (resumes not counted).

## Checks waiting on the user
1. Decision, protected files (WarMash Protection draft, open decision 4). Confirmed already: HiveWE may open a protected file with your developer key only after asking you. The draft cannot open a shipped file without putting an unlock key in it. Reply "backup is fine" (HiveWE asks, then restores your password-protected source backup) or "open shipped file". The WarMash session may ask the same; answer once.
2. Model Browser folder picker (2 min, the only part automation cannot drive). In the HiveWE of the Tools folder: open a map, open the Model Editor, click "Model Browser", click the folder button, pick `C:\Users\mauri\Desktop\Model -Conversions WIP\Storm_VFX`. Expected: its folders and models are listed and clicking one previews it.
3. Storm effects by eye (5 min, optional but R2 stays unverified without it). Model Editor, orbit while playing Stand and Death: `...\Storm_VFX\fire\Shisui_BurningKunai_Glow` (glow stays centred on the blade), `...\fire\M006_Blue_Flame_Pillar` (pillar stays upright), `...\fire\Madara_DragonFlame_Projectile\Madara_M09_DragonHeadProjectile.mdx` (flames step), `...\explosions\Pein_VFX_BlackBurst\Pein_vfx_C_black_only.mdx` Death (burst pieces turn with the camera), and Game > Units `footman.mdx` (round joint discs keep facing you). Do they look like WarMash (right side of `designs/references/kunai/kunai_without_vs_with_glow.gif`)? Old against new stills: `designs/references/storm-r2/sheet-acc-oldnew.png`.
4. VFX Sandbox, needed before stage 4, no deadline. What does the "Composition" drop-down list when setups have no fixed folder: recent files (default), or remove the drop-down?
5. VFX Sandbox, same. Dragging an effect's bar on the timeline: does its "Remove at" time move with it? Default: yes.
6. VFX Sandbox, needed in stage 2. Starting positions: default is the target in the middle and the caster 500 map units west of it.
7. Optional, explains Magos only: play Stand on the kunai in Magos. Blade visible with an orange tint = Magos ignored the layer fade; solid orange = probably draws the inner shell over the blade.
8. Optional, 10 seconds: in Asana drag the columns into the order Next up, Roadmap, Backlog, Follow-ups, Done.

Deferred by the user (do not relist): Asset Manager bulk-delete test, old-save script spot-check, former checks 6 to 15 of session 38, every Warcraft III load check until WarMash testing is done, and (manual testing deferred) the World Editor save that shows which type byte it writes for item Equipment/Tag and unit Occlusion.

## State
- Shipped 5f11415: 1220963921514005 Storm VFX R2 (billboards face the editor camera, large skeletons, 8-node skin groups) plus the preview memory leak. Review APPROVE twice, QA PASS twice, ctest 681/681, deployed to the Tools folder. CI run 46174344176 was in progress at handoff: check it first.
- Closed 1220968470261119 (memory growth per preview): same leak, re-measured flat on 5f11415.
- Earlier: CI run 46163100053 (2bfd576) passed. 12c72aa refreshed the Model Editor baseline in `designs/current/`. Test Map mockups committed in `designs/proposals/test-map-launch/`.
- Test Map 1220968779948100: gate 1 approved (layout A). No code yet. It sits in the Roadmap column.
- Map view keeps the old billboard math; the switch is `warmash_billboards_without_camera_basis` (ticket 1220963821845299).
- Filed: 1220983016509690 (theme, disabled checked controls), 1220981641330932 (node flag bits 0x2/0x4 look swapped), 1220969951269726 (HD knight pixel difference, cause unknown), comments on 1220964770507376 (four minor R2 review findings).
- WarMash: launch command and `javaw.exe` note are comments on 1220968779948100. Protection draft `WarMash/docs/formats/protection.md` (1ca7f175) includes HiveWE's 7 interface requests; not agreed, its decisions 1 to 3 are asked in WarMash. WarMash session 159 builds the `.wmpack` reader.
- VFX Sandbox 1220917410779541: source ONLY in the local git stash "vfx-sandbox gate-2 prototype" (24 files; do not drop it). Expect merge work in `main.cpp`, `hivewe.cpp`, theme and CMake files; its `--qa-open-dialog vfx-sandbox` name still has to go into the ui-capture README. The "model-browser gate-2 prototype" stash is obsolete, left in place.
- Not verified: any game, WarMash or World Editor load; eye comparison of R2 against WarMash; native folder picker; Object Editor model grid (never constructed); merge export loading in the SD game.
- NCOW fix from session 35 still uncommitted in the user's own repos on purpose (`SasukeHebi.lua` sound path).
- Untracked `qa-*.png` and `map-protector-flat-*.png` in `designs/current/`, `designs/references/` (includes game and effect art) and stray `512684032` stay uncommitted on purpose.

## Next step
1220968779948100 "Test Map starts WarMash" (ahead of R3, user 2026-11-28). First `cpp-dev` step is the real Qt prototype of layout A for gate 2 (screenshot, then the user approves). Defaults approved: warn only when `{map}` is missing; report a program that stops within 10 s with an exit code other than 0 or -1 and show its last output; HiveWE does not run installDist, it shows the build date and a reminder; check program and folder after saving. "Set Up WarMash..." fills `javaw.exe`. Move the ticket to "Next up". Then R3 1220963821078869, R4 1220963798776370, VFX Sandbox 1220917410779541 (stage 1 1220934951315968), then the rest of the Roadmap column.

## Backlog only, not next steps
Asana "Backlog" and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-11-28): Test Map settings layout A approved with its defaults; billboard fix does not apply to the map view yet; HiveWE may open protected files only after asking approval; send VFX messages to one of the two VFX sessions only and ignore duplicate replies.
User (2026-11-28): roadmap focus is WarMash compatibility and formats, Storm VFX plus model browser/viewer/editor, and map encryption, aligned with the WarMash and VFX sessions; "Next up" holds only work in progress; other tickets go to Backlog.
User (2026-11-28): Test Map starting WarMash goes ahead of Storm VFX R2 onward as soon as WarMash's verified launch command is on the ticket.
User (2026-11-28): keep fixing bugs in features they never mentioned, without asking first.
User (2026-11-28): model browser gate 2 approved with the three defaults.
Relayed by the WarMash session, not confirmed here (2026-11-28): the user said HiveWE and WarMash working together comes first.
Orchestrator (2026-11-28): R2 was finished before starting Test Map code, because the command arrived mid-implementation; the preview leak was fixed inside R2; the HD knight difference was filed.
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
Session 43: 9 spawns (budget 8 to 10). Shipped Storm VFX R2 in about 2 h (2 rounds), plus Test Map gate 1, the design baseline and one extra ticket closed. Subagent minutes (peak tokens): designer 10 + 3.5 (226k, 130k), format note 16 (271k), cpp-dev R2 33 (357k), leak cpp-dev about 14 + 22 + 1 (188k), review 3 + 1 (133k), QA 41 + 7 (423k, over the 400k limit in the short round), release 2 (62k), docs about 2 (129k). No build-lock waits seen. Causes of the extra round: a leak older than R2 that R2 made faster, and the float/dock path missing from the leak fix brief (caught before review and QA). Accepted proposals (in HARNESS.md): first-round memory measurement and destroy-path hook for GPU data or lifetime changes; mockups for the next ticket run beside implementation. Quality: no review, test or QA step removed. Kept: parallel mockups and CI watch, asking decisions while work continued. Main context was high: seven cross-session messages, several images.

## Scratch
`C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a\bff5ffb1-69f2-4028-a16e-c8d3be39a1a3\scratchpad` (may vanish; `r2_note.md`, `qa2`, `qa3`, `r3` with step files and HD stock models). Earlier: `...\d6918d91-0260-46ae-b7be-1e207f645b9e\scratchpad\qa-mb\stock-models` (702 SD units), `...\c2da2c4f-fdbc-4824-8512-571bf1879b9b\scratchpad\repro\NCOW_Spell_Dev.w3x` and `...\stock`, under `C:\Users\mauri\AppData\Local\Temp\claude\11cf287c6d13d22a`.
