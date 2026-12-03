#!/usr/bin/env python3
"""Coordinate Claude Code and Codex on this repo.

  status                         baton, device lock, git state, latest replies
  handoff --to AGENT --task T    archive the old baton, write a new .handoff/CURRENT.md
  lock --owner AGENT --why W     take the G2 device lock (checks the connected serial)
  unlock --owner AGENT           release it
  ask AGENT [--tier T] "Q"       ask the other agent, read-only; answer in .handoff/replies/
  review AGENT [--commit SHA | --uncommitted | --base BR]   read-only code review

AGENT is claude or codex. See docs/AGENT-WORKFLOW.md.
"""
import argparse
import datetime as dt
import glob
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HANDOFF = ROOT / ".handoff"
BATON = HANDOFF / "CURRENT.md"
LOCK = HANDOFF / "DEVICE.lock"
REPLIES = HANDOFF / "replies"
CALLS = HANDOFF / "calls.jsonl"
LOCAL = HANDOFF / "local.json"  # {"serial": "..."}: never committed
ADB = ROOT / "tools" / "platform-tools" / "adb.exe"

AGENTS = ("claude", "codex")

# tier -> (claude model alias, claude effort, codex model, codex effort)
TIERS = {
    "cheap":  ("haiku",  "low",    "gpt-6-luna",    "low"),
    "fast":   ("sonnet", "medium", "gpt-6.2-sol",   "medium"),
    "deep":   ("opus",   "high",   "gpt-6.2-astra", "high"),
    "max":    ("fable",  "high",   "gpt-6.2-astra", "xhigh"),
    "vision": ("opus",   "medium", "gpt-6.1-terra", "medium"),
}

READ_ONLY_PREAMBLE = """You are being consulted as a second opinion on the rpg2-turnip project
(tuned Mesa Turnip drivers for the Retroid Pocket G2). {caller} is the agent asking.
First read AGENTS.md for the project rules. If .handoff/CURRENT.md exists, it describes the
task in progress.

This is a READ-ONLY consultation: do not edit, create or delete files, do not commit, and do
not run adb or anything else that touches the device. Answer the question directly. Back each
claim with evidence (file:line, a commit, a results file). Say plainly when you are unsure or
when the evidence does not support a conclusion.

Question:
"""

REVIEW_PROMPT = """Review this change to the rpg2-turnip project (tuned Mesa Turnip drivers for
the Retroid Pocket G2, Adreno A22 = Mesa FD735, a7xx gen2). Read AGENTS.md for context.
Read-only: do not edit files or run anything that touches the device.

Look for: correctness bugs, behaviour that leaks to GPUs other than the A22, Mesa API misuse,
cache-key / shader-cache issues, missing guards, and claims in docs or commit messages that the
results files do not support. List findings most severe first with file:line; say "no findings"
if there are none. {focus}

{diff}"""


def now():
    return dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")


def stamp():
    return dt.datetime.now().strftime("%Y%m%d-%H%M%S")


def git(*args):
    r = subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    return r.stdout.strip()


def other(agent):
    return "codex" if agent == "claude" else "claude"


def find_codex():
    if os.environ.get("CODEX_BIN"):
        return os.environ["CODEX_BIN"]
    found = shutil.which("codex")
    if found:
        return found
    pattern = os.path.join(os.environ.get("LOCALAPPDATA", ""), "OpenAI", "Codex", "bin", "*", "codex.exe")
    hits = sorted(glob.glob(pattern), key=os.path.getmtime, reverse=True)
    if hits:
        return hits[0]
    sys.exit("codex CLI not found: set CODEX_BIN to the path of codex.exe")


def find_claude():
    found = os.environ.get("CLAUDE_BIN") or shutil.which("claude")
    if not found:
        sys.exit("claude CLI not found: set CLAUDE_BIN or install Claude Code")
    return found


def log_call(entry):
    HANDOFF.mkdir(exist_ok=True)
    with CALLS.open("a", encoding="utf-8") as f:
        f.write(json.dumps(entry) + "\n")


# ---------------------------------------------------------------- status

def cmd_status(_args):
    print(f"== git: {git('rev-parse', '--abbrev-ref', 'HEAD')} @ {git('log', '-1', '--format=%h %s')}")
    dirty = git("status", "--porcelain")
    print(f"   {len(dirty.splitlines())} changed file(s)" if dirty else "   clean")

    print("\n== device lock")
    if LOCK.exists():
        lk = json.loads(LOCK.read_text(encoding="utf-8"))
        print(f"   held by {lk['owner']} since {lk['since']}: {lk['why']}")
    else:
        print("   free")

    print("\n== baton (.handoff/CURRENT.md)")
    if BATON.exists():
        lines = BATON.read_text(encoding="utf-8").splitlines()
        print("\n".join("   " + l for l in lines[:25]))
        if len(lines) > 25:
            print(f"   ... ({len(lines) - 25} more lines)")
    else:
        print("   none: start one with `agents.py handoff --to <agent> --task ...`")

    if REPLIES.exists():
        recent = sorted(REPLIES.glob("*.md"), key=os.path.getmtime, reverse=True)[:5]
        if recent:
            print("\n== latest replies")
            for p in recent:
                print(f"   {p.relative_to(ROOT)}")


