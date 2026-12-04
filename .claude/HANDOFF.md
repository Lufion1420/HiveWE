# Session handoff

Written 2026-12-04 (session 63 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator; subagents Sonnet.
- Spawn count this session: 6 (plus resumes).

## Checks waiting on the user
1. Approve (or correct) the restore window screenshots (gate 2): `designs/proposals/protected-build/prototype/restore-{r1,r2,r3,r4a,r4b,o2}-{dark,light}.png`. Known differences from the mockup: R4a focused password field has a red border (mockup blue); disabled "Source backup" check icon is grey, not faded green; taller busy bar; native title bar with minimize and maximize.
2. Optional, 2 minutes: open a copy of a map that places a large Storm effect and click the effect to select it (real mouse picking on the new skin layout is untested).

Passed: Tools menu "Build Protected WarMash Map..." entry (user, 2026-12-04). Earlier passes: see this file at 7498a2c8 / 0e60921c history. Deferred by the user: `SetUnitAnimationByIndex` in-game index check (do not relist). Every Warcraft III load check waits until WarMash testing is done.

## State
- Map effects 1220963821845299: step 3 shipped (cdb3c649, pushed, deployed; review APPROVE, QA PASS, ctest 1043/1043). Map view warning dropped by the user. Ticket completed and in Done.
- Protected build 1220968666340981 (in "Next up"): step 8 (restore) approved. Only the Qt prototype is done and it is UNCOMMITTED: `src/menus/warmash_restore_dialog.{h,cpp}` (new), `src/CMakeLists.txt`, `src/main.cpp`, `src/main_window/hivewe.cpp`, `src/menus/test_launch_dialogs.cpp`, and the `restore-*.png` files. cpp-dev ran build and ctest 1043/1043; not reviewed or QA'd. The deployed app is cdb3c649 without it.
- CI: check the run for cdb3c649.
- Older open items: see this file at 55eabdbe.

## Next step
Proposal for the next session plan; start nothing without the user's OK.
1. Protected build 1220968666340981, step 8: after the screenshots are approved, review, QA and commit the prototype, then wire the restore (`.claude/plans/protected_build_plan.md` "Step 8").

## Backlog only, not next steps
Asana "Backlog" and "Harness and quality follow-ups" columns. Top roadmap ticket "Image loading leftovers" 1220936645897527. Protected build step 9 (real packer). `designs/README.md` still names the old headless Chrome path.

## Decisions
User (2026-12-04, session 63): approved map effects step 3 and protected build step 8; dropped the map view warning as an edge case.
Orchestrator (2026-12-04, user may overrule): accepted the benchmark result (all within 10 percent after alternated runs, small real GPU cost on high instance counts).
Earlier decisions still apply: see "Decisions" in this file at 7498a2c8, 7a4d3211 and 0e60921c.

## Retro
Session 63: 6 spawns, 1 step shipped plus 1 prototype, 0 review rejections, 0 QA failures, 0 defects after approval. Minutes: cpp-dev 18 (252k) and 21 (170k), QA about 31, review 1. Slowest part: QA's 12-pair benchmark; kept, because it settled a real concern. No rule change proposed.

## Scratch
Not needed for the next step.
