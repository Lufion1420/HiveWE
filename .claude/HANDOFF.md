# Session handoff

Written 2026-12-04 (session 61 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator; reviewer Opus (Risky track); other subagents Sonnet.
- Spawn count this session: 8 (plus resumes).

## Checks waiting on the user
1. Optional, 1 minute (deployed ffb11f4f): open HiveWE's Tools menu (Flat theme) and check that "Build Protected WarMash Map..." sits under "Map Protector..." and looks right. Tests did not capture the open menu. Do not rely on a protected build yet: the real wmprotect was never run (step 9).

Passed: map view particles (user, 2026-12-04). Deferred by the user: the `SetUnitAnimationByIndex` in-game index check (do not relist). Every Warcraft III load check waits until WarMash testing is done.

## State
- Protected build 1220968666340981: step 7 shipped (7a 09f750a7, 7b ffb11f4f), pushed and deployed; review APPROVE and QA PASS, ctest 1033/1033, stub packer only. Steps 8 (restore) and 9 (real packer) remain. Leftovers are in the plan's Status.
- Map effects 1220963821845299 (plan `.claude/plans/map_effects_plan.md`): step 1 (billboards) done in session 62 (review APPROVE, QA PASS, ctest 1034/1034); step 2 next. Warning mockup approved (gate 1).
- WarMash request done: both `W30_SpikyDragon` v1800 models open in HiveWE; result sent to session warmash-2d.
- CI: 7a run 47306214218 passed. Check the run for ffb11f4f.
- Older open items (ticket 1221126841967568 rest, VFX Sandbox stash "vfx-sandbox gate-2 prototype" (do not drop), `designs/current/` baseline run, NCOW uncommitted `SasukeHebi.lua` fix in the user's repos, untracked png files and stray `512684032` staying uncommitted, `QDesktopServices::openUrl` handle question): see this file at 55eabdbe.

## Next step
Proposal for the next session plan; start nothing without the user's OK.
1. Map effects draw like in the Model Editor, 1220963821845299: plan step 1 (billboards), then steps 2 and 3, and the warning prototype (gate 2 screenshot).
2. Protected build 1220968666340981, step 8 (restore).

## Backlog only, not next steps
Asana "Backlog" (includes 1220988768248125, 1221158273343328) and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-12-04, session 61): approved protected build step 7 and the map effects ticket; map view particle check passed; map effects: accept about 64 MB more GPU memory; a model with broken skin data stays drawn with a warning like the World Editor's yellow messages; warning mockup approved with both defaults; approved the v1800 dragon read check.
Orchestrator (2026-12-04, user may overrule): step 7 split into 7a and 7b; map effects moved to the next session (context); the open Tools menu capture was not worth another build round.
Earlier decisions (sessions 41 to 60) still apply: see "Decisions" in this file at 7a4d3211.

## Retro
Session 61: 8 spawns, protected build step 7 shipped in two commits, 0 review rejections, 0 QA failures, 0 defects after approval. Minutes: cpp-dev 31 (348k) and 22 (301k), QA 19 and 13, review 4 and 1. Slow part: clean rebuilds plus four-theme hook runs in QA; kept, because class layouts changed. Review findings from 7a were folded into 7b instead of a separate fix round (kept: no gate removed).

## Scratch
Nothing needed (the map effects plan is now in `.claude/plans/`).
