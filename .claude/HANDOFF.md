# Session handoff

Written 2026-12-04 (session 59 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator; cpp-dev on Sonnet; reviewer on Opus; qa-verifier and docs-keeper on Sonnet.
- Spawn count this session: 8 (plus resumes). Main context at the last measurement: 132k tokens (the script's session id is the transcript folder id).

## Checks waiting on the user
None.

Passed: protected-file refusal warning (user, 2026-12-04); unit selection in the deployed build (user, 2026-12-03). Deferred by the user: the `SetUnitAnimationByIndex` in-game index check (do not relist). Every Warcraft III load check waits until WarMash testing is done.

## State
- Protected build 1220968666340981: steps 1 to 6 shipped, pushed and deployed (4a4e2327). The build window works with the stub packer but has no menu entry, so the user sees nothing yet; the real packer was never run. QA PASS and review APPROVE for both step 6 parts, ctest 1014/1014 (cpp-dev's run).
- CI failed on 1d7bb9ca and 6634a2d3 (password pipe test hung on the runner, test design, cpp-dev's diagnosis partly inferred). Test-only fix 0b5ae285 pushed, ctest 1014/1014 locally; check its CI run first. CI was not checked at the step 3 handoff: check the result of the code push before closing a session.
- Invisible effect doodads 1221153570007035: cause found, no fix; plan in the ticket comment.
- `QDesktopServices::openUrl` in `src/model_editor` takes no process-start lock; whether it inherits handles needs verification.
- Older open items (ticket 1221126841967568 rest, VFX Sandbox stash "vfx-sandbox gate-2 prototype" (do not drop), `designs/current/` baseline run, NCOW uncommitted `SasukeHebi.lua` fix in the user's repos, untracked png files and stray `512684032` staying uncommitted): see this file at 55eabdbe.

## Next step
Proposal for the next session plan; start nothing without the user's OK.
1. Particle emitters on the map view, 1221153570007035: approved by the user on 2026-12-04 in session 59 but not started (spawn budget), so propose it again. About 320k tokens. Not in parallel with 1220963821845299.
2. Protected build 1220968666340981, plan step 7 (`.claude/plans/protected_build_plan.md`).

## Backlog only, not next steps
Asana "Backlog" (includes 1220988768248125) and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-12-04, session 59): approved protected build steps 6a, 6b and the particle emitter ticket.
Orchestrator (2026-12-04, user may overrule): menu entry goes in step 7; the protected build save step writes open editor text into the open map as Save does; a Yes on "create missing start locations" adds them to the open map; the staged `war3map.imp` drops names of files not packed.
User (2026-12-04, session 58): approved protected build step 3 only; refusal warning check passed.
Orchestrator (2026-12-04, user may overrule): the minor "already-gone temp file waits 2 s" is filed under step 6, not fixed.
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
Session 59: 7 spawns, 2 steps shipped, 0 review rejections, 0 QA failures, 0 defects after approval, 1 fix round (hidden-folder names in `war3map.imp`, found by cpp-dev's own concern). Minutes: cpp-dev 15+9 and 29 (259k, 337k), review 3 and 3, QA 3 and 11. Longest: 6b cpp-dev (above the 300k split limit; split dialog wiring from hook coverage next time). One process slip: a ctest moved to background overlapped a hook run (now in `cpp-dev.md`). Kept: QA build reuse both rounds, review and QA in parallel.

## Scratch
Session 59: nothing needed. Older scratch paths: this file at 55eabdbe.
