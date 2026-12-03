# Session handoff

Written 2026-12-03 (session 57 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator; subagents Sonnet, first review of each step on Opus: cpp-dev x2, reviewer x2, qa-verifier x2, release-manager x2, docs-keeper x1.
- Spawn count this session: 9. Main context at the last measurement: about 136k tokens.

## Checks waiting on the user
1. Optional (about 1 minute): copy `testsixtures\wmpack\encrypted_flag.wmpack` to the Desktop, rename it `test.wmmap`, then in the deployed HiveWE use Open Map (MPQ), choose the "Protected WarMash files" filter and pick it. Expected: a warning appears and the open map stays open. (The native dialog filter cannot be driven offscreen.)

Passed: unit selection in the deployed build (user, 2026-12-03). Deferred by the user: the `SetUnitAnimationByIndex` in-game index check (do not relist). Every Warcraft III load check waits until WarMash testing is done.

## State
- Protected build 1220968666340981: plan steps 1 (478433f1, refusal on open) and 2 (ff7c21bb, Qt-free `wmprotect` client, not called by the app) committed, pushed, deployed. Review APPROVE, QA PASS, ctest 977/977. Real packer never run. Leftovers are in the ticket comment; later-step notes are in the plan.
- CI: 47207217273 and 47211759753 passed. Check the run for ff7c21bb.
- Invisible effect doodads 1221153570007035: cause found, no fix; plan in the ticket comment.
- Older open items (ticket 1221126841967568 rest, VFX Sandbox stash "vfx-sandbox gate-2 prototype" (do not drop), `designs/current/` baseline run, NCOW uncommitted `SasukeHebi.lua` fix in the user's repos, untracked png files and stray `512684032` staying uncommitted): see this file at 55eabdbe.

## Next step
Proposal for the next session plan; start nothing without the user's OK.
1. Protected build 1220968666340981, plan step 3 (process runner, `cpp-dev` on Opus). Give agents the plan path; do not read the plan in the main session.
2. Optional: draw particle emitters on the map view, 1221153570007035 (offered twice, not approved; about 320k tokens). Not in parallel with 1220963821845299.

## Backlog only, not next steps
Asana "Backlog" (includes 1220988768248125) and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-12-03, session 57): approved protected build steps 1 and 2 only.
Orchestrator (2026-12-03, user may overrule): the approved backup refusal text mentions Restore although Restore arrives in step 8; HiveWE will refuse to overwrite an existing target or backup that is not a protected WarMash file.
User (2026-12-03, session 56): approved proposal items prototype commit, protected build steps 1 and 2, and the invisible-effects investigation.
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
Session 57: 9 spawns, 2 steps shipped, 0 review rejections, 0 QA failures, 1 small fix round (an approved review's finding). Minutes: cpp-dev 19 and 15 + 5 (195k, 226k), review 1.3 and 2 (90k, 99k), QA 1.7, 4 and 2.7 (117k, 106k). Longest: implementation; no build-lock waits. Cause of the one extra round: the step 2 brief did not ask that the build never overwrite a user's ordinary file; ask that in first-round briefs for anything that writes to user-chosen paths. Kept: build reuse in QA, reading no plan sections beyond headings.
Previous session 56: 6 spawns, 0 rejections, 1 QA failure.

## Scratch
Session 57 (may vanish, nothing needed): C:/Users/mauri/AppData/Local/Temp/claude/s/650243173041/scratchpad.
Older scratch paths: this file at 55eabdbe.
