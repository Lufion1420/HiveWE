# Session handoff

Written 2026-12-04 (session 64 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator; subagents Sonnet, Opus for the restore review.
- Spawn count this session: 9 (plus resumes).

## Checks waiting on the user
1. Optional, 2 minutes: open a copy of a map that places a large Storm effect and click the effect to select it (real mouse picking on the new skin layout is untested).

Passed earlier: see this file at f776d125 and its history. Deferred by the user: `SetUnitAnimationByIndex` in-game index check (do not relist). Every Warcraft III load check waits until WarMash testing is done.

## State
- Protected build 1220968666340981: step 8 (Restore Source Backup) shipped in 6f6b1e60, deployed. Stub packer only; step 9 (real packer) open. Ticket back in the roadmap column; minor review notes are in its comment.
- Image loading 1220936645897527: memory-safety part shipped in 93071148, pushed. Leftovers: ticket renamed and moved to Backlog.
- CI: check the run for 93071148 (not seen at writing).
- Untracked stray file `512684032` in the repo root predates the session; never commit it.
- Older open items: see this file at 55eabdbe.

## Next step
Proposal for the next session plan; start nothing without the user's OK.
1. Protected build 1220968666340981, step 9: coverage with the real packer (`.claude/plans/protected_build_plan.md` "Step 9"; first confirm the packer is available).

## Backlog only, not next steps
Asana "Backlog" and "Harness and quality follow-ups" columns. Next roadmap bug: ParticleEmitter2 squirt and axes 1220963799571115. `designs/README.md` still names the old headless Chrome path.

## Decisions
User (2026-12-04, session 64): approved protected build step 8 and the image loading fix.
Orchestrator (2026-12-04, user may overrule): accepted the new refusals (QOI, DDS with too many mips, cut-short uncompressed DDS show the placeholder; no stock file affected); heightmap import now also accepts BLP; reviewed and committed the restore prototype together with its wiring.
Earlier decisions still apply: see "Decisions" in this file at f776d125.

## Retro
Session 64: 9 spawns, 2 tasks shipped, 1 review rejection (stricter image check refused top-down BMP; placeholder override over-read), 0 QA failures, 0 defects after approval. Minutes: restore cpp-dev 18, review 2, QA 10; image cpp-dev 34 + 15, QA 24 + 2. Slowest: stock sweep (15 min) and pixel comparison, both kept. Editor window restart interrupted one re-review. Added one brief rule (rare legal format variants).

## Scratch
Not needed for the next step.
