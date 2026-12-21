# Pipeline pilot: blind Sonnet re-run of a finished module

Goal: does plan (Sonnet) -> draft (Sonnet) -> gate (script) -> review (Opus) produce a module as good as Opus
alone, for fewer tokens of the shared 5-hour limit? First module: mcctrl (small, 22 functions, 1 file).

## Stages (scripts in .claude-notes/scripts)
| stage | who | in | out |
|---|---|---|---|
| prep | `modprep` | firmware | `manifest.md/json` (functions incl. Ghidra-merged starts, pointer tables, data in code, K1 exports), `brief.md` |
| plan | Sonnet `re-planner` | manifest, brief, idioms | `pipeline/<m>/plan.json` + `plan.md`, Makefile, exports.exp, headers, file skeletons; `plancheck` must say PLAN OK |
| draft | Sonnet `re-drafter`, 1 session per file | plan, brief | C bodies, clean build |
| gate | `gate` | source | `report.md`: build, coverage vs manifest, fwcmp, one-sided diffs, prxcmp |
| match (optional) | Sonnet `re-matcher` | report | closer C; gate again (`report-draft.md` keeps the first) |
| review | Opus, no edits | report, plan, run answers, fwdiff | `review.md`: OK / BUG / UNSURE per function, verdict |
| cost, audit | scripts | `runs/*.json` + transcripts | tokens per session; permission denials + any touch of the main repo |

Every model stage is a headless `claude -p` session: own context, no Agent tool, no MCP, file tools denied on
the main repo (pipeline.conf DENY), git log/show denied, Bash only for the scripts + read-only commands.

## Run (mcctrl; the pilot is already set up)
    cd ~/dev/src/uofw-pilot/mcctrl
    .claude-notes/scripts/pipeline mcctrl kd/mcctrl plan      # check plan.md before going on (optional)
    .claude-notes/scripts/pipeline mcctrl kd/mcctrl draft gate
    .claude-notes/scripts/pipeline mcctrl kd/mcctrl match     # optional, then gate runs again
    .claude-notes/scripts/pipeline mcctrl kd/mcctrl review cost audit
Re-create from scratch: `rm -rf ~/dev/src/uofw-pilot/mcctrl` then, in the main repo,
`.claude-notes/scripts/pilot-setup mcctrl kd/mcctrl 79ccb960^`. Another module: same with its commit's parent
(mesg_led e40c5be8^, vshbridge_msapp 839aa06f^).
Don't start it next to a long Opus session: the limit is shared (yesterday's run died on it).

## Compare with the Opus baseline (pipeline/mcctrl-opus-baseline/report.md)
- Opus mcctrl (79ccb960): build clean, 22/22 covered, 6/22 exact, 168/1221 words (13.8%), prxcmp identical.
- Pilot: same numbers from `report.md` (and `report-draft.md` before matching), review.md verdict + BUG count,
  `pipeline ... cost` (calls, cache read, output, $; the review row is the Opus share), audit clean.
- Diff of the two sources: `diff ~/dev/src/uofw/src/kd/mcctrl/mcctrl.c ~/dev/src/uofw-pilot/mcctrl/src/kd/mcctrl/mcctrl.c`
  (names differ; look at structure, structs, K1, error codes).
- Opus's own cost for mcctrl is not separable (batched with other modules in one session), so compare the
  pilot against the 5-hour budget instead: a module should cost well under 1/10 of it.
