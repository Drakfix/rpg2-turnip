# AGENTS.md: rules for every coding agent in this repo

Read by **Codex** (natively) and by **Claude Code** (through `CLAUDE.md`, which imports this file).
This is the single source of truth both agents share. Anything one agent learns that the other
needs belongs here or in `docs/`, not in one agent's private memory.

## The project in five lines

- Tuned **Turnip** (Mesa Vulkan) builds for the **Retroid Pocket G2** (Adreno A22, chip id
  `0x43030b00`, Mesa entry `FD735`, a7xx gen2). Public repo `Drakfix/rpg2-turnip`.
- `patches/` = shipped patches (applied in order by `scripts/build_turnip.sh`),
  `patches-exp/` = experiments not in a release.
- Builds run in WSL Ubuntu under `~/turnip-build` (NDK r30, Mesa checkout, meson venv).
- Measurements are taken on the real device over wireless adb; results go to `results/`,
  conclusions to `docs/FINDINGS.md` (newest first), methodology in `docs/TESTING.md`.
- Main test target: Eden (Switch emulator), installed under package `com.miHoYo.Yuanshen`.
  Eden's library on the G2: Odyssey, Skyward Sword HD, Dragon Quest Monsters, Shadow Generations,
  Crystal Project. **BOTW and Persona 5 Royal run in Peanuts Native**, not Eden.

## Hard rules (both agents, no exceptions)

### The device
- Only write to `/data/local/tmp` and `/sdcard/Download/...` on the G2.
  **Never write under `/sdcard/Android/data/`**: it once crashed MediaProvider and left the
  adopted SD card unmountable. Any recovery action on the device needs the user's go-ahead.
- Check `getprop ro.serialno` before acting: another device on the LAN advertises over mDNS;
  never connect to it. The G2's serial is in `.handoff/local.json` (git-ignored, never in this
  public file); `agents.py lock` checks the connected device against it.
- **One agent drives the G2 at a time.** Take the device lock first:
  `python scripts/agents.py lock --owner <claude|codex> --why "..."`, release it with `unlock`.
  If the lock is held by the other agent, do not touch adb; hand the step over instead.
- Drivers are installed by the user (or the Eden UI automation), never by copying into app folders.

### Git and privacy
- Never commit `release-keys/`, `tools/`, `out/`, `logs/`, `fanapp/`, `g2-fan-curve/`,
  the third-party drivers folder, or `results/**/shots/` (all in `.gitignore`).
- Before every commit, scan staged files for the device serial, LAN IPs, keys and tokens.
- `.gitattributes` pins LF: do not convert `.sh` / `.patch` files to CRLF.
- Commit or push only when the user asks. Never publish a GitHub release without asking.
- Text posted from the user's GitHub account (issues, comments, release notes) is in the
  **first person singular as the user** ("I tested..."), no AI note; the README holds the
  single AI-assistance disclaimer. Draft, show the user, post only after approval.

### Measurements
- The GPU clock governor (msm-adreno-tz, 255-950 MHz, not pinnable) causes most variance.
  Never report a speed win from a single run. Alternate A-B-A-B, compare at similar clocks.
- At a frame cap compare **GPU work per frame** (MHz x busy / FPS), not FPS.
- Lean protocol: state the question and a stop rule before running; 30 s recordings at
  Super Mario Odyssey 2X; for our own patches toggle via `debug.mesa.*` props on ONE build;
  BOTW only for flicker checks. `scripts/cooldown.py` stops below 20% battery.
- A finding is not done until it is written into `docs/FINDINGS.md` with the raw run files.
- Any patch that changes image layout, tiling or UBWC must pass `test/tu_viewcheck` with zero
  self-check failures and match the stock driver's hashes before game testing. Game stills
  are not proof: 0008 looked right in Odyssey and still gave wrong colors in 15 of 18 cases.
- Before a deep dive into one scene, confirm some reference driver is actually faster there.
  If none is, the dive has nothing to find (P5R Central Street, 2026-12-04).

## Environment gotchas

- adb: `tools/platform-tools/adb.exe`. From Git Bash set `MSYS_NO_PATHCONV=1` or
  `/data/local/tmp` gets rewritten to a Windows path.
- Run WSL scripts from PowerShell as `wsl -d Ubuntu -- bash /mnt/c/...`; inline multi-statement
  commands get mangled. Same for multi-statement `adb shell`: push a script and run it.
- `build_turnip.sh` resets to whatever commit `~/turnip-build/mesa` has checked out: leave it
  detached at the intended base (currently `ade68f7f4f`), never on a local patch commit.
- **Do not turn the G2's screen off during tests** (no `KEYCODE_SLEEP`): Retroid's bypass
  charging switches to real charging on screen off and the device heats up instead of cooling.
  Cool on a dimmed static screen (Android Settings) and keep it awake with `input keyevent 0`.
- Mesa main refuses `-Db_lto=true`. CPU has no SVE: `-mcpu=cortex-a720+nosve`.

## Key commands

| What | Command |
|---|---|
| Build a driver zip | `wsl -d Ubuntu -- bash /mnt/c/.../scripts/build_turnip.sh <variant>` |
| Smoke / micro bench | `test/build_smoke.sh`, then `test/run_isolated.sh` on device |
| Mutable-view correctness | `test/build_viewcheck.sh`, then `./tu_viewcheck <driver.so>` on device |
| Record a game run | `python scripts/gamemon.py --label <name> --seconds 30` |
| Eden A/B run | `python scripts/eden_variant.py --game smo --label <name>` |
| Compare runs | `python scripts/compare_runs.py` / `gamemon.py --compare` |

## Working together (Claude Code + Codex)

The full guide, including which model to pick for which job, is
[`docs/AGENT-WORKFLOW.md`](docs/AGENT-WORKFLOW.md). The protocol in short:

1. **The baton.** `.handoff/CURRENT.md` (git-ignored) says who owns the current task, what is
   done, what is next, and what not to touch. Read it at the start of every session; update it
   before you stop. Create one with `python scripts/agents.py handoff --to <agent> --task "..."`.
2. **One writer per file set.** Only the agent holding the baton edits the files it names.
   The other agent may read, review and answer questions.
3. **Cross-review.** A patch that goes into `patches/` (not `patches-exp/`) gets a review from
   the *other* agent before it ships: `python scripts/agents.py review <claude|codex>`.
4. **Ask, don't guess.** To get a second opinion without handing over the task:
   `python scripts/agents.py ask <claude|codex> "question"` (read-only, answer saved to
   `.handoff/replies/`).
5. **Leave evidence.** Every claim in a handoff points at a file: a commit, a results JSON,
   a log, a FINDINGS section. "It's faster" with no run file is not a handoff.
6. **Commit trailers** name the agent that wrote the change
   (`Co-Authored-By: Claude ...` or `Co-Authored-By: Codex ...`).
