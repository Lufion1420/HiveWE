---
description: Start a work session from the handoff and propose what to work on
---

Open a new session as the orchestrator.

1. Read `.claude/HANDOFF.md`.
2. Run `git fetch` and compare with origin (`git status -sb`, `git log HEAD..origin/main`).
3. In Asana project 1220328345553589, read "Next up" and the roadmap, check that the ticket named under `Next step` is still open, and do the completed-task sweep (`.claude/HARNESS.md` "Choosing work").

Until the user approves, tidying the board is the only change allowed: no subagent runs, builds, app launches or file edits.

Then reply in plain words, briefly:
- one line on where things stand;
- the checks and decisions waiting on the user, with exact steps, or "none";
- a short numbered list of what you propose for this session, typically 1 to 3 items, one line each (a bit more only for a big task that needs the context);
- as the exact last line: `Waiting for your OK.`

Then END THE TURN.

The user's extra wishes for this session (may be empty): $ARGUMENTS
