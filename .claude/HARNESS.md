# HiveWE agent harness

Created 2026-11-08, adapted from the Lendrill harness; reworked 2026-11-20 on the WarMash harness (which descends from this one) with the HiveWE safety rules kept. The main Claude Code session is the orchestrator: it plans, delegates, owns the gates and git, and talks to the user. Subagents do the work. Subagents cannot spawn subagents, so the orchestrator runs each stage. Rules for everyone: [`rules/harness-guardrails.md`](rules/harness-guardrails.md).

**Handoff:** `.claude/HANDOFF.md` holds the state for the next session; rules in the guardrails ("Session handoff"). **Tools:** `.claude/tools/ui-capture/` has the capture and UIA scripts and the offscreen QA flags (see its README). `.claude/tools/map-diff/` compares HiveWE output with World Editor output (`files/fdiff.py` independent Python parsers plus `allow.json`, `scripts/sdiff.py` per-function Lua/JASS diff, `sim/simdiff.py` Lua native-call trace diff); `files/`, `scripts/`, `sim/` and `sweep/` each have a README; the sweep tooling lives in `sweep/` (there is no `map-diff/README.md`); `--resave` usage is in `scripts/README.md` and `src/main.cpp`. `.claude/tools/deploy-local/` deploys the Agent build to the folder the user launches HiveWE from (`D:\Stuff\Warcraft_3_All_Assets\Tools\Warcraft 3 - Tools\HiveWE`); the orchestrator checks `Get-Process HiveWE` itself and runs it after every shipped user-visible fix, skipping with one line when HiveWE is running; never ask the user to close HiveWE or assume it is open (user, 2026-11-20 and 2026-11-24). When the user reports a bug, check the date of that exe first (the 2026-11-20 crash came from a stale June build). The differential sweep (HiveWE resave vs World Editor original) is the default way to find save bugs, instead of manual in-game side-by-side.

