# Working with two coding agents: Claude Code + Codex

How this project splits work between Claude Code and Codex, how work passes from one to the
other, and which model to pick for which job. The shared rules both agents follow are in
[`AGENTS.md`](../AGENTS.md); this page is for the person running them.

## The idea in one picture

```
            you (decide, test on the G2, approve releases)
                │
      ┌─────────┴──────────┐
      ▼                    ▼
  Claude Code  ◄──baton──►  Codex          .handoff/CURRENT.md  = who owns what, what's next
      │    ▲                │   ▲           .handoff/DEVICE.lock = who may use adb right now
      │    └── review/ask ──┘   │           .handoff/replies/    = answers from the other agent
      └──── AGENTS.md (shared rules, read by both) ───┘
```

- **One owner at a time.** Whoever holds the baton edits the files; the other reviews or answers.
- **One device driver at a time.** The G2 is a single shared resource; the lock prevents two
  agents from switching drivers or running benchmarks on top of each other.
- **Cross-vendor review.** A patch written with one model family gets reviewed by the other.
  They make different mistakes, which is the point of having both.
- **Everything is a file.** Handoffs point at commits, results JSONs and FINDINGS sections, so
  either agent can pick up cold.

## The loop

1. **Plan** (one agent, high effort): state the question, the patch idea, and the stop rule.
   Write it into the baton: `python scripts/agents.py handoff --to codex --task "..."`.
2. **Build** (baton owner): write the patch in `patches-exp/`, build, smoke test.
3. **Review** (the *other* agent): `python scripts/agents.py review codex --commit <sha>`
   (or `review claude`). Fix or argue each point.
4. **Measure** (whoever takes the device lock): one planned A-B-A-B run per `docs/TESTING.md`.
5. **Write up**: results JSONs + a dated `docs/FINDINGS.md` entry. Promote to `patches/` only
   after review + measurement. Releases and GitHub posts only with your approval.

You don't have to use both agents for every step. Use the second one where a second opinion
is cheap and a mistake is expensive: patch design, patch review, and reading benchmark numbers.

## Which model for which job

Models available to you today (December 2026):

| | Claude Code | Codex |
|---|---|---|
| Strongest | **Fable 5.2** (`--model fable`): most capable, slowest, most expensive (2x Opus) | **GPT-6.2-Astra**: "most capable for complex coding", 272K context |
| Workhorse | **Opus 5.5** (`opus`): default; strong coding + agentic work, 1M context | **GPT-6.2-Sol**: "fast go-to for coding and everyday work", 500K context |
| Fast | **Sonnet 5.5** (`sonnet`): about half the cost of Opus, good everyday coding | |
| Cheap | **Haiku 5.5** (`haiku`): very cheap, for bulk/simple jobs | GPT-6-Luna: "fast and affordable for easier tasks" |
| Screens | (all Claude models read screenshots) | **GPT-6.1-Terra**: "excels at visual understanding and computer use" |

Effort (both tools): `low` · `medium` · `high` · `xhigh` · `max` (Codex also has `ultra`).
Higher effort helps on hard reasoning and wastes time on routine work. Opus 5.5 defaults to
`medium` effort; set it higher for real driver work.

The Codex descriptions are OpenAI's own, from your Codex install. I haven't measured the GPT
models myself, so treat their rows below as a starting point and adjust from the scorecard.

### Routing table for this project