# ---------------------------------------------------------------- handoff

BATON_TEMPLATE = """# Baton

- **Owner (works on it next):** {to}
- **From:** {frm}
- **Updated:** {when}
- **Git:** `{branch}` @ `{head}`; {dirty}

## Task
{task}

## State: what is done (with evidence: commits, results files, FINDINGS sections)
{notes}

## Next steps
-

## Files the owner may edit
-

## Do not touch / open questions
-
"""


def cmd_handoff(args):
    HANDOFF.mkdir(exist_ok=True)
    frm = args.frm or other(args.to)
    if BATON.exists():
        (HANDOFF / "log").mkdir(exist_ok=True)
        dest = HANDOFF / "log" / f"{stamp()}-baton.md"
        shutil.move(str(BATON), dest)
        print(f"archived previous baton -> {dest.relative_to(ROOT)}")
    dirty = git("status", "--porcelain")
    BATON.write_text(BATON_TEMPLATE.format(
        to=args.to, frm=frm, when=now(),
        branch=git("rev-parse", "--abbrev-ref", "HEAD"),
        head=git("log", "-1", "--format=%h %s"),
        dirty=f"{len(dirty.splitlines())} uncommitted file(s)" if dirty else "working tree clean",
        task=args.task, notes=args.notes or "- "), encoding="utf-8")
    print(f"wrote {BATON.relative_to(ROOT)}: fill in State / Next steps / Files before stopping")


# ---------------------------------------------------------------- device lock

def connected_serials():
    """Return {adb target: ro.serialno} for every connected device."""
    adb = str(ADB) if ADB.exists() else (shutil.which("adb") or "")
    if not adb:
        return None
    out = subprocess.run([adb, "devices"], capture_output=True, text=True).stdout
    targets = [l.split()[0] for l in out.splitlines()[1:] if l.strip().endswith("device")]
    serials = {}
    for t in targets:
        r = subprocess.run([adb, "-s", t, "shell", "getprop", "ro.serialno"],
                           capture_output=True, text=True, timeout=20)
        serials[t] = r.stdout.strip()
    return serials


def cmd_lock(args):
    HANDOFF.mkdir(exist_ok=True)
    if LOCK.exists():
        lk = json.loads(LOCK.read_text(encoding="utf-8"))
        if lk["owner"] != args.owner and not args.force:
            sys.exit(f"device is locked by {lk['owner']} since {lk['since']}: {lk['why']}\n"
                     f"hand the step over, or ask the user before using --force")
    target = None
    if LOCAL.exists():
        want = json.loads(LOCAL.read_text(encoding="utf-8")).get("serial")
        serials = connected_serials()
        if serials is None:
            print("warning: adb not found, serial not checked")
        else:
            matches = [t for t, s in serials.items() if s == want]
            if matches:
                target = matches[0]
                print(f"G2 found at adb target {target} (use `adb -s {target}`)")
            else:
                print("warning: the G2 is not connected (or only another device is). "
                      "Lock taken, but connect and check the serial before running anything.")
    else:
        print("warning: .handoff/local.json has no serial; the device is not checked")
    LOCK.write_text(json.dumps({"owner": args.owner, "why": args.why, "since": now(),
                                "adb_target": target}, indent=2), encoding="utf-8")
    print(f"device locked by {args.owner}")


def cmd_unlock(args):
    if not LOCK.exists():
        print("device was not locked")
        return
    lk = json.loads(LOCK.read_text(encoding="utf-8"))
    if lk["owner"] != args.owner and not args.force:
        sys.exit(f"lock belongs to {lk['owner']}, not {args.owner}")
    LOCK.unlink()
    print("device unlocked")


# ---------------------------------------------------------------- ask / review

