# Session handoff

Written 2026-12-04 (session 66 of the project). Overwritten at each handoff. Format: `.claude/rules/harness-guardrails.md` "Session handoff".
- Models: main session Sonnet 5.5 as orchestrator; subagents Sonnet, Opus for the format check.
- Spawn count this session: 7 (plus resumes).

## Checks waiting on the user
1. Optional: open the spell dev map in Blizzard's World Editor (not HiveWE), preview `NCOW_SFX_SoundAttack.mdx` (Object Editor, any unit, "Art - Model File"), close without saving. The blue rings should travel forward, not straight up.

Passed this session (2026-12-04): `NCOW_SFX_SlashAreaYellow` in Blizzard's World Editor (flashes once at the start). Passed earlier: see this file at 86a23f7f and its history. Deferred by the user: `SetUnitAnimationByIndex` in-game index check (do not relist). Every Warcraft III load check waits until WarMash testing is done.

## State
- ParticleEmitter2 1220963799571115: shipped in d0aa7613, pushed, deployed, ticket closed. Leftovers: 1221176396876329.
- CI: check the run for d0aa7613 (not seen at writing).
- Protected build 1220968666340981: all steps done, still open (loading in WarMash or the game and the release engine key unverified). The user was asked whether to close it and did not answer; recommendation: keep open.
- WarMash session (warmash-27) shipped .wmpack 1.1: filed as 1221176080680463, not started, the session was told it waits for the user.
- Untracked stray file `512684032` in the repo root; never commit it.

## Next step
Proposal for the next session plan; start nothing without the user's OK.
1. Effect packs read .wmpack 1.1, ticket 1221176080680463 (Risky: format code).
2. MDX reader TXAN bug 1220968197774658 (proposed this session, not approved: the user said "ok" to item 1 only).

## Backlog only, not next steps
Asana "Backlog" and "Harness and quality follow-ups" columns. `designs/README.md` still names the old headless Chrome path. User idea, not a task: a model variant of SlashAreaYellow whose flashes repeat (add a second KP2E key of 0; untested).

## Decisions
User (2026-12-04, session 66): approved the particle fix; match Warcraft 3 (one flash) rather than keep the repeating look.
Orchestrator (2026-12-04, user may overrule): changed a seek test the brief had said to keep unchanged; fixed the zero-length global-track fault (ForceWall) and review minors inside the item; two or more equal keys stay silent; replaying a finished non-looping sequence not refiring a lone key was accepted and filed.
Earlier decisions still apply: see "Decisions" in this file at f776d125.

## Retro
Session 66: 7 spawns, 1 task shipped, 1 review rejection (out-of-bounds read on unsorted keys), 1 QA failure (ForceWall), 0 defects after approval. Minutes: cpp-dev 41 + 27 + 14 + 8, QA 14 + 16, review 3 + 1, format check 5. Slowest: the one-key rule was taken from third-party viewers and reversed by the user's World Editor check (new brief rule in HARNESS.md). Two wrong premises in the first brief. User checks need "Blizzard's World Editor, not HiveWE" wording (memory saved).

## Scratch
Not needed for the next step.
