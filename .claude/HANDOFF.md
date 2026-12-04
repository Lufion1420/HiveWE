# Session handoff

Written 2026-12-04 (session 62 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator; subagents Sonnet.
- Spawn count this session: 8 (plus resumes).

## Checks waiting on the user
1. Optional, 1 minute: open HiveWE's Tools menu (Flat theme) and check that "Build Protected WarMash Map..." sits under "Map Protector..." and looks right. Do not rely on a protected build yet: the real wmprotect was never run (step 9).

Passed: flame pillar billboard on the map (user, 2026-12-04, "works as intended I think"); map view particles (user, 2026-12-04). Deferred by the user: the `SetUnitAnimationByIndex` in-game index check (do not relist). Every Warcraft III load check waits until WarMash testing is done.

## State
- Map effects 1220963821845299 (plan `.claude/plans/map_effects_plan.md`): step 1 (billboards) and step 2 (skinning checks and baseline) committed and pushed; review APPROVE and QA PASS on both, ctest 1042/1042. Step 3 (new skin layout on the map) next, then the warning (steps 4 and 5; gate 2 screenshot).
- Protected build 1220968666340981: step 7 shipped; steps 8 (restore) and 9 (real packer) remain. Approved for session 62 only "if there is room"; not started.
- CI: check the runs for ffb11f4f and this session's two code commits.
- Older open items (ticket 1221126841967568 rest, VFX Sandbox stash "vfx-sandbox gate-2 prototype" (do not drop), `designs/current/` baseline run, NCOW uncommitted `SasukeHebi.lua` fix in the user's repos, untracked png files and stray `512684032` staying uncommitted, `QDesktopServices::openUrl` handle question): see this file at 55eabdbe.

## Next step
Proposal for the next session plan; start nothing without the user's OK.
1. Map effects 1220963821845299: plan step 3, then the warning prototype (step 4, gate 2 screenshot).
2. Protected build 1220968666340981, step 8 (restore).

## Backlog only, not next steps
Asana "Backlog" (includes 1220988768248125, 1221158273343328) and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path (see `agents/designer.md`).

## Decisions
User (2026-12-04, session 62): approved map effects steps; protected build step 8 only if room.
Orchestrator (2026-12-04, user may overrule): stopped after step 2 (spawn budget; step 3 is the largest step); accepted slightly slower map frames with 400 copies of one flame model (about 5.3 to 6.8 ms median, none at 50 copies).
Earlier decisions (sessions 41 to 61) still apply: see "Decisions" in this file at 7a4d3211 and 0e60921c.

## Retro
Session 62: 8 spawns, 2 map effects steps shipped, 0 review rejections, 0 QA failures, 0 defects after approval. Minutes: cpp-dev 13 (164k) and 19 (201k), QA 6 and 3, review 1 and 1. Build reuse in QA kept both QA runs short (kept). Step estimates (220k each) were met for the first time. No rule change proposed.

## Scratch
Optional for step 3: `C:\Users\mauri\AppData\Local\Temp\claude\s\834621148068\scratchpad\step2` (baseline exe, specs) and `...\scratchpad\runs\step2_base_shots` (may vanish; the plan says how to rebuild the baseline).