**Tickets:** [Asana project "HiveWE"](https://app.asana.com/1/1213523605265041/project/1220328345553589) (GID 1220328345553589). The orchestrator owns the board. Asana MCP: `search_tasks` needs Premium, so use `get_tasks`. Tickets become subtasks with `update_tasks` (set parent, plus `remove_projects`). Subtasks come back in shuffled order, so names must not rely on list position. When a ticket is finished, add a comment (what shipped, how it was verified, what was not), mark it complete, and move it to "Done — shipped". `add_projects` takes objects `[{project_id, section_id}]`; `create_tasks` with `projects` leaves memberships empty, so call `update_tasks` with `add_projects` afterwards.

## Roster

| Agent | Job | Edits | Model |
|---|---|---|---|
| `cpp-dev` | Implements the change and tests, compiles before returning | Source, tests | Sonnet; Opus for the hardest parts only |
| `reviewer` | Adversarial diff review, APPROVE or REJECT; never builds | Nothing | Sonnet; Opus on the Risky track |
| `qa-verifier` | Rebuilds, runs tests, writes manual UI checks; PASS, FAIL or COULD-NOT-RUN; owns `build/Agent` | Nothing | Sonnet |
| `release-manager` | Changelog, version bumps, `release.yml`, publishing releases | Changelog, version strings, release workflow | Sonnet |
| `designer` | HTML/CSS mockups plus rendered PNGs for approval, and the as-built screenshot baseline | `designs/` only | Sonnet |
| `wc3-format-specialist` | Sourced note on formats and compatibility before implementation | Nothing | Opus |
| `build-engineer` | CMake, vcpkg, overlay ports, CI, ICE and linker failures | Build files | Sonnet |
| `docs-keeper` | `.claude/rules/`, `.claude/skills/`, `.claude/plans/`, `.claude/agents/`, `.claude/HARNESS.md`, `CLAUDE.md` | Docs only | Sonnet |

Model rule (user, 2026-11-28): the main session runs whichever model the user picks (sessions 44 and 45 ran Sonnet 5.5). Subagents run Sonnet; the orchestrator passes `opus` only for:
- Risky track: the one planning run (`wc3-format-specialist` for format work, otherwise a planning run) and the first review. A re-review of a small fix-round diff may run on Sonnet (user, 2026-11-24).
- `cpp-dev` on the hardest parts only (engine core, multi-threading, encryption). Other code, risky code included, is Sonnet.

Review of Small and Standard work is Sonnet. Never Fable, and no fallback to Fable or usage credits.

Quality guard for the 2026-11-28 model split: over the next 5 shipped tasks the retrospective counts reviewer rejections, QA failures and defects found after approval (running count in the `Retro` line), and reverts the split if they clearly rise. No review, test or QA step is removed.

Left out of the roster: `api-chronicler` (`release-manager` owns `CHANGELOG.md`; HiveWE has no script-API docs) and a docs-site agent (HiveWE has no docs site). Add either when first needed.

Built-in `Explore` and `Plan` handle scoping when ownership is unknown; launch two `Explore` agents in parallel when both the UI and format layers are unknown. The codegraph index is removed (user, 2026-11-26): do not use codegraph or its MCP tools. Search with Grep and Glob. `hivewe.cpp` line numbers drift quickly: cite symbol names in tickets and briefs. Run the `security-review` skill only when the user asks (MPQ export, external `QProcess`, file I/O on user paths). Add `security-auditor` (untrusted map parsing, `QProcess`, Map Protector) and `perf-auditor` (Tracy, render loop, load times) when first needed.

## Pipeline

| Track | Use for | Stages |
|---|---|---|
| Small | Tooltip, label, one-line fix | `cpp-dev`, `qa-verifier`, `release-manager` |
| Standard | Most features and bugs | `cpp-dev`, then `reviewer` and `qa-verifier` in parallel, `release-manager` |
| Risky | Save or format code, threading, map reload, Map Protector, launching external programs | One Opus planning run (`wc3-format-specialist` for format work) delivers the plan, small implementation briefs and acceptance cases; then Standard with the Opus review ("Model rule") |

Parallel review and QA: as soon as `cpp-dev` returns, launch `reviewer` and `qa-verifier` together. Both are read-only on the diff; QA owns `build/Agent`, the reviewer never builds. Exception (2026-11-28): in a fix round with a small diff, wait for the reviewer's short re-review before starting QA (a rejection under a minute in arrived with QA already running). QA is still required afterwards; nothing is skipped.

Brief rule (2026-11-28): when a feature starts an external program with user-chosen paths or arguments, the first-round `cpp-dev` brief asks for hostile-input launch tests (`.bat`/`.cmd`, metacharacters, a command line over 32767 characters) and prefers an allowlist over filtering characters (a missing one cost two extra review rounds on Test Map).

QA tiers: the orchestrator names the tier in each QA brief.
- **Smoke:** `ctest --preset Agent` plus one `data/test map` save. For small changes and every fix round.
- **Fix-round QA briefs (2026-11-26):** Smoke plus the cases that failed, naming the earlier fixture folder; repeat a multi-map comparison only when the round changed what it covers (a repeated 35-map run made round 3 take 36 minutes). The Full rule below still applies.
- **Build mode (name it in every QA brief):** `reuse` or `rebuild`. `reuse` is allowed only when `cpp-dev`'s report states the exact build and `ctest` result on the current tree and the staleness check in `agents/qa-verifier.md` prints no file; QA then skips build and `ctest` and runs only the targeted offscreen checks and hooks. Anything else is `rebuild`. The lock file, one-build-at-a-time and offscreen rules apply unchanged (user, 2026-11-24); the only lock exception is the capture-only copy in guardrails "Builds".
- **Targeted:** map-diff on a map subset for the changed writer.
- **Full:** the 237-map map-diff sweep, once per task on the final round, and always when a writer or the script generator changed. On Standard and Risky, the first-round QA brief asks for targeted checks only; the sweep starts after `reviewer` APPROVE, on the final tree. Exception (user, 2026-11-25): the full sweep may be skipped only when ALL hold: the writer change is meant to keep saved bytes identical, tests pin that, and QA's old-versus-new `--resave` comparison on 30 or more maps shows 0 differences. The QA brief names this exception when it applies.

Pipelining: read-only prep for task N+1 (`wc3-format-specialist`, `Explore`, `Plan`) may run during review and QA of task N. Never two builds at once.

Add-ons on any track:
- **New window or changed layout:** run `designer` first. Stop at `AWAITING_APPROVAL` until the user approves the rendered PNGs (gate 1). The first `cpp-dev` step is then a real Qt prototype screenshotted with `ui-capture`, which the user approves (gate 2) before the rest of the UI work. After shipping, run `designer` again to refresh the screenshots in `designs/current/`.
- **Durable fact or convention learned:** run `docs-keeper`.
- **Toolchain failure:** run `build-engineer`.
- **Agent definition files (`.claude/agents/*.md` must stay LF).** A CRLF rewrite made an agent unavailable for the rest of a WarMash session (the registry does not reload mid-session). `.gitattributes` pins `eol=lf`, but the working copy can still be CRLF: check `git ls-files --eol` after any edit and convert with `sed -i 's/\r$//'`. `.claude/rules/*.md` can be CRLF in the working copy too (`harness-guardrails.md` was on 2026-11-22): check them the same way.
- **Bash tool heredocs (Needs verification, one agent's report 2026-11-28):** long heredocs with unbalanced apostrophes, and double backslashes in quoted heredocs, get mangled. Check the written file, or use Write.

Then the orchestrator commits and pushes, only after QA PASS (and reviewer APPROVE on Standard and Risky). Internal-only changes get no changelog entry, so `release-manager` is skipped for them. After each QA-PASS commit the orchestrator also redeploys the Tools folder (standing order, see guardrails "Git and releases"). Watch CI by run id: take it from `gh run list`, then `gh run watch <id>`; do not pass a short SHA.

## Choosing work
- Board columns (user, 2026-11-28):
  - "Roadmap: WarMash, VFX + Models, Encryption" (1220968666327538): the current focus (WarMash compatibility and custom file formats; Storm VFX plus model browser, viewer and editor; map encryption). Work is picked from here.
  - "Next up" (1220328366672342): only tickets being worked on right now. Move a ticket in when work starts and out when it stops or ships.
  - "Backlog" (1220968763738579): everything else, taken only after the roadmap or when it blocks it.
  - "Harness and quality follow-ups": non-focus findings.
- Roadmap order unless the user changes it: Storm VFX R2 (1220963921514005), R3 (1220963821078869), R4 (1220963798776370), VFX Sandbox (1220917410779541), then the rest. Exception (user, 2026-11-28): "Test Map starting WarMash" (1220968779948100) waits until the WarMash session sends its verified launch command, then goes ahead of Storm VFX R2 and everything after it.
- The orchestrator tells shared decisions to the WarMash and VFX sessions (user, 2026-11-28).
- The handoff "Next step" always names an Asana ticket chosen by these rules. At session start, read "Next up" and the roadmap and check that the named ticket is still open before starting.
- A reviewer or QA finding becomes work in the same task only if it crashes, corrupts a save, blocks the current ticket, or is visible in the user's maps (NCOW, Lua). Anything else is filed as a ticket (non-focus findings under "Harness and quality follow-ups") and is not added to the next step. Do not chase edge cases.
- At most one leftover batch per session.
- Before picking an old ticket, check `git log` (`--grep`, and `-S` on its symbols): it may already be shipped (two tickets from 2026-11-08 were, rule of 2026-11-26).
- "No eligible ticket" must be checked against the whole roadmap and "Backlog" lists, including bug tickets such as the MDX ones, not only the tickets the handoff names.
- Sweep-driven parity work counts as leftover work (user concern, 2026-11-22): the subtasks of "World Editor parity: map output on save" (1220328838360686) and any new sweep kinds. When picking from "Backlog": at most one parity ticket or batch per session, and a non-parity ticket (a feature, a user-reported bug or a decision ticket) comes first in the handoff "Next step" list.
- Before every handoff the orchestrator runs the session retrospective: `.claude/rules/harness-guardrails.md` "Session retrospective".
- At session start, sweep "Next up", the roadmap, "Backlog" and "Harness and quality follow-ups" for completed tasks and move them to "Done — shipped" (section 1220328136214002). Completing a ticket is not enough (user, 2026-11-24): also add it to that section with `update_tasks` `add_projects` (project 1220328345553589); subtasks have no membership and are only completed.
- JASS-only parity waits unless a map needs it (Lua first).
- The orchestrator picks the next ticket itself without asking (orchestrator decision; the user may overrule).

## Gates
- `reviewer` REJECT goes back to `cpp-dev`, then review and QA rerun together; the QA result of the rejected round is discarded. After 3 rejections, stop and ask the user. If review rejects while QA holds `build/Agent`, wait for QA before resuming `cpp-dev`.
- `qa-verifier` FAIL goes back to `cpp-dev`, then review and QA again. COULD-NOT-RUN is not a pass.
- **Trivial fix round** (user-approved rule, 2026-11-24): a fix round whose diff touches only tests, comments, docs or `CHANGELOG.md`, with no change to any non-test source line that compiles into the app (code, CMake, `.ui`, shaders, data files), after `cpp-dev` already ran `ctest` green on that tree. It needs no new `qa-verifier` run and no new full review: the orchestrator may commit once `reviewer` confirms the diff is trivial (a short check on Sonnet), or without review when only docs or changelog changed. Any change to non-test source behaviour, including a "tiny" one, still needs review and QA as above. Edits that change test expectations to make a failing test pass are not trivial.
- Fix rounds resume the same `cpp-dev`, `reviewer` and `qa-verifier` with SendMessage (keeps context). Use a fresh agent once the old one is above about 400k tokens (`cpp-dev`: about 250k, and for a further large implementation step about 150k). Split a Qt wiring step that covers more than about ten dialog paths into dialog wiring and QA-script/coverage parts (one run reached 596k tokens and 45 minutes, 2026-11-29).
- A QA FAIL can be a wrong expectation in the brief: check the expectation against the code or specialist note before a fix round. When a brief contains a switch default, check it against the specialist note line by line.
- `cpp-dev` time cap (user, 2026-11-24): an open-ended investigation (bisecting a leak, chasing an unexplained bug) stops after about 20 minutes of work or two failed hypotheses and returns `NEEDS_DECISION:` with the ruled-out list and a recommended fallback.
- Unverified WE/WC3 behaviour goes in one switchable function plus a pinning test.
- "Premise did not reproduce" from `cpp-dev` is accepted only with tests that pin the current behaviour.
- For a "still broken" report, check with `git merge-base --is-ancestor <fix> <user's build commit>` whether the user's build had the fix.
- Usage limit or outage: a 429 or 403 means resume the same agent after the reset or re-login. When the user says the limit is near, start no new subagents.
- QA tries every manual check itself first (in-process hooks, offscreen captures, read-only UIA), including finding test data and making file edits (user request, 2026-11-08). A check that needs input (guardrails "Verification without the user": no simulated input on hidden or offscreen windows) goes back to `cpp-dev` as an in-process test or hook, not to the user (2026-11-09, 2026-11-26). Loading in the real game is checked by launching Warcraft III 3.0.1 or its World Editor on sandbox map copies (never save, never real maps; the orchestrator warns the user in chat first). Before handing anything over, the orchestrator sorts checks into automatable, blocked by a rule, and truly user-only; only the last group goes to the user as a short list with exact inputs named. The change is described as unverified until they confirm.
- `qa-verifier` `NEEDS_HOOK` goes to `cpp-dev` to add an in-process test for that check, then QA reruns. It is not a pass.
- Brief rules: game-load briefs name `.claude/tools/ui-capture/README.md` and the WarMash method up front (a brief without them cost a COULD-NOT-RUN on 2026-11-24); exception-class (path/encoding) fix briefs say "grep all callers/the whole dialog chain"; string/field storage briefs say "grep every place the field is emitted into script/save text" (a missed Lua-script writer cost a REJECT round on 2026-11-24); cpp-dev briefs ask for a RED run of the new test on the old code when cheap; when a writer or generator change is meant to keep bytes identical, the cpp-dev brief asks up front for a whole-output golden test proven against the previous build, so the "tests pin that" condition of the full-sweep exception is met without an extra test-only round (its other conditions still apply); briefs for GUI behaviour changes ask cpp-dev for first-round in-process coverage of every dialog path, including clicking real modal dialogs and the accepted path (a missed one cost a NEEDS_HOOK round on 2026-11-24), and name window-rectangle sampling for offscreen runs; QA briefs for features that analyse map content run them on copies of the user's real maps (2026-11-25: this found two audio false-"unused" bugs that unit tests and review missed); a brief that adds data shown in a window names the in-process hook it needs; a brief that preserves data across copy paths asks for import/merge collision tests in the first round (both 2026-11-26); when a change makes a new source of files reach a parser or decoder (for example textures from a model's folder or a pack), the first-round `cpp-dev` brief asks for damaged and truncated input handling with tests (2026-11-28: missing it cost a QA FAIL round, about 40 minutes); when a feature parses user files unasked (folder listing, thumbnails, previews), the first-round `cpp-dev` brief also asks for a check at the consumer level (mesh, skeleton, renderer), not only parser tests, plus a crafted-file sweep through the app under a memory cap, and a stricter check also needs a stock-model sweep proving nothing that draws today is refused; QA briefs for UI changes ask in the first round to view every new state capture in all four themes; `cpp-dev` briefs ask that a new offscreen hook is run once before the report (the last three added 2026-11-28 from the session retrospective).
- Brief rules added 2026-11-28: a change to per-model GPU data or object lifetime asks `cpp-dev`, in the first round, for a repeated-browse memory measurement and an offscreen hook exercising every destroying path (a leak cost one extra round); read-only design work (mockups) for the next ticket may run while `cpp-dev` implements the current one; new or changed viewport, mouse or keyboard behaviour asks `cpp-dev`, in the first round, for in-process coverage of the input routing (a `NEEDS_HOOK` cost an extra `cpp-dev`, review and QA round).
- Brief rules added 2026-11-29: the Risky planning run uses an agent that can write (`general-purpose` with `opus`, or `wc3-format-specialist`, which has no Write tool and would write through Bash: Needs verification). It writes the full plan, implementation briefs and acceptance cases to a spec file in the session scratchpad and returns at most 30 lines (decisions and the path); `cpp-dev`, `reviewer` and QA briefs point to that file (a 150-line plan returned into the main context and then rewritten as a spec cost the orchestrator twice). It splits an implementation step that combines logic, dialog wiring and more than about 10 new tests into a logic step and a dialog/coverage step (a step planned as under 150k reached 361k tokens, import v2). A QA brief for a visual comparison of more than five items says to report and stop above about 400k tokens, or to split the set (one run reached 546k and 39 minutes). Planner token estimates for `cpp-dev` steps have run about 3x low (steps planned at 110k, 120k, 90k and 70k used about 340k, 350k, 213k and 250k, 2026-11-29), so a planning run states estimates as expected total tokens including reading, builds and hook runs, and splits any step expected above about 300k.
- A fix brief that makes a function stricter (new throw or error result), also when it copies a reviewer's suggested fix, asks `cpp-dev` to check every caller of the result (2026-11-26: a copied "throw on failed decode" suggestion cost a QA FAIL round).
- Build lock (2026-11-29): a `cpp-dev` report that leaves the lock behind stalls the other agents, so briefs say delete it right after each build (guardrails "Builds").
- Stop and ask on `NEEDS_DECISION` or `NEEDS_GAME_TEST`.
- Keep the orchestrator's context small: subagents report under 25 lines and the orchestrator does not read build logs.

## Limits
- The orchestrator-only rule lives in `CLAUDE.md` as an instruction; nothing mechanically enforces it. The orchestrator still uses read-only lookups, Grep and git.
- `.claude/settings.json` mechanically denies Read and Grep on `.pen` (archived Pencil files), configuring or building any auto-running preset (`Release`, `ReleaseTracing`, `Debug`, `RelWithDebInfo`: `HIVEWE_AUTO_RUN_AFTER_BUILD` defaults to ON, only `Agent` sets it OFF), pushing to `upstream`, force, mirror, `+refspec` and `:`-delete pushes, deleting `main` on origin, changing repo visibility, `gh auth switch`, and killing `HiveWE`, Warcraft III or `code` by image name. `--force-with-lease` is on "ask". Deny patterns match the whole command line, so a commit message containing the literal text of such a push in the same command is blocked too: commit and push in separate commands.
- Lendrill's push-guard hook was not ported: it was disabled there for causing too many prompts.
- Only one build and one designer can run at a time, so development runs sequentially.
- No automated UI testing exists. A headless `data/test map` load/save round-trip test would be the biggest verification upgrade.

## Sources

What each agent's process drew on. `wc3-format-specialist` and `designer` are essentially ours: nothing suitable exists for WC3 formats or Qt-faithful mockups. Collections such as wshobson/agents and VoltAgent/awesome-claude-code-subagents were rejected as generic personas for the wrong toolchain.

- `reviewer`: Qt's [qt-cpp-review rules](https://github.com/TheQtCompanyRnD/agent-skills) (vendored, BSD-3, in `references/qt-review-rules.md`), [chrxh/alien reviewer](https://github.com/chrxh/alien/blob/HEAD/.claude/agents/reviewer.md).
- `cpp-dev`: obra/superpowers [implementer prompt](https://github.com/obra/superpowers/blob/HEAD/skills/subagent-driven-development/implementer-prompt.md) and test-driven-development.
- `qa-verifier`: superpowers [verification-before-completion](https://github.com/obra/superpowers/blob/HEAD/skills/verification-before-completion/SKILL.md), [Jinja2Cpp verifier](https://github.com/jinja2cpp/Jinja2Cpp/blob/HEAD/.claude/agents/verifier.md) (ideas only, MPL).
- `release-manager`: public release-manager agents (Donchitos Claude-Code-Game-Studios, mampfes, thedevelobear) for the failure path.
- `docs-keeper`: Anthropic [claude-md-improver update guidelines](https://github.com/anthropics/claude-plugins-official/blob/HEAD/plugins/claude-md-management/skills/claude-md-improver/references/update-guidelines.md), superpowers writing-skills.
- `build-engineer`: [Yuzu build-ci](https://github.com/DevNullLtd/Yuzu) and Jinja2Cpp ci-triage failure classes (ideas only; AGPL and MPL).
- `wc3-format-specialist`: reference list in the agent file (WC3MapSpecification, War3Net, mdx-m3-viewer, StormLib, WC3MapTranslator). wenbinio/wc3 has no license and was not used.
- `designer`: our own process (HTML/CSS mockups limited to QSS-expressible CSS, headless Chromium render); Pencil was used until 2026-11-22.