def run_agent(agent, tier, prompt, kind, review_target=None):
    REPLIES.mkdir(parents=True, exist_ok=True)
    c_model, c_effort, x_model, x_effort = TIERS[tier]
    out = REPLIES / f"{stamp()}-{kind}-{agent}.md"
    t0 = time.time()

    if agent == "codex":
        model, effort = x_model, x_effort
        base = [find_codex(), "exec"]
        if review_target:
            cmd = base + ["review", *review_target]
        else:
            cmd = base + ["--sandbox", "read-only"]
        cmd += ["-m", model, "-c", f'model_reasoning_effort="{effort}"', "-o", str(out)]
        stdin = None
        if not review_target:
            cmd.append("-")
            stdin = prompt
        print(f"asking codex ({model}, {effort})... this can take several minutes")
        r = subprocess.run(cmd, cwd=ROOT, input=stdin, capture_output=True, text=True,
                           encoding="utf-8", errors="replace")
        if not out.exists() or not out.read_text(encoding="utf-8").strip():
            out.write_text(r.stdout or r.stderr, encoding="utf-8")
    else:
        model, effort = c_model, c_effort
        cmd = [find_claude(), "-p", "--model", model, "--effort", effort,
               "--permission-mode", "plan", "--output-format", "text"]
        print(f"asking claude ({model}, {effort})... this can take several minutes")
        r = subprocess.run(cmd, cwd=ROOT, input=prompt, capture_output=True, text=True,
                           encoding="utf-8", errors="replace")
        out.write_text(r.stdout if r.stdout.strip() else r.stderr, encoding="utf-8")

    secs = round(time.time() - t0)
    log_call({"when": now(), "kind": kind, "agent": agent, "model": model, "effort": effort,
              "tier": tier, "exit": r.returncode, "seconds": secs,
              "reply": str(out.relative_to(ROOT)), "prompt": (prompt or " ".join(review_target or []))[-300:]})
    print(f"exit {r.returncode} after {secs}s -> {out.relative_to(ROOT)}\n")
    print(out.read_text(encoding="utf-8"))
    return r.returncode


def cmd_ask(args):
    question = args.question
    if question == "-":
        question = sys.stdin.read()
    prompt = READ_ONLY_PREAMBLE.format(caller=other(args.agent)) + question
    sys.exit(run_agent(args.agent, args.tier, prompt, "ask"))


def cmd_review(args):
    focus = f"Focus: {args.focus}" if args.focus else ""
    if args.agent == "codex" and not focus:
        # Codex's built-in reviewer; it refuses extra instructions next to a target,
        # so a --focus review goes through the prompt path below instead.
        if args.commit:
            target = ["--commit", git("rev-parse", args.commit)]
        elif args.base:
            target = ["--base", args.base]
        else:
            target = ["--uncommitted"]
        sys.exit(run_agent("codex", args.tier, None, "review", review_target=target))
    # Prompt path (Claude always, Codex with --focus): the diff goes into the prompt,
    # since Claude's plan mode cannot run git.
    if args.commit:
        diff = git("show", "--stat", "--patch", args.commit)
    elif args.base:
        diff = git("diff", f"{args.base}...HEAD")
    else:
        diff = git("diff", "HEAD") + "\n" + git("status", "--porcelain")
    if not diff.strip():
        sys.exit("nothing to review")
    prompt = REVIEW_PROMPT.format(focus=focus, diff=f"```diff\n{diff}\n```")
    sys.exit(run_agent(args.agent, args.tier, prompt, "review"))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)

    sub.add_parser("status").set_defaults(fn=cmd_status)

    h = sub.add_parser("handoff")
    h.add_argument("--to", choices=AGENTS, required=True)
    h.add_argument("--from", dest="frm", choices=AGENTS)
    h.add_argument("--task", required=True)
    h.add_argument("--notes", help="what is done so far, with evidence")
    h.set_defaults(fn=cmd_handoff)

    l = sub.add_parser("lock")
    l.add_argument("--owner", choices=AGENTS, required=True)
    l.add_argument("--why", required=True)
    l.add_argument("--force", action="store_true", help="only with the user's OK")
    l.set_defaults(fn=cmd_lock)

    u = sub.add_parser("unlock")
    u.add_argument("--owner", choices=AGENTS, required=True)
    u.add_argument("--force", action="store_true")
    u.set_defaults(fn=cmd_unlock)

    a = sub.add_parser("ask")
    a.add_argument("agent", choices=AGENTS)
    a.add_argument("question", help='the question, or "-" to read it from stdin')
    a.add_argument("--tier", choices=TIERS, default="deep")
    a.set_defaults(fn=cmd_ask)

    r = sub.add_parser("review")
    r.add_argument("agent", choices=AGENTS)
    g = r.add_mutually_exclusive_group()
    g.add_argument("--commit")
    g.add_argument("--uncommitted", action="store_true", help="default")
    g.add_argument("--base", help="review HEAD against this branch")
    r.add_argument("--focus", help="extra instructions, e.g. 'cache key correctness'")
    r.add_argument("--tier", choices=TIERS, default="deep")
    r.set_defaults(fn=cmd_review)

    args = p.parse_args()
    # replies contain characters a Windows code page console can't print
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    args.fn(args)


if __name__ == "__main__":
    main()