| Job | First choice | Second opinion / alternative | Why |
|---|---|---|---|
| Design a Mesa/ir3/Turnip patch (read compiler passes, find the knob, reason about A7xx hardware) | Claude **Fable 5.2** high, or **Opus 5.5** xhigh | Codex **Astra** high reviews the design | Hardest reasoning in the project; worth a second family looking at it |
| Implement a patch you already designed | Codex **Astra** medium, or Claude **Opus 5.5** high | the other one reviews | Well-specified coding; either is strong |
| Review a patch before it goes into `patches/` | **the other family** at high (`agents.py review`) | | Different blind spots; `codex exec review` is built for this |
| Build broke / WSL / meson / NDK error | Claude **Sonnet 5.5** or Codex **Sol** medium | escalate to Opus/Astra if 2 tries fail | Mostly mechanical, log reading |
| GPU hang, crash, flicker from logs/dumps | Claude **Opus 5.5** high | Codex **Astra** high, independently, then compare | Debugging benefits from two independent hypotheses |
| Drive the G2 (adb, Eden automation, cooldown, recording) | Claude **Opus 5.5** medium (holds the device history) | Codex **Terra** when the job is mostly reading screens | Needs care more than brilliance; the lock matters more than the model |
| Read results, decide if a change is real | Claude **Opus 5.5** high | the other agent re-reads the same JSONs (`agents.py ask`) | Overclaiming from clock-governor noise has happened before |
| Write FINDINGS / README / release notes | Claude **Sonnet 5.5** or Codex **Sol** low | | Writing, not reasoning; you approve anything public |
| Bulk chores: grep logs, rename, summarise 50 result files | Claude **Haiku 5.5** or Codex **Luna** / **Sol** low | | Cheap and fast; check the output |
| Research upstream Mesa MRs, other community drivers | Claude **Opus 5.5** (web search) | | Needs reading and judgement about sources |

Rules of thumb:

- **Start one level lower than you think**, escalate after a failed attempt. Escalate the
  *effort* before you escalate the *model*.
- **Never use the top tier for babysitting** (waiting on cooldowns, watching runs).
- **Don't let both agents work on the same hard problem in the same files.** Have them work
  independently (read-only `ask`) and compare, or have one write and one review.
- **Subscription limits, not dollars, are usually the constraint.** When one tool's limit runs
  out, hand the baton to the other instead of stopping.

## Commands (`scripts/agents.py`)

```powershell
python scripts/agents.py status                     # baton, device lock, git state
python scripts/agents.py handoff --to codex --task "Implement 0008 from the design in .handoff/CURRENT.md"
python scripts/agents.py lock --owner claude --why "A-B-A-B of 0007 at SMO 2X"
python scripts/agents.py unlock --owner claude
python scripts/agents.py ask codex "Does patches-exp/0007 break mutable images that are later sampled as a different format?"
python scripts/agents.py ask claude --tier deep "Re-read results/.../*-0007-* and say whether the win is real"
python scripts/agents.py review codex --commit HEAD
python scripts/agents.py review claude --uncommitted
```

Tiers map to models like this (edit `TIERS` in the script to change them):

| `--tier` | Claude | Codex |
|---|---|---|
| `cheap` | haiku, low | gpt-6-luna, low |
| `fast` | sonnet, medium | gpt-6.2-sol, medium |
| `deep` (default for ask/review) | opus, high | gpt-6.2-astra, high |
| `max` | fable, high | gpt-6.2-astra, xhigh |
| `vision` | opus, medium | gpt-6.1-terra, medium |

`ask` and `review` run the other agent **read-only** (Codex `--sandbox read-only`,
Claude `--permission-mode plan`): it can read the repo but not change it or touch the device.
Answers go to `.handoff/replies/` and every call is logged in `.handoff/calls.jsonl`.

## Scorecard: let the routing learn

The table above is a hypothesis. When an `ask` or `review` was clearly right or clearly wrong,
add a line to `.handoff/scorecard.md`:

```
2026-12-03  review  codex gpt-6.2-astra high  0007 UBWC   caught missing format-list check  ✔
2026-12-04  design  claude opus xhigh         0008 lrz    proposed knob doesn't exist on a7xx  ✘
```

After a dozen entries, move the rows of the routing table that the evidence disagrees with.

## Starting a session

Paste this as the first message to whichever agent you open:

> Read AGENTS.md, run `python scripts/agents.py status`, and read `.handoff/CURRENT.md`.
> Continue the task if the baton is yours; otherwise tell me what's pending.
