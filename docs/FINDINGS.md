# Findings

A running log of what has been measured on the Retroid Pocket G2 and what it means.
Newest first. Raw runs are in [`results/`](../results).

The [December 3 driver test campaign recap](2026-12-03-COMPRESSION-CAMPAIGN.md)
covers the Peanuts Native baselines, Odyssey compression experiments, and
follow-up playtests.

## Device facts

- SoC: Snapdragon G2 Gen 2 (`SG6275P`, board `pineapple`), GPU node `qcom,adreno-gpu-gen7-11-0`,
  `gpu_model=Adreno22`. Stock Vulkan driver 762.31 reports chip id `0x43030b00`.
- Mesa maps that id to `FD735` (a7xx gen2, 3 CCUs), the same entry as the Snapdragon 8s Gen 3.
- CPU: 3× A520 (cores 0–2, 1.9 GHz), 4× A720 (3–6, 2.6 GHz), 1× X4 (7, 2.8 GHz). No SVE.
- GPU governor `msm-adreno-tz`, 255–950 MHz; it cannot be pinned without root.

## 2026-12-08: FauxVkTest Sponza curtain (issue #1 item 4): missing cache flush in SYSMEM (0001)

**Setup.** FauxVkTest 1.36 (Google Play, `com.faux.vktest`), TUNED v6.1 imported in the app, Speed
test (benchmark, 5 scenes x 3 rounds), screen recorded with the screen kept awake, frame at 26 s of
the `pipeline_barriers` scene (Sponza, 1920x1080, barrier option "Bottom to top"). Toggles by
`debug.mesa.*` props (a native app, so props reach the driver). The app's Samples entry for this
scene cannot load `scenes/sponza/Sponza01.gltf`; only the benchmark has it.

| Driver / props | Curtains | Benchmark (geomean) |
|---|---|---|
| v6.1, `tu.ubwc.int8 1` (v6 behaviour) | blocky | 8.16 ms |
| v6.1 defaults (0013 on) | blocky | (not read) |
| v6.1, `tu.debug noubwc` | blocky | 9.02 ms |
| Qualcomm system driver | **clean** | 8.03 ms |
| v6.1, every patch off by props (`trigwa,optpreamble`, `bandwidth`, swapchain 0, rb 0, int8 1) | **clean** | 7.53 ms |
| v6.1, only 0002/0004 off (`trigwa,optpreamble`) | blocky | 8.16 ms |
| v6.1, only 0001 off (`autotune.algo bandwidth`) | **clean** | 7.90 ms |
| v6.1 defaults + `tu.debug flushall` | **clean** | 8.22 ms |

Frames: `results/issue1/shots/sp_<tag>_26.png` (git-ignored).

**Cause.** Patch 0001 (`prefer_sysmem`) renders this scene in SYSMEM. The scene separates its
G-buffer pass and lighting pass with an execution-only barrier (BOTTOM_OF_PIPE -> TOP_OF_PIPE, no
access masks), which does not ask the driver to make the colour writes visible. In GMEM the resolve
hides that; in SYSMEM Turnip does not flush the colour cache (CCU) for such a barrier, so the next
pass samples stale cache lines: the square blocks. `flushall` removes them at no measurable cost
here. Strictly the app's barrier is insufficient, but Qualcomm's driver tolerates it.

**Side note.** With 0001 off the benchmark is faster (7.90 vs 8.16 ms; all patches off 7.53): the
issue reporter's `subpasses`/`pipeline_barriers` gap is SYSMEM on these subpass-heavy scenes.

**Fix: [`patches/0014`](../patches/0014-tu-flush-on-execution-only-barriers-on-adreno-a22.patch).**
On the A22, outside a render pass, a barrier whose source stages can write (graphics/compute) but
that requests no write flush is treated as "colour/depth/shader writes -> shader reads", so the CCU
gets flushed. `debug.mesa.tu.exec.barrier.flush 0` (`TU_EXEC_BARRIER_FLUSH=0`) restores upstream.
Build TUNED-v6x14 = v6.1 + 0014: `tu_smoke` PASS, 0 AHB errors, `tu_viewcheck` 19/19, 0 failures.

| FauxVkTest, v6x14 | Curtains | Benchmark |
|---|---|---|
| flush on (default) | **clean** | 8.16 ms |
| flush off (`... 0`) | blocky | 8.17 ms |

Eden, Super Mario Odyssey 2X (30 s + 20 s flicker capture, cooldown before each,
`results/com.miHoYo.Yuanshen/smo-v6x14-flush*-20261208-*.json`):

| Run (in order) | 0014 | FPS | GPU MHz | busy % | Mcycles/frame | flash events |
|---|---|---|---|---|---|---|
| flushon-1 | on | 29.9 | 638 | 74.4 | 15.87 | 0 |
| flushoff-1 | off | 35.3 | 693 | 80.7 | 15.84 | 0 |
| flushon-2 | on | 35.2 | 727 | 78.2 | 16.14 | 0 |
| flushoff-2 | off | 30.0 | 659 | 74.3 | 16.31 | 0 |

Means: on 16.01, off 16.08 Mcycles/frame: neutral, no flashes. **Verdict:** fixes the Sponza
curtains at no measured cost. Moved to `patches/` on 2026-12-08 (Claude self-review); released in
TUNED v6.2 (library identical to the tested v6x14).

**More games (2026-12-08).** Trails in the Sky 2nd Chapter Demo (GameNative, DXVK, Rolent save,
`TU_EXEC_BARRIER_FLUSH` 1/0 in the container's Environment tab, 30 s, GPU-bound at 950 MHz):

| Run (in order) | 0014 | FPS | busy % | Mcycles/frame |
|---|---|---|---|---|
| flushon-ab1 | on | 50.3 | 99.8 | 18.85 |
| flushoff-ab1 | off | 50.5 | 99.8 | 18.80 |
| flushon-ab2 | on | 50.4 | 99.8 | 18.83 |
| flushoff-ab2 | off | 50.3 | 99.8 | 18.85 |

Raw: `results/app.gamenative/trails-v6x14-flush*-20261208-*.json`. Identical: no cost in a DXVK game.
Persona 5 Royal (Peanuts Native) could not be driven: the game ignored the old on-screen-controller
presses, key events and touch at its network prompt (Peanuts' touch controller appears to be off);
no P5R data.

## 2026-12-08: Issue #1 root cause: UBWC on R8G8B8A8_UINT with the TP flag hint on (patch 0013)

**Question.** Trails in the Sky 2nd Chapter Demo (GameNative, DXVK) shows blown-out white light
blobs on the floor in Rolent with the driver default (`enable_tp_ubwc_flag_hint` on). Hint off fixes
it but breaks Eden (one-frame jumps, 2026-11-23). Which compressed image is read wrong?

**Method.** Debug build TUNED-v6dbg = v6 + 0011 + [`patches-exp/0012`](../patches-exp/0012-tu-issue1-debug-knobs.patch)
(`TU_UBWC_LOG=1` lists every UBWC image; `TU_UBWC_SKIP=<tokens>` disables UBWC for format names
containing a token). Reporter's save (City of Rolent), same spot each round, hint on, env set in the
container's Environment tab. Startup inventory: [`20261208-trails-v6dbg-ubwclog-tu.txt`](../results/issue1/20261208-trails-v6dbg-ubwclog-tu.txt).

| Round | `TU_UBWC_SKIP` | Light blob | Shot |
|---|---|---|---|
| baseline | (none) | yes | `01-baseline-hint-on-overexposed.png` |
| 1 | `R16G16B16A16_FLOAT,R11G11B10_FLOAT` (bloom/HDR) | yes | `02-…` |
| 2 | `Z16,Z32` (depth/shadow) | yes | `03-…` |
| 3 | `PIPE` (every image) | **no** (FPS ~halved) | `04-skip-all.png` |
| 4 | `R16G16_,R32,R16_,R8G8_UNORM,R16G16B16A16_UINT` | yes | `05-…` |
| 5 | `R8G8B8A8,B8G8R8A8` | **no**, ~45 FPS | `06-…` |
| 6 | `R8G8B8A8_UINT` only (2-3 images, 1280x720, sampled + colour attachment) | **no** | `07-skip-rgba8-uint.png` |

(Shots in `results/issue1/shots/`, git-ignored.)

**Cause.** A UBWC-compressed image with 8-bit integer channels, sampled while
`TPL1_DBG_ECO_CNTL1.TP_UBWC_FLAG_HINT` is set, returns wrong values on the A22. Either condition
alone is fine. Mesa notes the hint must match the other drivers in the system; the blob's magic
value has it set, which is why clearing it breaks Eden.

**Fix.** [`patches/0013`](../patches/0013-tu-no-ubwc-for-int8-with-tp-flag-hint.patch): when
the hint is on, `ubwc_possible()` refuses pure-integer formats with 8-bit channels (images and
mutable format lists). `TU_UBWC_INT8=1` / `debug.mesa.tu.ubwc.int8 1` restores upstream.

**Checks.**
- Trails, TUNED-v6i8 (v6 + 0011 + 0012 + 0013), hint on, no skip: **no blob**
  (`08-v6i8-fix-noskip.png`); UBWC `R8G8B8A8_UINT` images 3 → 0, `R8G8B8A8_UNORM` 38 → 38
  ([logcat](../results/issue1/20261208-trails-v6i8-fix-tu.txt)).
- `tu_viewcheck`: stock, v6, v6i8 and v6i8 with the fix off: 19/19 cases, 0 self-check failures,
  read hashes identical to stock ([`viewcheck_v6i8_2026-12-08.txt`](../results/viewcheck_v6i8_2026-12-08.txt)).
- `tu_smoke` PASS.

**Eden, Super Mario Odyssey 2X** (TUNED-v6c13 = v6 + 0011 + 0013, prop `debug.mesa.tu.ubwc.int8`,
30 s + 20 s flicker capture per run, cooldown before each):

| Run (in order) | 0013 | FPS | GPU MHz | busy % | Mcycles/frame | flash events | spikes/frame |
|---|---|---|---|---|---|---|---|
| fixon-1 | on | 30.0 | 637 | 74.0 | 15.72 | 0 | 27.3 |
| fixoff-1 | off | 36.0 | 738 | 78.9 | 16.19 | 0 | 34.1 |
| fixon-2 | on | 35.9 | 760 | 79.1 | 16.75 | 0 | 30.9 |
| fixoff-2 | off | 36.3 | 781 | 79.9 | 17.19 | 0 | 33.1 |

Raw: `results/com.miHoYo.Yuanshen/smo-v6c13-fix*-20261208-*.json`. Means: on 16.24, off 16.69
Mcycles/frame (on 2.7% lower, runs overlap: neutral). No one-frame flashes either way.

**Gamescope too.** The user noticed that on TUNED-v6i8, Trails under the Gamescope display server
shows neither the overexposure nor the black-frame flicker. Counted with `scripts/gn_trails_probe.py`
(10 s at the title menu, cooldown before each,
[`20261208-gamescope-black-frames.txt`](../results/issue1/20261208-gamescope-black-frames.txt)):

| Run (in order) | `FD_DEV_FEATURES` | Black frames |
|---|---|---|
| novar-1 | (none) | 0 / 599 |
| hint0-1 | `enable_tp_ubwc_flag_hint=0` | 389 / 598 (65%), longest run 55 |
| novar-2 | (none) | 0 / 599 |

The flicker comes from the hint-off workaround (as on 2026-11-23), not from the driver build. With
0013 the workaround is not needed, so Gamescope works as well.

**Verdict.** Fixes the Trails overexposure with the hint left on, no measured cost in Eden.
Moved to `patches/` on 2026-12-08 (Claude self-review; in the next release, not shipped yet). Still
open: FauxVkTest Sponza curtain (not installed), a longer Trails session.

## 2026-12-08: Patch 0011 (RB static registers on BR only): removes AHB bus errors, speed neutral

**What.** [`patches/0011`](../patches/0011-tu-a7xx-write-rb-static-regs-on-br-only.patch),
an independent port of marlupatrocinio/turnip-a22 patch 0004 (their analysis:
`docs/BUG-CCU-CNTL.md` in that repo). On A7XX `tu_emit_bin_preamble()` emits the static registers
for both CP threads; BV cannot write render-backend registers (0x8e00-0x8eff), so the kernel logs
`kgsl: CP: AHB bus error ... 0x10008e07` (RB_CCU_CNTL). BR's copy always lands, so values were
right all along. 0011 wraps those writes in `CP_COND_REG_EXEC(THREAD_MODE, BR)`.
`debug.mesa.tu.rb.br.only 0` (`TU_RB_BR_ONLY=0`) restores upstream. Build TUNED-v6rb = v6 + 0011.

**Question / stop rule.** Does v6 emit the errors, does 0011 remove them, and does it change GPU work
per frame at Odyssey 2X? Stop after 3 off + 3 on runs; call it neutral if off and on overlap.

**Errors** ([`20261208-bench-ahb-counts.md`](../results/ahb-0011/20261208-bench-ahb-counts.md),
`tu_bench all`, dmesg lines per run, rate-limited so a floor): stock 0; v6 20-30 in default,
gmem and sysmem modes; v6rb fix off 40-50, **fix on 0** (default and `TU_DEBUG=gmem`).
`tu_smoke` PASS and bench images md5-identical off vs on.

**Odyssey 2X, Metro Kingdom ship, 30 s** (same driver, prop toggle; Mcycles/frame =
MHz x busy / FPS):

| Run (in order) | Fix | FPS | GPU MHz | busy % | Mcycles/frame |
|---|---|---|---|---|---|
| rb0-1 | off | 37.1 | 780 | 79.8 | 16.78 |
| rb1-1 | on | - | - | - | aborted (see below) |
| rb0-2 | off | 30.0 | 644 | 73.8 | 15.84 |
| rb1-2 | on | 29.9 | 648 | 74.0 | 16.03 |
| rb1-1b | on | 35.9 | 723 | 80.1 | 16.10 |
| rb0-3 | off | 30.0 | 642 | 73.5 | 15.74 |
| rb1-3 | on | 30.0 | 646 | 74.5 | 16.07 |

Raw: `results/com.miHoYo.Yuanshen/smo-v6rb-rb*-2026120*.json` (+ `threads-*`).

- **Speed neutral.** Means: off 16.12, on 16.07. The two uncapped runs (first of each batch, higher
  clock) favour on by 4%; the four 30-FPS runs at ~645 MHz favour off by ~1.6% (0.2-0.3 Mcycles).
  Opposite signs, both within the spread this protocol usually sees; no FPS change.
- **One unexplained abort.** Run rb1-1 (fix on) reached Odyssey's title menu, then Eden was back
  on its game list before recording; no logcat was saved. The next three fix-on runs (with a
  logcat-on-abort guard) were clean. Not attributed to 0011, but watch for it.

**Verdict.** A correctness/stability fix with no measured speed cost or gain. Moved to `patches/`
on 2026-12-08 after a Claude self-review (upstream uses the same BR-only wrapper for
`RB_UNKNOWN_8E09`); in the next release, not shipped yet.

## 2026-12-07: Opt-in build TUNED-v6eden: works as gated, small gain

**What.** [`patches-exp/0010`](../patches-exp/0010-tu-opt-in-eden-broad-mutable-ubwc-on-adreno-a22.patch)
on v6: 0008's broad rule, active only for Vulkan app "yuzu Emulator" outside Peanuts, never on
storage, BGRA-order, aliased or external images. `debug.mesa.rpg2.broad.mutable.ubwc`: 0 off, 1 on
everywhere. **Not proven safe** (see the Eden view audit), so opt-in only. Released 2026-12-08 as the
experimental pre-release `v6-eden-exp` (rebuilt on Mesa `ade68f7f4f`; `tu_viewcheck` identical:
[`viewcheck_v6eden_release_2026-12-08.txt`](../results/viewcheck_v6eden_release_2026-12-08.txt)).

**Checks.**
- `tu_viewcheck` (auto, not Eden): rule off, 0 failures, 19/19 hashes equal v6-rc2. Forced on:
  8 failures (0008: 9; the BGRA-base case is now excluded)
  ([`viewcheck_v6eden_2026-12-07.txt`](../results/viewcheck_v6eden_2026-12-07.txt)).
- Gate: ENABLED in Eden (`app "yuzu Emulator"`), disabled in Peanuts Native (Persona 5 Royal:
  `app "nxnative"`, process `dev.nxnative.android.peanuts:game`) ([logs](../results/v6eden/)).
- Pictures with the rule on: Dragon Quest, Odyssey (Metro) and **Shadow Generations** render
  normally (R3 garbles Shadow Generations).

**Speed** (one session, off/on alternated, cooldown before each run):

| Game | Rule | FPS | GPU MHz / busy | Mcycles/frame | Raw run |
|---|---|---:|---|---:|---|
| Dragon Quest | off | 44.32 | 782 / 73% | 12.86 | [JSON](../results/com.miHoYo.Yuanshen/eden-v6eden-dqm-off-1-20261207-214845.json) |
| Dragon Quest | **on** | 45.90 | 732 / 74% | 11.80 | [JSON](../results/com.miHoYo.Yuanshen/eden-v6eden-dqm-on-2-20261207-215229.json) |
| Dragon Quest | off | 43.67 | 757 / 74% | 12.87 | [JSON](../results/com.miHoYo.Yuanshen/eden-v6eden-dqm-off-3-20261207-215620.json) |
| Dragon Quest | **on** | 44.58 | 755 / 75% | 12.68 | [JSON](../results/com.miHoYo.Yuanshen/eden-v6eden-dqm-on-4-20261207-220036.json) |
| Odyssey 2X, Metro Kingdom | off | 39.46 | 851 / 81% | 17.52 | [JSON](../results/com.miHoYo.Yuanshen/eden-v6eden-smo-off-r1-20261207-222944.json) |
| Odyssey 2X, Metro Kingdom | **on** | 35.39 | 675 / 79% | 15.10 | [JSON](../results/com.miHoYo.Yuanshen/eden-v6eden-smo-on-r2-20261207-223525.json) |
| Odyssey 2X, Metro Kingdom | off | 35.84 | 746 / 79% | 16.53 | [JSON](../results/com.miHoYo.Yuanshen/eden-v6eden-smo-off-r3-20261207-224056.json) |
| Odyssey 2X, Metro Kingdom | **on** | 36.33 | 733 / 79% | 16.04 | [JSON](../results/com.miHoYo.Yuanshen/eden-v6eden-smo-on-r4-20261207-224637.json) |
| Shadow Generations | **on** | 45.98 | 950 / 99% | 20.38 | [JSON](../results/com.miHoYo.Yuanshen/eden-v6eden-sonic-on-9-20261207-222254.json) |

- Dragon Quest: +2.9% FPS, -5% GPU work (pairs -8% and -1.5%). It rained in run 2.
- Odyssey: the save now resumes in Metro Kingdom (not Wooded), which is not GPU-limited (~80%
  busy); FPS is level, GPU work -9% (pairs -14% and -3%). Two earlier "on" runs at a 30 FPS
  cap were not paired and are left out.
- **Smaller than 0008** in Dragon Quest (+6%, -14%). Either the exclusions (storage, BGRA) remove
  some of the gain, or this session's weather and noise hide it; not separated.
- Wooded Kingdom 2X, where 0008 gave +26%, could not be retested with the current save.

## 2026-12-07: Eden view audit, round 2: the same images are written and read in different layouts

**Question.** Are round 1's mixed accesses on single image instances? **Stop rule:** any image
instance written in one bit layout and read in another fails the Eden-wide gate.

**Tool.** `TUNED-v6audit2` (0009 extended): per image instance, it records the layouts each
image is written and read in, in any order. Recording order was tried first and dropped: apps
write descriptors before recording the draws that use them, so it reported nothing on the
test's known failures. Order-free is conservative: an image fully redrawn in the new layout
before it's read is also flagged. `tu_viewcheck`: 0 failures, 19/19 hashes equal to v6-rc2,
and exactly the 5 cross-layout cases flagged
([`viewcheck_audit2_2026-12-07.txt`](../results/viewcheck_audit2_2026-12-07.txt)).
Same five Eden games and routine as round 1 ([logs](../results/eden-audit2/)).

| Game | Image instances flagged | What |
|---|---:|---|
| Skyward Sword HD | 0 | |
| Crystal Project | 0 | |
| Dragon Quest Monsters | 1 | 1920x1080 R11G11B10_FLOAT, render passes alternate with R8G8B8A8_SRGB and load the other's content |
| Super Mario Odyssey 2X | 8 | **2560x1440 R8G8B8A8_SRGB <-> R10G10B10A2_UNORM** (the target behind 0008's gain); four 1280x1440 R32_FLOAT <-> R11G11B10_FLOAT; four 640x720 R11G11B10_FLOAT <-> R8G8B8A8_UNORM |
| Shadow Generations | 1 | 1280x720 R8G8B8A8_UNORM written by a compute shader as R32_UINT storage |

- **The Eden-wide gate fails.** In three games, one image is written in one layout and loaded
  or read in another. On a tiled/UBWC image that is exactly what `tu_viewcheck` shows breaking.
- In Odyssey and Dragon Quest these are render passes switching layouts with load-op LOAD. If
  each pass fully redraws the image, the old content is never really used, which would explain
  why both look right on R3 and 0008. This audit can't prove it.
- Shadow Generations' conflict is a storage (compute) write in another layout. That fits its
  garbled screen on R3, but the link was not isolated.
- **What remains:** (1) no change, v6 keeps the safe rule; (2) an opt-in experimental build
  with 0008's rule in Eden only, minus images with storage usage, picked per game in Eden for
  the games checked visually (Odyssey, Dragon Quest). Not provably safe, so not the default.

## 2026-12-07: Eden view audit, round 1: Eden mixes bit layouts on the images 0008 compresses

**Question.** Phase 1 of the [Eden-only compression design](2026-12-07-EDEN-SAFE-COMPRESSION-DESIGN.md):
does Eden ever access the images 0008 would compress in a way that breaks on the A22? **Stop rule:**
any cross-class or swapped-write access in a game fails the Eden-wide gate.

**Tool.** `TUNED-v6audit` = v6 patches + [`patches-exp/0009`](../patches-exp/0009-tu-rpg2-view-audit-telemetry.patch):
logging only, no layout change. In `tu_viewcheck` it gives 0 failures and the same 19 hashes as
v6-rc2, and its log flags every failing case type
([`viewcheck_audit_2026-12-07.txt`](../results/viewcheck_audit_2026-12-07.txt)).
Classifier: `logs/design/classify_audit.py` (local).

**Runs.** Eden reports `app="yuzu Emulator" engine="yuzu Emulator"`. Each game was loaded into
gameplay, then 150 s of stick movement, camera and pause menus
([logs and classification](../results/eden-audit/)). BOTW and Persona 5 Royal run in Peanuts
Native, not Eden, so they are not part of this audit.

| Game | Image signatures accessed | Swapped writes | Accessed in more than one bit layout |
|---|---:|---:|---|
| Skyward Sword HD | 118 | 0 | none |
| Crystal Project | 29 | 0 | none |
| Dragon Quest Monsters | 75 | 0 | 1920x1080 R11G11B10_FLOAT also rendered and sampled as R8G8B8A8_SRGB |
| Super Mario Odyssey 2X | 161 | 0 | **2560x1440 R8G8B8A8_SRGB also rendered and sampled as R10G10B10A2_UNORM**; 640x720 R11G11B10_FLOAT <-> R8G8B8A8_UNORM (both ways); 1280x1440 R32_FLOAT rendered as R11G11B10_FLOAT |
| Shadow Generations | 285 | 0 | 1280x720 R8G8B8A8_UNORM used as a storage image in R32_UINT |

- No swapped (BGRA) writes anywhere, and no swapped reads.
- **Cross-class accesses exist in three of five games**, including the 2560x1440 Odyssey target
  that 0008's gain comes from. Under the design's rule this **fails the Eden-wide gate**.
- **Caveat:** the audit groups by size + format, not by image instance. Eden's texture cache may
  hold separate images of the same size, so some of these may be different images. And mixing
  only breaks when content written in one layout is read in another; a target fully redrawn in
  the new layout is fine. Neither is resolved by this round.

## 2026-12-07: Dragon Quest Monsters, R3's lead is its broad mutable compression

**Question.** Which of R3's known differences explains its 9% lead over v6 at Rosehill (section
below)? **Stop rule:** one screening run per toggle; under 3% from the baseline is no effect,
anything larger gets a repeat pair.

**Why the GPU matters here although it is only ~75% busy:** in all eight recheck runs, frame time
is GPU time per frame plus a fixed ~6 ms (v6 23.2 = 17.2 + 6.0 ms, R3 21.3 = 15.5 + 5.8 ms), and
Eden's CPU threads are the same for all drivers. Frames wait on the GPU, so GPU time per frame
sets the FPS.

All runs use the `v6broad` binary (v6-rc2 patches + 0008, rule off unless its prop is 1), one
session, same save spawn, cooldown before each run, 75 s settle, 30 samples. Startup logs
confirmed each mode. GPU ms = busy / FPS.

| Run | Toggle | FPS | GPU ms/frame | MHz | Mcycles/frame | Raw run |
|---|---|---:|---:|---:|---:|---|
| s1 | v6 (rule off) | 44.34 | 16.7 | 795 | 13.29 | [JSON](../results/com.miHoYo.Yuanshen/dqm-tog-s1-base-20261207-181347.json) |
| t1 | `tu.autotune.algo=bandwidth` | 43.12 | 17.2 | 726 | 12.49 | [JSON](../results/com.miHoYo.Yuanshen/dqm-tog-t1-bw-20261207-181940.json) |
| t2 | `ir3.shader.debug=optpreamble` | 43.10 | 17.2 | 749 | 12.91 | [JSON](../results/com.miHoYo.Yuanshen/dqm-tog-t2-optpre-20261207-182432.json) |
| t3 | **0008 broad rule on** | 47.31 | 15.6 | 710 | 11.06 | [JSON](../results/com.miHoYo.Yuanshen/dqm-tog-t3-broad-20261207-182939.json) |
| t4 | `android.ubwc.swapchain=0` | 44.06 | 17.1 | 824 | 14.08 | [JSON](../results/com.miHoYo.Yuanshen/dqm-tog-t4-noswapubwc-20261207-183444.json) |
| t5 | v6 (rule off) | 44.20 | 16.9 | 755 | 12.73 | [JSON](../results/com.miHoYo.Yuanshen/dqm-tog-t5-base-20261207-184028.json) |
| u1 | **0008 broad rule on** | 47.36 | 15.8 | 692 | 10.94 | [JSON](../results/com.miHoYo.Yuanshen/dqm-tog-u1-broad-20261207-184649.json) |
| u2 | v6 (rule off) | 45.71 | 16.2 | 773 | 12.48 | [JSON](../results/com.miHoYo.Yuanshen/dqm-tog-u2-base-20261207-185207.json) |

- **0008's broad rule:** 47.34 FPS against a 44.75 baseline mean (+5.8%), and **11.0 vs 12.8
  Mcycles/frame (-14%)** in both pairs. That reproduces R3 (46.90 FPS, 12.1-12.4 Mcycles).
- `bandwidth`, `optpreamble` and swapchain UBWC off: within 3% of the baseline, no effect.
- **Conclusion:** R3's Dragon Quest lead comes from the same rule as its Odyssey lead. It is the
  rule that fails `tu_viewcheck` (9 self-check failures), so it still can't ship for every app.
  Two Eden games now gain from it, which strengthens the case for an Eden-only, proven-safe
  opt-in (see the 0008 section).

## 2026-12-07: Dragon Quest Monsters recheck, R3 leads and v6 is last

**Question.** Do v6, stock, T30 and R3 differ at Rosehill with the 60 FPS patch? **Stop rule:** two
runs per driver in one session, second round reversed; gaps under 3% or flipping between rounds
are ties. Eden, same save spawn and camera, cooldown before every run, about 60 s settle,
30 samples, bypass charging.

| Run | Driver | FPS | GPU MHz / busy | Mcycles/frame | Raw run |
|---:|---|---:|---|---:|---|
| 1 | v6 | 42.93 | 764 / 73.7% | 13.10 | [JSON](../results/com.miHoYo.Yuanshen/dqm-re-1-v6-20261207-163957.json) |
| 2 | stock | 45.06 | 824 / 75.6% | 13.81 | [JSON](../results/com.miHoYo.Yuanshen/dqm-re-2-stock-20261207-164413.json) |
| 3 | T30 | 44.10 | 858 / 74.7% | 14.53 | [JSON](../results/com.miHoYo.Yuanshen/dqm-re-3-t30-20261207-164939.json) |
| 4 | R3 | 46.65 | 805 / 72.1% | 12.44 | [JSON](../results/com.miHoYo.Yuanshen/dqm-re-4-r3-20261207-165522.json) |
| 5 | R3 | 47.15 | 775 / 73.6% | 12.09 | [JSON](../results/com.miHoYo.Yuanshen/dqm-re-5-r3-20261207-170050.json) |
| 6 | T30 | 44.38 | 860 / 75.8% | 14.71 | [JSON](../results/com.miHoYo.Yuanshen/dqm-re-6-t30-20261207-170639.json) |
| 7 | stock | 46.03 | 831 / 74.5% | 13.44 | [JSON](../results/com.miHoYo.Yuanshen/dqm-re-7-stock-20261207-171247.json) |
| 8 | v6 | 43.24 | 720 / 74.5% | 12.42 | [JSON](../results/com.miHoYo.Yuanshen/dqm-re-8-v6-20261207-171904.json) |

| Driver | Mean FPS | vs v6 (round 1 / round 2) |
|---|---:|---|
| R3 | **46.90** | +8.7% / +9.0% |
| Stock | 45.55 | +5.0% / +6.5% |
| T30 | 44.24 | +2.7% / +2.6% (tie) |
| v6 | 43.09 | |

- R3 and stock are ahead of v6 in both rounds. This replaces the earlier single passes, which
  looked like a tie.
- Cause: R3's broad mutable compression (section above).
- Rain was falling in runs 5 (R3) and 7 (stock), and some runs were still building shaders.
  Both rounds still gave the same order.

## 2026-12-07: Skyward Sword HD, R3's lead over v6 does not hold up (A-B-A-B)

**Question.** Is R3's 4% lower GPU work in Skyward (single runs on two days) real, and if so,
do 0008's compression rule or the `bandwidth` policy explain it? **Stop rule:** a gap under 3%,
or pairs that disagree in direction, is a tie and the toggles are not run.

Eden, Lanayru Sand Sea bird statue, 60 FPS cap, one session, cooldown before every run, 20 s
settle, 30 samples, bypass charging at 78-80%. v6 is the `v6broad` binary with
`debug.mesa.rpg2.broad.mutable.ubwc=0` (logged as disabled), which keeps v6-rc2's layout rule.

| Run | Driver | FPS | GPU MHz / busy | Mcycles/frame | Raw run |
|---|---|---:|---|---:|---|
| A1 | v6 (v6broad, rule off) | 60.00 | 500 / 64.8% | 5.40 | [JSON](../results/com.miHoYo.Yuanshen/sky-confirm-1-base-20261207-161237.json) |
| B1 | StevenMXZ R3 | 60.00 | 500 / 62.7% | 5.22 | [JSON](../results/com.miHoYo.Yuanshen/sky-confirm-2-r3-20261207-161516.json) |
| A2 | v6 (v6broad, rule off) | 60.00 | 500 / 65.2% | 5.43 | [JSON](../results/com.miHoYo.Yuanshen/sky-confirm-3-base-20261207-161832.json) |
| B2 | StevenMXZ R3 | 60.00 | 500 / 64.4% | 5.37 | [JSON](../results/com.miHoYo.Yuanshen/sky-confirm-4-r3-20261207-162131.json) |

Means: v6 **5.42**, R3 **5.29** Mcycles/frame, R3 2.2% lower (pairs: -3.3%, -1.2%).
**A tie** under the stop rule, so neither toggle was tested. The GPU sat at its 500 MHz floor,
so a bandwidth difference could not show up as FPS here.

## 2026-12-07: TUNED v6 vs stock, T30 and R3, remaining games

Finishes the [comparison table](2026-12-04-V6-COMPARISON.md) started on 12-04: **one 30-sample pass
per driver**, so these are observations, not proven wins; gaps under about 3% are ties. GPU work is
mean(MHz x busy) / FPS in Mcycles. G2 on bypass charging, screen kept on (see the screen-off note
below), cooldown to GPU 45 / CPU 48 / skin 40 / battery 37 C before every run, battery 79-80%.

| Game, scene | Driver | FPS | GPU MHz / busy | Mcycles/frame | Raw |
|---|---|---:|---|---:|---|
| Dragon Quest Monsters (Eden, 60 FPS patch) | stock | 43.16 | 836 / 74% | 14.27 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-dqm-stock-patch60-20261207-121757.json) |
| | T30 | 43.16 | 855 / 75% | 14.80 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-dqm-t30-patch60-20261207-124727.json) |
| Skyward Sword HD (Eden, 60 FPS cap) | T30 | 60.00 | 500 / 78% | 6.51 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-skyward-t30-screen-20261207-125613.json) |
| | R3 | 60.00 | 500 / 61% | 5.05 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-skyward-r3-screen-20261207-130024.json) |
| Shadow Generations (Eden, 60 FPS patch) | v6 (retake) | 43.79 | 950 / 99% | 21.40 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-sonic-v6-patch60-20261207-131115.json) |
| | stock | **broken** | | | black screen |
| | R3 | **broken** | | | garbled screen |
| BOTW, Kakariko panned (Peanuts Native) | v6 | 52.92 | 950 / 86% | 15.51 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-botw-v6-r1-20261207-132219.json) |
| | stock | 36.93 | 950 / 64% | 16.57 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-botw-stock-r1-20261207-132749.json) |
| | T30 | 41.14 | 950 / 89% | 20.49 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-botw-t30-r1-20261207-133354.json) |
| | R3 | 49.04 | 950 / 87% | 16.94 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-botw-r3-r1-20261207-133949.json) |
| AC Revelations (GameNative, DXVK) | v6 | 43.07 | 772 / 76% | 13.56 | [JSON](../results/app.gamenative/v6cmp-acr-v6-screen-20261207-134915.json) |
| | T30 | 42.27 | 818 / 75% | 14.45 | [JSON](../results/app.gamenative/v6cmp-acr-t30-screen-20261207-140207.json) |
| | stock | **broken** (8.4) | 500 / 13% | | [JSON](../results/app.gamenative/v6cmp-acr-stock-screen-20261207-142151.json) |

**Rendering failures.**
- Shadow Generations, stock 762.31: black picture with only Eden's overlay, FPS counter at 60,
  for 75 s and again for 180 s (two launches).
- Shadow Generations, StevenMXZ R3: the title screen is a field of garbled blocks (one launch,
  180 s). Consistent with R3's mutable-view failures from 12-04, but the cause was not isolated.
- AC Revelations, stock: ground, buildings and most of the character are missing; 8.4 FPS with the
  GPU 13% busy. v6 and T30 render the square correctly. The FPS is not comparable.

**Other notes.**
- Dragon Quest across both days: v6 44.00, stock 43.16, T30 43.16, R3 45.26. The GPU is not
  saturated, so this scene does not rank the drivers.
- AC Revelations is CPU-limited ("LIMITED BY: CPU"): v6 and T30 tie.
- BOTW: rain came and went between runs. Stock's lower GPU busy at 950 MHz means it is not
  purely GPU-limited there.
- Not run: R3 27.0.0 in GameNative (not installed there), Far Cry 2 and Trails (no scripted scene).
- **Test trap:** turning the screen off switches the G2 from bypass to real charging, which heated
  the device and timed out the first cooldown. Rule added to AGENTS.md.
- Restored afterwards: Eden per-game drivers, Peanuts on-screen controls (Auto) and driver
  (Default), AC Revelations driver (v6gm), brightness. GameNative's 1.4.2 update was declined.

Stills of the broken runs are local (`logs/v6-comparison/`: `shadow-stock-black.png`,
`shadow-r3-garbled.png`, `acr-stock-broken-sheet.png`).

## 2026-12-04: TUNED v6 vs stock, T30 and R3

The [comparison table](2026-12-04-V6-COMPARISON.md) tracks coverage across
the eight requested games. The local release ZIP and v6-rc2 ZIP contain
byte-identical Vulkan libraries. The emulators' installed v6-rc2 represents v6.

### Persona 5 Royal, Peanuts Native

Shibuya Central Street, slot 1 on 9/20, default camera, docked 1× with
SGSR 1 and a 60 FPS target. Eight captures of 30 GPU samples each,
with the successful v6 pilot counted as its first pass. All drivers held
950 MHz at 99% or higher GPU busy. TUNED v6 averaged 53.68 FPS, 7.8% ahead
of T30 at 49.82 FPS, and used about 7% fewer estimated GPU cycles per frame.
Stock averaged 54.70 FPS, a 1.9% difference from v6 within the 3% threshold.
R3 averaged 53.53 FPS and swapped order with v6 between the two rounds.
A third paired pass would resolve the direction if this small gap persists.

R3 and stock were launched through Peanuts' **Play anyway** prompts. The
start and end stills for every recorded pass show the same camera and
legible UI, with no obvious R3 striping in those stills. The earlier
mutable-view self-check failure remains applicable. The failed first
v6 attempt stalled before the save while the app hid the touch controls.

| Driver | Pass | Avg FPS | Present p99 low FPS | GPU MHz | GPU busy % | Mcycles/frame | Peak GPU / skin °C | Raw |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| v6 | pilot2 | 53.48 | 30.00 | 950 | 99.7 | 17.71 | 76.7 / 52.7 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-p5r-v6-pilot2-20261204-130125.json) |
| v6 | r2 | 53.89 | 30.00 | 950 | 99.6 | 17.56 | 79.1 / 55.8 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-p5r-v6-r2-20261204-132241.json) |
| stock | r1 | 54.32 | 30.00 | 950 | 99.2 | 17.36 | 79.9 / 56.1 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-p5r-stock-r1-20261204-131119.json) |
| stock | r2 | 55.08 | 30.00 | 950 | 99.1 | 17.10 | 81.1 / 57.0 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-p5r-stock-r2-20261204-132739.json) |
| t30 | r1 | 49.98 | 30.00 | 950 | 99.7 | 18.96 | 78.3 / 55.7 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-p5r-t30-r1-20261204-131612.json) |
| t30 | r2 | 49.66 | 30.00 | 950 | 99.7 | 19.07 | 79.1 / 56.3 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-p5r-t30-r2-20261204-133303.json) |
| r3 | r1 | 53.72 | 30.00 | 950 | 99.7 | 17.63 | 77.5 / 54.6 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-p5r-r3-r1-20261204-130559.json) |
| r3 | r2 | 53.35 | 30.00 | 950 | 99.7 | 17.74 | 79.1 / 56.2 | [JSON](../results/dev.nxnative.android.peanuts/v6cmp-p5r-r3-r2-20261204-133823.json) |

SurfaceFlinger lows are based on display presents and quantized by the
panel refresh interval. Per-thread CPU utilization was unavailable in
these captures. GPU work is the mean of MHz × busy divided by FPS,
with the first two GPU samples excluded. Peak temperatures are taken
across all samples. Power was excluded.

### Dragon Quest Monsters: The Dark Prince, Eden

Rosehill save spawn. One 30-sample pass per driver under each setting.
Both drivers held the original 30 FPS cap. With the user-installed
60 FPS patch they delivered 44.00–45.26 FPS and averaged about 73% GPU busy.
The patch affects physics. The patched standing-camera numbers describe
this benchmark only, and the single paired pass leaves the direction
unconfirmed. The R3 start stills show shader compilation in progress,
which also limits the frame-pacing comparison.

| Setting | Driver | FPS | Present p99 low FPS | GPU MHz / busy | Mcycles/frame | Raw |
| --- | --- | ---: | ---: | ---: | ---: | --- |
| Original cap | v6 | 30.00 | 30.00 | 500 / 48.0% | 7.99 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-dqm-v6-screen-20261204-135041.json) |
| Original cap | R3 | 30.00 | 30.00 | 500 / 51.1% | 8.52 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-dqm-r3-screen-20261204-135419.json) |
| 60 FPS patch | v6 | 44.00 | 20.00 | 804 / 73.2% | 13.38 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-dqm-v6-patch60-20261204-180710.json) |
| 60 FPS patch | R3 | 45.26 | 30.00 | 776 / 72.7% | 12.48 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-dqm-r3-patch60-20261204-181026.json) |

### Shadow Generations, Eden

Selected Shadow Generations in the dual-game launcher and loaded slot 1
at the Rail Canyon entrance in White Space. The user's 60 FPS patch
was active. Both single passes held 950 MHz with about 99% GPU busy.
The observed gap was 6.58 FPS. V6 had a longer manual setup and higher
starting temperatures. The stills show the same spawn and intact HUD.

| Driver | FPS | Present p99 low FPS | GPU MHz / busy | Mcycles/frame | Peak GPU / skin °C | Raw |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| v6 | 44.74 | 30.00 | 950 / 98.7% | 20.95 | 87.5 / 57.7 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-sonic-v6-patch60-20261204-181529.json) |
| T30 | 38.16 | 30.00 | 950 / 98.8% | 24.60 | 75.1 / 51.4 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-sonic-t30-patch60-20261204-182415.json) |

### The Legend of Zelda: Skyward Sword HD, Eden

Lanayru Sand Sea, manual save at the bird statue. Both single passes
held the 60 FPS cap at 500 MHz. The stills show the same spawn and HUD.
The first stock launch was discarded because OCR missed the highlighted
Start label. The next launch confirmed system driver 512.762.31 and
reached gameplay.

| Driver | FPS | Present p99 low FPS | GPU MHz / busy | Mcycles/frame | Peak GPU / skin °C | Raw |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| v6 | 60.00 | 60.00 | 500 / 63.1% | 5.26 | 54.2 / 46.0 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-skyward-v6-screen-20261204-183153.json) |
| Stock | 60.00 | 60.00 | 500 / 66.5% | 5.54 | 55.8 / 46.4 | [JSON](../results/com.miHoYo.Yuanshen/v6cmp-skyward-stock-screen-20261204-183846.json) |

## 2026-12-04: Patch 0008 fails a mutable-view correctness test (not releasable)

**Question.** Is 0008 (broader mutable-image compression: +9% FPS and −35% GPU work in
Odyssey 2X) safe to ship? Upstream Mesa makes such images linear on A7xx gen2 when a view
can swap channel order, because on tiled images the color unit (CCU) ignores the swap while
the texture unit (TP) honours it (`fd6_pipe2swap` in `fd6_format_table.c`). 0008 skips that
fallback and the UBWC compatibility checks too.

**Test.** New offscreen program [`test/tu_viewcheck.c`](../test/tu_viewcheck.c) (build:
`test/build_viewcheck.sh`). 19 cases, each one mutable 264×200 image: draw a pattern (every
8-bit code per channel, flat and busy tiles, a render-pass-cleared corner) through view format
W, then sample it through view format R with `texelFetch`. Two checks: a self-check that needs no
reference (the raw bytes must match the pattern in W's channel order, and the sampled values
must equal those bytes read as R), and a hash compared with Qualcomm's stock driver.

| Driver / condition | Self-check failures | Cases that differ from stock | Verdict |
|---|---:|---:|---|
| Stock 762.31 | 0 | — | reference |
| **v6-rc2** | **0** | **0** | bit-identical to stock in all 19 cases |
| 0008 off (`RPG2_BROAD_MUTABLE_UBWC=0`) | 0 | 0 | same as v6-rc2 |
| **0008 on** (also with `TU_DEBUG=gmem`) | **9** | **15** | wrong |
| v6mu (0007 on) | 5 | 9 | wrong |
| StevenMXZ R3 release | 9 | 15 | wrong, same pattern as 0008 |
| Test mode 2: 0008 + `is_mutable` (swap-aware tiled formats) | 5 | 9 | wrong |
| Test mode 3: tiled + `is_mutable`, no UBWC | 4 | 4 | wrong for writes through a swapped view |

What breaks with 0008 on:
- **Red and blue swapped** whenever a RGBA image is read through a BGRA view, or written
  through a BGRA view and read as RGBA (with or without a format list, with a render-pass
  clear or `vkCmdClearColorImage`). Example: the clear colour (0.1, 0.4, 0.7) reads back as
  (0.1, 0.4, 0.7) through the BGRA view instead of (0.7, 0.4, 0.1).
- **Wrong bits** when a compressed image is read through a view of another UBWC class
  (RGBA8 as `R32_UINT`, R11G11B10 as `R32_UINT`, RGBA16F as `RGBA16_UINT` / `R32G32_UINT`,
  A2B10G10R10 as A2R10G10B10 or RGBA8).
- Only the sRGB/UNORM and SNORM/UNORM views come out right, and upstream keeps UBWC for
  those already.

0007 (in v6mu, the build tested in Persona 5 Royal) is also wrong for images without a format
list and for **R11G11B10 read as `R32_UINT`, which is exactly P5R's Central Street target**. It
stays experimental. R3 ships the same rule as 0008, which fits Peanuts Native flagging R3 for
"striped pictures and broken menus" on this device.

The mode-2/3 test build shows where the hardware limit is: setting `is_mutable` fixes reads
through a swapped view, dropping UBWC fixes cross-class reads, but **writes through a swapped
view on a tiled image stay wrong**: the CCU ignores the swap. So no driver-side rule keeps a
tiled layout for images that may be rendered through a swapped view, which is exactly
the case 0008 gets its gain from (Eden's 19-format lists on the 2560×1440 R10G10B10A2 and
3200×1800 RGBA8 sRGB targets).

**Decision.** 0008 stays in `patches-exp/` and is not a release candidate. v6-rc2's layout rules
are correct (bit-identical to stock), so this test does not block releasing v6. Odyssey and BOTW
looked right on 0008 because Eden apparently doesn't render through the swapped views it lists,
but other games and apps will. Remaining options for the Odyssey gain: an Eden-only opt-in backed
by logging that proves Eden never creates a swapped view on those images, or narrower format lists
on Eden's side (upstream fix in Eden).

Side note: with `TU_DEBUG=gmem`, v6-rc2 stores the R11G11B10 image with different bits than in
SYSMEM (`r11_list_readuint` raw hash). v6-rc2 never uses GMEM for these passes (`prefer_sysmem`).

Raw output: [`viewcheck_0008_2026-12-04.txt`](../results/viewcheck_0008_2026-12-04.txt) (stock, v6-rc2,
0008 off/on/GMEM, v6mu, R3) · [`viewcheck_0008_modes_2026-12-04.txt`](../results/viewcheck_0008_modes_2026-12-04.txt)
(test modes 0–3, mode 3 and v6-rc2 under GMEM). Mode test build: `logs/broad-mutable-build/`
(`0008-modes-test.diff`, `libvulkan_freedreno.so.TUNED-v6broad-modes`). Offscreen only, G2 lock
released, dumps removed from the device.

## 2026-12-04: Persona 5 Royal color-target compression isolation

Used the same v6mu binary with TU_MUTABLE_UBWC off/on/off/on. Each batch
timed the 1440×810 SYSMEM benchmark with 96 fullscreen draws, two outputs
and the SFU chain enabled, alongside the other benchmark cells. Each
batch had four internal rounds with 36 post-warmup samples per cell.
This comparison uses the two-output SFU cell and round medians at 950 MHz.

| First R11G11B10 target setup | Toggle off | Toggle on | Change |
|---|---:|---:|---:|
| No mutable view list, linear/uncompressed → tiled/UBWC | 15.602 ms | 9.874 ms | −36.7% |
| Same-swizzle view list, tiled/uncompressed → tiled/UBWC | 12.621 ms | 9.885 ms | −21.7% |

Added TU_BENCH_COST_VIEW_LIST=1 for the second control. It supplies
R11G11B10 and R32_UINT as compatible 32-bit views with the same swizzle
and different UBWC classes. The benchmark uses only the R11G11B10 view.
The layout pilot confirmed first-target tiling, stride 5888 and aligned
height 816 on both sides, with UBWC metadata only in the enabled case.
The second RGB10A2 target stayed compressed in both conditions. An
835 MHz round in the last no-list batch was excluded. All rows are
offscreen pass times, with no trace instrumentation in the timed runs.

[No-list A1](../results/dev.nxnative.android.peanuts/p5r-cost-mutable-v6mu-mode0-ab1-20261204-105708.log) · [B1](../results/dev.nxnative.android.peanuts/p5r-cost-mutable-v6mu-mode1-ab2-20261204-105708.log) · [A2](../results/dev.nxnative.android.peanuts/p5r-cost-mutable-v6mu-mode0-ab3-20261204-105708.log) · [B2](../results/dev.nxnative.android.peanuts/p5r-cost-mutable-v6mu-mode1-ab4-20261204-105708.log)

[Tiled A1](../results/dev.nxnative.android.peanuts/p5r-cost-tiled-v6mu-mode0-ab1-20261204-110042.log) · [B1](../results/dev.nxnative.android.peanuts/p5r-cost-tiled-v6mu-mode1-ab2-20261204-110042.log) · [A2](../results/dev.nxnative.android.peanuts/p5r-cost-tiled-v6mu-mode0-ab3-20261204-110042.log) · [B2](../results/dev.nxnative.android.peanuts/p5r-cost-tiled-v6mu-mode1-ab4-20261204-110042.log)

### Lower-load controls and Central Street

Repeated the tiled compression-only comparison at 500 MHz using 96
draws each covering one cell of a 4×4 grid, then eight fullscreen
draws. These cover six and eight screen equivalents, respectively.
With the SFU chain and both targets active, rounds 2–4 gave 1.208 →
1.228 ms for the grid and 1.5690 → 1.5696 ms for eight fullscreen
draws, pooled across the two off/on pairs. Neither workload gained
from compression. The lighter fullscreen control and grid result
show that the large gain needs a higher-demand workload in this
benchmark. The experiments do not isolate drawing area, draw count
and clock as separate causes across the light and heavy workloads.

[Grid A1](../results/dev.nxnative.android.peanuts/p5r-cost-small-v6mu-mode0-ab1-20261204-110725.log) · [B1](../results/dev.nxnative.android.peanuts/p5r-cost-small-v6mu-mode1-ab2-20261204-110725.log) · [A2](../results/dev.nxnative.android.peanuts/p5r-cost-small-v6mu-mode0-ab3-20261204-110725.log) · [B2](../results/dev.nxnative.android.peanuts/p5r-cost-small-v6mu-mode1-ab4-20261204-110725.log)

[Eight fullscreen A1](../results/dev.nxnative.android.peanuts/p5r-cost-full8-v6mu-mode0-ab1-20261204-110748.log) · [B1](../results/dev.nxnative.android.peanuts/p5r-cost-full8-v6mu-mode1-ab2-20261204-110748.log) · [A2](../results/dev.nxnative.android.peanuts/p5r-cost-full8-v6mu-mode0-ab3-20261204-110748.log) · [B2](../results/dev.nxnative.android.peanuts/p5r-cost-full8-v6mu-mode1-ab4-20261204-110748.log)

Recovered short trace tails around the Central Street save load. The
off capture triggered the 100 °C thermal guard at a spot reading of
100.2 °C. Its trace already contained the matched 1440×810 pass. The
enabled capture stopped immediately when the same save loaded. The
three-attachment, 150-draw SYSMEM pass changed from ny|y to yy|y, so
patch 0007 reaches the intended color slot in the game. The 445 and
463 matched passes had median traced durations of 0.655 and 0.677 ms.
These quick samples establish activation and were not captured as
a controlled GPU-clock or performance comparison. The earlier
untraced A–B–A–B in this scene remains the performance result
(53.60 → 53.82 FPS at 950 MHz). Keep v6-rc2 as the default for P5R.
Prioritize a workload with sustained output bandwidth pressure if
evaluating this optimization further.

[Central Street off trace](../results/dev.nxnative.android.peanuts/p5r-central-street-v6mu-layout0-pass-20261204-110147-scene-tail.csv.gz) · [on trace](../results/dev.nxnative.android.peanuts/p5r-central-street-v6mu-layout1-pass-20261204-110424-scene-tail.csv.gz) · [earlier A/B](#persona-5-royal-shibuya-central-street)

Final build and fill smoke passed. Restored v6-rc2 in Peanuts Native,
cleared the trace and toggle properties, restored brightness, stopped
the app and released the G2 lock.

## 2026-12-04: Persona 5 Royal offscreen SFU and color-target benchmark

Added the p5r_cost scenario to tu_bench. The test draws the same
fullscreen geometry at 1440×810 in four conditions: a cheap fragment
shader or a chain of eight dependent special-function operations, each
with one or two active color targets. All runs used one copy of v6-rc2
in SYSMEM and Vulkan GPU timestamps around the render pass. The pilot
verified zero versus eight fragment category-4 operations and logged
UBWC n- versus ny, matching uncompressed mutable R11G11B10 with an
optional compressed A2B10G10R10 target. The timed runs had tracing off.

At 96 fullscreen draws, rounds 2–4 all reported 950 MHz in all four
cells. Below are medians of those three round medians. Round 1 was
excluded because its first condition averaged 747 MHz.

| 950 MHz, 96 draws | One color target | Two color targets |
|---|---:|---:|
| Cheap fragment shader | 11.913 ms | 15.528 ms |
| Eight dependent SFU operations | 11.879 ms | 15.609 ms |

The second target added 30.1–32.0% with the SFU chain enabled in each
of the three matched rounds, and 28.0–31.3% with it disabled. Adding
the SFU chain with both targets active moved the medians by less
than 1% in each matched round. At eight draws and 500 MHz, the SFU
chain cost about 27% with one target and less than 0.1% with two
targets in rounds 2–4. The intermediate 32-draw run changed clocks
across conditions and is retained for reference.

The benchmark prioritizes the color-output path for the next test.
It uses fullscreen overdraw, no depth test and synthetic colors, so
these are timings for the benchmark. Central Street has small draws,
depth, and different attachment contents. The next useful control is
to keep both targets and switch only the first target's compression
in the offscreen workload. The earlier narrow mutable-image toggle
was flat in the game, so any benchmark saving still needs a matching
in-game test.

Build and existing fill smoke passed. The device reached 34.7 °C on
the hottest CPU zone after the 96-draw batch. The test was offscreen
and the G2 lock was released afterward.

[96 draws raw](../results/dev.nxnative.android.peanuts/p5r-cost-v6rc2-scale12-20261204-104914.log) · [8 draws raw](../results/dev.nxnative.android.peanuts/p5r-cost-v6rc2-scale1-20261204-104843.log) · [32 draws raw](../results/dev.nxnative.android.peanuts/p5r-cost-v6rc2-scale4-20261204-104843.log)

## 2026-12-04: Persona 5 Royal Central Street IR3 shader inspection

Recompiled the three dominant draw-trace variants on the G2 using the
existing v6-rc2 build with IR3 shader logging enabled and shader cache
lookups disabled for the diagnostic launch. The emitted native-code
BLAKE3 hashes matched the earlier draw trace exactly.

| Variant | Non-NOP instructions | Full vec4 registers | Estimated maximum waves | Texture instructions | Private-memory loads/stores |
|---|---:|---:|---:|---:|---:|
| Fragment 3a23efbd | 49 | 6 | 16 | 0 | 0 |
| Vertex 98fc8d4e | 86 | 11 | 16 | 0 | 0 |
| Vertex 765891b9 | 70 | 10 | 16 | 0 | 0 |

The fragment shader exports two color targets and uses eight category-4
reciprocal and square-root operations, including a repeated sqrt.
IR3 estimates 30 SFU stall cycles and marks three main-body (ss)
synchronizations. These are static compiler estimates. The two vertex
variants showed no estimated SFU stalls. None of the three shows
evidence of spilling or unusually high register use.

The data leaves two specific hypotheses in the dominant pass: special
function dependencies and color-target writes. Perfetto on the stock
G2 advertised SurfaceFlinger frame timelines but no GPU counter or
GPU render-stage producer in its query. This checks producer visibility
only. A small offscreen Vulkan test can vary the SFU dependency chain
and the second color export independently at fixed geometry and
resolution. Run that before considering shader compiler changes.

Restored all diagnostic properties and brightness, stopped Peanuts
Native and released the device lock. Full disassembly and captured logs
remain local under the matching prefix in logs/.

[Extracted IR3 compiler counters](../results/dev.nxnative.android.peanuts/p5r-ir3-v6rc2-20261204-104133-stats.txt)

## 2026-12-04: Persona 5 Royal Central Street draw-level trace

Used the existing TUNED v6-rc2 build, Peanuts Native 0.1.10, slot 1
(9/20) and the load camera. Enabled Turnip CSV tracepoints for command
buffers, render passes, sysmem draw IBs and individual draws via
debug.mesa.tu.gpu.tracepoint. The scene sample spans 1.804 seconds of GPU
timestamps. Excluded the edge batches and selected the same 1440×810,
150-draw, LRZ-enabled sysmem signatures as the earlier stage trace.
Every selected pass had 150 complete draw ranges.

| Pass | Instances | Median traced pass | Largest fragment variant share of draw time |
|---|---:|---:|---:|
| Two colors and depth, mixed UBWC (ny\|y) | 543 | 0.716 ms | 88.8% |
| One color and depth, both UBWC (y-\|y) | 527 | 0.594 ms | 17.3% |

The dominant compiled fragment variant for the mixed-UBWC pass is
3a23efbd27ca784b5e8588877f91b0f938fbfd29496b29a99b844dbb99c9abcb.
Its draw-time share was 88.1% and 89.7% in the two halves of the sample.
Its 73,114 draws account for 89.8% of the pass's draw count, so the high
time share mostly reflects frequency. The median draw duration using
it was 3.28 µs. Its two vertex pairings accounted for 66.1% and 22.7%
of all draw time in that pass. With the same fragment variant, their
median draw durations were 3.07 and 5.10 µs, respectively.

| Vertex variant paired with the dominant fragment variant | Draws | Median trace draw count field | Median draw duration |
|---|---:|---:|---:|
| 98fc8d4e9197a58008a6e7cb7d335c028d001e25753dab8bca58a2c0d8afc586 | 58,296 | 240 | 3.07 µs |
| 765891b98a331e76d016e64df56999b5459876b60d50293811eb6b2243932a92 | 14,818 | 1,758 | 5.10 µs |

The timestamp ranges include draw setup, geometry, shading and memory
effects. Per-draw tracing can add overhead, so use the result to select
a workload rather than to estimate FPS or assign time to a shader stage.
Inspect these three compiled variants for register use, spills and texture
operations before choosing a compiler toggle. The capture showed no
isolated slow draw that accounts for a large share of pass time.

Restored the three trace properties and brightness, stopped Peanuts
Native and released the device lock.

[Raw Turnip draw CSV (gzip)](../results/dev.nxnative.android.peanuts/p5r-central-street-v6rc2-drawtrace-20261204-103345-gpu-16706-1.csv.gz)

## 2026-12-04: Persona 5 Royal Central Street scoped GMEM experiment

Used Peanuts Native 0.1.10, the 9/20 slot 1 load camera and one TUNED-v6p5r
binary based on v6-rc2. The test left all standard GMEM eligibility checks
in place and tried GMEM only when the traced three-attachment, 150-draw
pass matched and normal policy selected prefer_sysmem. Imported the ZIP
through the Peanuts Native UI. Let the app finish preparing its shader cache
for the new driver before the timed capture. Both runs were untraced.

| Order | Target pass mode | FPS | GPU MHz / busy | Mcycles per frame | Raw run |
|---|---|---:|---:|---:|---|
| A1 | SYSMEM | 53.56 | 950 / 99.7% | 17.69 | [JSON](../results/dev.nxnative.android.peanuts/p5r-central-street-v6p5r-sysmem-ab1-20261204-041733.json) |
| B1 | GMEM | 42.85 | 950 / 99.8% | 22.12 | [JSON](../results/dev.nxnative.android.peanuts/p5r-central-street-v6p5r-gmem-ab2-20261204-042030.json) |

Both startup logs confirmed the intended mode and the same attachments.
The uncompressed color slot used VK_FORMAT_B10G11R11_UFLOAT_PACK32
(R11G11B10), with a mutable image and optimal tiling requested. The other
color slot used VK_FORMAT_A2B10G10R10_UNORM_PACK32 and depth/stencil used
VK_FORMAT_D32_SFLOAT_S8_UINT. Turnip reported a 4×3 tile grid. Both
conditions showed the expected scene in the start and end stills.

GMEM was 20.0% slower in this pair and estimated cycles per frame rose by
25.0%. The on run reported 101 °C on the hottest CPU thermal zone in a
separate cooldown.py spot check, with skin at 51.6 °C. Stopped after the
first pair, so the thermal difference and effect size were not independently
replicated. Keep prefer_sysmem for this pass. The follow-up with the most
direct signal is a short draw-level trace of the expensive SYSMEM pass
to find the shader or draw group that accounts for the most time.

Verified v6-rc2 restored as the game's default choice, the experimental
property cleared, brightness restored, Peanuts Native stopped and the device
lock released. Local build and patch are in logs/p5r-pass-build/.

## 2026-12-04: Persona 5 Royal Central Street GPU stage trace

Peanuts Native 0.1.10, TUNED v6-rc2, slot 1 (9/20), at the default load
camera. The existing Android build produced a Turnip u_trace CSV with
debug.mesa.gpu.traces set to print_csv and a per-process, per-context file
under Downloads. The capture used the normal driver and existing shader
cache. Startup traces were excluded. The first attempts reached the network
prompt with touch controls hidden or lost wireless ADB. The final run
reached the saved scene with the controls visible.

The scene window spans 5.64 seconds of GPU timestamps across 8,207 complete
interior trace batches, with all range endpoints paired. The CSV exposes
one frame marker across the entire sample, so durations below are sums
of nested ranges, not per-frame averages. Tracing was used to locate
work and the traced capture was not used for an FPS comparison.

| GPU trace range | Total time | Share of command-buffer range time |
|---|---:|---:|
| Command buffers | 5,594 ms | 100% |
| Render passes | 4,824 ms | 86.2% |
| System-memory draw stages, inside render passes | 4,725 ms | 84.5% |
| Depth/stencil image clears | 355 ms | 6.3% |
| Compute | 217 ms | 3.9% |

Two pass signatures at 1440×810 with 150 draws and LRZ enabled account
for 2,325 ms, or 41.6% of the recorded command-buffer range time.
The three-attachment signature (one color target without UBWC, one
with UBWC, and compressed depth) appeared 1,817 times at a median of
0.681 ms. The two-attachment signature (one compressed color target,
an unused color slot and compressed depth) appeared 1,667 times at a
median of 0.535 ms. Both appeared throughout the capture and logged
the same sysmem selection reason, TU_AUTOTUNE_ALGO=prefer_sysmem.

The next check is whether the heavier signature is eligible for GMEM and
which image format and layout leave its color target uncompressed. If it
can legally use GMEM, compare a toggle scoped to that pass signature in
the same v6-rc2-based build. Use two untraced short A/B pairs with matching
clock and camera, and inspect for rendering regressions. This trace
establishes where the work is and does not show why the sysmem draws
take that time or whether GMEM is faster.

The driver properties were cleared, original brightness was verified,
Peanuts Native was stopped and the device lock was released.

[Raw Turnip CSV (gzip)](../results/dev.nxnative.android.peanuts/p5r-central-street-v6rc2-utrace-20261204-040151-gpu-8129-1.csv.gz)

## 2026-12-03: Odyssey 2X, broader compression in Metro Kingdom

Matched the daytime New Donk City ship-spawn view from the owner's save.
Eden used the same `v6broad` binary and compression toggle as the Wooded
Kingdom test below. Each launch verified `Res2X`, the custom Turnip library,
and the requested compression state. The shader cache was prewarmed and each
measurement followed 40 seconds at the camera. Start/end stills matched the
reference view. Each 30-sample recording covered about 38–41 seconds of
SurfaceFlinger frame presents.

The G2 was charging and settled above the usual skin-temperature target
after warm-up. All timed runs used the same adjusted cooldown limits:
GPU 45 °C, CPU 55 °C, skin 44 °C, battery 37 °C, and at least 20% charge.
The observed start-of-launch skin readings were about 43–44 °C.

| Run | Broader rule | FPS / 1% low | GPU MHz / busy | Est. Mcycles/frame | Raw run |
|---|---|---:|---:|---:|---|
| A1 | Off | 35.36 / 30.00 | 677 / 80.21% | 15.351 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-metro-v6broad-off-ab1-20261203-135307.json) |
| B1 | On | 36.95 / 30.00 | 633 / 79.34% | 13.590 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-metro-v6broad-on-ab2-20261203-135642.json) |
| A2 | Off | 35.42 / 30.00 | 727 / 79.17% | 16.262 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-metro-v6broad-off-ab3-20261203-140014.json) |
| B2 | On, background activity | 31.58 / 12.00 | 617 / 68.50% | 13.487 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-metro-v6broad-on-ab4-20261203-140537.json) |
| A3 | Off, repeat | 29.95 / 20.00 | 671 / 73.83% | 16.548 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-metro-v6broad-off-ab5-20261203-141554.json) |
| B3 | On, repeat | 29.97 / 20.00 | 628 / 64.91% | 13.605 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-metro-v6broad-on-ab6-20261203-141927.json) |

B2's recording overlapped Android compiling the Play Store app and reporting
critical memory pressure. Its GPU clock and busy ratio also fell during that
window. B2 is retained above. The A3/B3 repeat had no logged background
compilation or critical memory-pressure event, and both runs were about
30 FPS. The off runs alone varied from 29.95 to 35.42 FPS. **Metro showed
no repeatable FPS gain from the broader rule.** Estimated GPU work per frame
fell 11.5% in the first pair and 17.8% on the repeat. The estimate uses sampled
clock × busy per frame at the GPU governor's observed operating points, so
its magnitude is approximate. Resolution scaling and Eden's CPU and frame
pacing telemetry are the next checks for the remaining bottleneck.

### Short Metro resolution check

One 30-sample capture at each resolution with broader compression on, same
fixed ship-spawn camera and the existing FIFO VSync setting. SurfaceFlinger
windows were about 39 seconds. Eden logged `Res2X` at 2×. At native 1×, the
per-game UI confirmed 720p/1080p and the startup trace omitted the resolution
line. Both traces confirmed custom Turnip and the enabled broader rule. The
runner retried the 1× capture after the first verification required that
line. Neither timed capture showed logged ART compilation or critical
memory pressure.

| Resolution | FPS / 1% low | GPU MHz / busy | Est. Mcycles/frame | Raw run |
|---|---:|---:|---:|---|
| 2× | 37.00 / 30.00 | 633 / 79.25% | 13.559 | [JSON](../results/com.miHoYo.Yuanshen/smo-eden-metro-short-2x-broad-on-20261203-145009.json) |
| 1× | 40.21 / 30.00 | 500 / 59.32% | 7.376 | [JSON](../results/com.miHoYo.Yuanshen/smo-eden-metro-short-1x-broad-on-20261203-150021.json) |

Dropping to 1× cut estimated GPU work by about 46%. The observed FPS gain
was only 3.21, within the same-scene variation in the earlier 2× test.
Eden's GPU emulation thread averaged 95% of one CPU core at either resolution
and `VulkanWorker` averaged 48% across three five-second samples per run.
That points to an emulation or frame-pacing limit in this view, although
the short comparison cannot identify the precise bottleneck.

## 2026-12-03: Odyssey 2X, broader mutable-image compression on v6-rc2

Can our Mesa base recover the Wooded Kingdom performance gap measured against R3?
Ran two A–B pairs at the fixed ship-spawn camera in Eden 2X. All four runs used the
same `v6broad` binary (Mesa `ade68f7f4f`, v6-rc2 patches 0001–0005 and
[experimental 0008](../patches-exp/0008-tu-test-broader-mutable-ubwc-on-adreno-a22.patch),
NDK r30 / API 34). `debug.mesa.rpg2.broad.mutable.ubwc=0/1` selected the
existing or broader layout rule. The test build defaults to 0. The session
prewarmed the shader cache, cooled before each launch and waited 40 seconds
at the camera before each 30-sample capture.

| Run | Broader rule | FPS | GPU MHz / busy | Est. Mcycles/frame | Raw run |
|---|---|---:|---:|---:|---|
| A1 | Off | 55.16 | 950 / 98.01% | 16.878 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6broad-off-ab1-20261203-100122.json) |
| B1 | On | 60.00 | 831 / 79.42% | 11.006 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6broad-on-ab2-20261203-100432.json) |
| A2 | Off | 54.62 | 950 / 98.14% | 17.069 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6broad-off-ab3-20261203-100741.json) |
| B2 | On | 60.00 | 842 / 79.59% | 11.167 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6broad-on-ab4-20261203-101111.json) |

The broader rule raised mean FPS from **54.89 to the 60 FPS cap** (+9.3%) and
reduced estimated GPU work per frame from **16.97 to 11.09 Mcycles** (−34.7%).
The estimate averages the sampled GPU MHz × busy fraction and divides by FPS,
discarding the first two GPU samples. The enabled runs hit the cap at lower
governed clocks, so the observed FPS gain is for the normal governor and the
work reduction is a counter-based estimate. The enabled build reached the
same frame cap as the prior R3 comparison in this scene.

0008 extends the earlier experiment to keep the eligible tiled layout when a
mutable image has an explicit view-format list with a channel-order swap.
Both enabled startup traces showed 19-format lists on UBWC-eligible
2560×1440 `R10G10B10A2_UNORM` and
3200×1800 `R8G8B8A8_SRGB` images. Large images with explicit swaps are a
plausible source of the gain beyond 0007. This comparison toggled the entire
broader rule, so it did not measure their contribution separately. The four
pairs of start/end stills showed the expected full frame.

In a separate hands-on Eden playtest with `TUNED-v6broad-auto`, the owner
reported that Odyssey appeared to hold 60 FPS at 2× once shaders had finished
compiling. While walking in Wooded Kingdom, the owner saw distant environment
shadows turn on and off. The flicker became less frequent on approach and
disappeared up close. The owner supplied a compression-on clip and reference
still. Mario approaches a clearing with two green tanks through an ivy-lined
passage with a sign on the left. The approach before the tanks fire
(approximately 0.8–3.0 s into the clip) gives a view to match.

In the owner's follow-up comparison, v6-rc2 and StevenMXZ R3 also showed the
distant shadow flicker. Mr Purple T30 was the only tested driver on which the
owner did not see it, and ran at roughly 45 FPS in that check. These are
hands-on observations. Of these runs, only the v6broad-auto clip was supplied.
The flicker also occurs on the v6-rc2 baseline. Its cause and any difference in
frequency or severity between drivers remain open.

In a separate BOTW playtest, the owner reported no unusual rendering with
`TUNED-v6broad-auto` and said performance felt similar. This was a brief
hands-on check without a timed comparison or a recording.

After the suggested Persona 5 Royal comparison, the owner reported no
noticeable difference. No frame telemetry or video was supplied for that
check.

## 2026-12-03: Odyssey 2X, R3's mutable-image patch isolated

Rebuilt StevenMXZ's v40 source at Mesa `c5ef4bdfab` with **NDK r29 and Android API
35**, as identified in the official release ELF note. The only source difference
between the two test variants was the [tagged mutable-image patch](https://github.com/StevenMXZ/Adreno-Tools-Drivers/blob/v40/patches/common/tu-vauzi-mutable-ubwc.patch).
Both rendered the full 2X frame. The local binaries differ from the released
binary. Eden clears shader caches on driver changes, so each run waited 75
seconds at the Wooded Kingdom ship spawn before the 30-sample capture
(about 38 seconds of frame presents).

| Run | R3 mutable patch | FPS | GPU MHz / busy | Mcycles/frame | Raw run |
|---|---|---:|---:|---:|---|
| A1 | Off | 47.02 | 950 / 98.55% | 19.911 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-r3-v40-r29-mutable-off-ab1-20261203-091622.json) |
| B1 | On | 60.00 | 950 / 87.05% | 13.782 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-r3-v40-r29-mutable-on-ab2-20261203-092155.json) |
| A2 | Off | 47.61 | 950 / 98.51% | 19.658 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-r3-v40-r29-mutable-off-ab3-20261203-092729.json) |
| B2 | On | 59.32 | 950 / 90.42% | 14.480 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-r3-v40-r29-mutable-on-ab4-20261203-093316.json) |

The patch raised mean FPS from **47.31 to 59.66** (+26.1%) and cut estimated
GPU work from **19.78 to 14.13 Mcycles/frame** (−28.6%) within the R3 build.
That puts the patched rebuild in the range of the original R3 result. Start
and end stills matched the full reference view. The v6-rc2 experiment above
also reached the frame cap. A video flicker check remains open.

Early rebuilds at r30/API 36 cropped the gameplay to the upper-left quarter
in both conditions. Adding the A22 swapchain compression request to the
patch-off r30 variant left the crop in place. Matching the release toolchain
and API produced a valid test. The effect of changing the compiler and API
target independently remains untested.

## 2026-12-03: Odyssey 2X, `prefer_sysmem` versus `bandwidth`

Same TUNED v6-rc2 binary, Eden 2X, Wooded Kingdom ship spawn and fixed camera.
Set `debug.mesa.tu.autotune.algo` before restarting Eden. Turnip startup logs
confirmed both requested modes. All runs held 950 MHz.

| Run | Driver and policy | FPS | GPU busy | Mcycles/frame | Raw run |
|---|---|---:|---:|---:|---|
| A1 | v6-rc2, `prefer_sysmem` | 54.36 | 97.93% | 17.113 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6rc2-prefer_sysmem-ab1-20261203-034809.json) |
| B1 | v6-rc2, `bandwidth` | 52.00 | 98.37% | 17.972 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6rc2-bandwidth-ab2-20261203-035103.json) |
| A2 | v6-rc2, `prefer_sysmem` | 54.30 | 98.23% | 17.184 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6rc2-prefer_sysmem-ab3-20261203-035409.json) |
| B2 | v6-rc2, `bandwidth` | 51.63 | 98.37% | 18.099 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6rc2-bandwidth-ab4-20261203-035731.json) |
| Reference | StevenMXZ R3 release, default | 58.82 | 95.35% | 15.401 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-r3-policy-reference-20261203-040429.json) |

Switching v6-rc2 to `bandwidth` reduced mean FPS from 54.33 to 51.82 (−4.6%) and
increased estimated GPU work per frame by 5.2%. R3 reproduced its lead in a
same-session reference run, so adopting its render-pass policy alone does not
account for that lead.

Local reproductions from StevenMXZ's v40 tag at Mesa `c5ef4bdfab` used the same
isolated build tree and local Android NDK for both variants. Both rendered only
the top-left quarter at 2X, with and without the tagged mutable-image patch.
The installed R3 release rendered the full frame in the reference run above.
The visual guard rejected both r30/API 36 reproductions before recording.
See the r29/API 35 test above for the successful comparison.

## 2026-12-03: Patch 0007 on/off in Eden, Super Mario Odyssey at 2X

Wooded Kingdom ship spawn, fixed load camera, two A–B pairs with one v6mu build.
Eden's per-game driver picker confirmed v6mu and every launch logged the custom
Turnip library and `Res2X`. The enabled launches logged a compressed 1280×720
RGBA8 UNORM mutable image without a format list. The disabled launches had zero
activation lines. The GPU held 950 MHz and bypass charging held at 76%.

| Run order | 0007 | FPS | GPU MHz / busy | Mcycles/frame | Raw run |
|---|---|---:|---:|---:|---|
| A1 | Off | 54.29 | 950 / 98.15% | 17.174 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6mu-ubwcoff-ab1-20261203-022255.json) |
| B1 | On | 55.55 | 950 / 98.18% | 16.792 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6mu-ubwcon-ab2-20261203-022612.json) |
| A2 | Off | 54.97 | 950 / 98.09% | 16.954 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6mu-ubwcoff-ab3-20261203-023443.json) |
| B2 | On | 53.81 | 950 / 98.34% | 17.362 | [JSON](../results/com.miHoYo.Yuanshen/smo2x-eden-v6mu-ubwcon-ab4-20261203-023817.json) |

The enabled condition gained 1.26 FPS in the first pair and lost 1.16 FPS in
the second. The means were 54.63 FPS off and 54.68 FPS on, with about 17.1
Mcycles/frame in either condition. This implementation produced no repeatable
gain and left the historical gap to R3 open. Start and end screenshots showed
matching views and expected rendering. The 30-sample recorder covered about 39
seconds of frame presents per run.

## 2026-12-03: Patch 0007 on/off in Peanuts Native

Imported the TUNED-v6mu ZIP through the per-game GPU driver picker. Both conditions
used the same Mesa `ade68f7f4f` binary with patches 0001–0005 and 0007. Set
`debug.mesa.tu.mutable.ubwc` to `0` or `1` before restarting Peanuts Native.
The app's loader reported v6mu. Turnip logged a compressed mutable image with a format
list in both games with the patch enabled. Swapchain UBWC from patch 0005 is separate
and remained enabled in the comparison.

### BOTW, Kakariko Village facing the village

Same save and right-stick camera pan as the driver comparison below. The first
compressed mutable image logged was 1280×720 RGBA8 UNORM. The activation line
appeared in both enabled launches and was absent in both disabled launches.

| Run order | 0007 | FPS | GPU MHz / busy | Mcycles/frame | Raw run |
|---|---|---:|---:|---:|---|
| A1 | Off | 53.23 | 950 / 86.32% | 15.406 | [JSON](../results/dev.nxnative.android.peanuts/botw-peanuts-v6mu-ubwcoff-ab1-20261203-013450.json) |
| B1 | On | 52.98 | 950 / 86.42% | 15.496 | [JSON](../results/dev.nxnative.android.peanuts/botw-peanuts-v6mu-ubwcon-ab2-20261203-013733.json) |
| A2 | Off | 53.29 | 950 / 86.25% | 15.375 | [JSON](../results/dev.nxnative.android.peanuts/botw-peanuts-v6mu-ubwcoff-ab3-20261203-014020.json) |
| B2 | On | 52.44 | 950 / 86.19% | 15.613 | [JSON](../results/dev.nxnative.android.peanuts/botw-peanuts-v6mu-ubwcon-ab4-20261203-014310.json) |

Enabling the patch lowered the mean present rate from 53.26 to 52.71 FPS (1.0%)
and raised estimated GPU work per frame by about 1.1%. Both pairs moved in the
same direction. The measured effect was small and this scene showed no benefit.

### Persona 5 Royal, Shibuya Central Street

Same slot 1 and fixed load camera. The first compressed mutable image logged was
1440×810 R11G11B10 float. Both enabled launches reported the activation before the
recording. Peanuts Native logged enough during these runs for the early lines to
roll out of the Android buffer by the final check. The runner now saves the
pre-recording snapshot separately. Both disabled launches had zero activation lines.

| Run order | 0007 | FPS | GPU MHz / busy | Mcycles/frame | Raw run |
|---|---|---:|---:|---:|---|
| A1 | Off | 53.68 | 950 / 99.63% | 17.633 | [JSON](../results/dev.nxnative.android.peanuts/p5r-peanuts-v6mu-ubwcoff-ab1-20261203-015030.json) |
| B1 | On | 53.81 | 950 / 99.73% | 17.607 | [JSON](../results/dev.nxnative.android.peanuts/p5r-peanuts-v6mu-ubwcon-ab2-20261203-015416.json) |
| A2 | Off | 53.52 | 950 / 99.69% | 17.695 | [JSON](../results/dev.nxnative.android.peanuts/p5r-peanuts-v6mu-ubwcoff-ab3-20261203-015807.json) |
| B2 | On | 53.83 | 950 / 99.68% | 17.593 | [JSON](../results/dev.nxnative.android.peanuts/p5r-peanuts-v6mu-ubwcon-ab4-20261203-020440.json) |

The mean moved from 53.60 to 53.82 FPS, a 0.4% difference. Estimated GPU work
per frame changed by about the same fraction. This is effectively a tie.

Start and end screenshots in both games showed the expected scene and UI with the
patch enabled. Visual coverage was limited to still captures. Both batches used the
standard 30-sample recorder, which covered 36.5–37.0 seconds of frame presents.

## 2026-12-03: Peanuts Native, TUNED v6-rc2 vs Balemuni Apex v2

Peanuts Native 0.1.10 uses package `dev.nxnative.android.peanuts`. Long-press a game card
and open **Graphics → GPU driver** to select its next-launch driver. Both games were set
to TUNED v6-rc2, Docked, 1× and SGSR 1. The running game presents to the
`GameActivity](BLAST)` SurfaceFlinger layer, which reports frame rates consistent with
the app's on-screen counter. The driver picker flags StevenMXZ R3 for striped pictures
and broken menus on this device. In a BOTW launch on TurnipZ 0.4.0, the save list
thumbnails rendered but the slot labels were blank. The confirmation screen was also
missing its save name and button labels. The same confirmation displayed those labels
on v6-rc2.

| Pilot, fixed position and camera after loading | FPS | GPU MHz / busy | Mcycles/frame | Raw run |
|---|---:|---:|---:|---|
| BOTW, Kakariko Village rooftop | 59.6 | 950 / 86.6% | 13.8 | [JSON](../results/dev.nxnative.android.peanuts/botw-kakariko-v6rc2-pilot-20261203-003023.json) |
| Persona 5 Royal, Central Street, slot 1 (9/20) | 52.8 | 950 / 99.7% | 17.9 | [JSON](../results/dev.nxnative.android.peanuts/p5r-central-street-v6rc2-pilot-20261203-003342.json) |

Kakariko at the load camera was close to the 60 FPS cap, so use GPU work per frame
there. Central Street saturated the GPU below the cap. The nominal 30-sample recordings
spanned about 37 seconds of presents because each sampling cycle adds read overhead.
Battery held at 76% with bypass charging. The OLED test read back brightness 1 in manual
mode and restored the original brightness 34, manual.

### BOTW, Kakariko Village with the camera panned right

From the same save, the right stick was swept horizontally from (1760,919) to (1865,919)
over 2.3 seconds on the 1920×1080 touch overlay. This exposed more of the village while
Link stayed in place. Apex was warmed separately before the timed batch. Each timed
run started after clearing the cooldown thresholds and reloading the same save.

| Run order | Driver | FPS | GPU MHz / busy | Mcycles/frame | Raw run |
|---|---|---:|---:|---:|---|
| A1 | v6-rc2 | 52.79 | 950 / 86.1% | 15.50 | [JSON](../results/dev.nxnative.android.peanuts/botw-kakariko-village-v6rc2-ab1-20261203-004638.json) |
| B1 | Balemuni Apex v2 | 45.55 | 950 / 87.8% | 18.31 | [JSON](../results/dev.nxnative.android.peanuts/botw-kakariko-village-apex-ab2-20261203-005336.json) |
| A2 | v6-rc2 | 52.69 | 950 / 86.1% | 15.52 | [JSON](../results/dev.nxnative.android.peanuts/botw-kakariko-village-v6rc2-ab3-20261203-005629.json) |
| B2 | Balemuni Apex v2 | 46.36 | 950 / 88.1% | 18.05 | [JSON](../results/dev.nxnative.android.peanuts/botw-kakariko-village-apex-ab4-20261203-005935.json) |

v6-rc2 averaged 52.74 FPS versus 45.95 on Apex, a 14.8% lead, with 14.7% less estimated
GPU work per frame. Both drivers ran below the 60 FPS cap. This comparison measures
complete driver builds.

### Persona 5 Royal, Shibuya Central Street

Slot 1 (9/20, after school), fixed load camera, with pedestrians moving through the
scene. As in BOTW, Apex was warmed separately and the same cooldown thresholds
applied before each timed launch.

| Run order | Driver | FPS | GPU MHz / busy | Mcycles/frame | Raw run |
|---|---|---:|---:|---:|---|
| A1 | v6-rc2 | 53.55 | 950 / 99.6% | 17.68 | [JSON](../results/dev.nxnative.android.peanuts/p5r-central-street-v6rc2-ab1-20261203-010315.json) |
| B1 | Balemuni Apex v2 | 52.41 | 950 / 99.7% | 18.07 | [JSON](../results/dev.nxnative.android.peanuts/p5r-central-street-apex-ab2-20261203-011401.json) |
| A2 | v6-rc2 | 52.80 | 950 / 99.7% | 17.94 | [JSON](../results/dev.nxnative.android.peanuts/p5r-central-street-v6rc2-ab3-20261203-011756.json) |
| B2 | Balemuni Apex v2 | 52.84 | 950 / 99.7% | 17.92 | [JSON](../results/dev.nxnative.android.peanuts/p5r-central-street-apex-ab4-20261203-012153.json) |

Both drivers saturated the GPU and averaged about 53 FPS. Pair one favored v6-rc2
by 1.14 FPS and pair two was effectively tied. The batch is inconclusive for
a performance difference. Patch 0007 remains a separate test requiring v6mu.

## 2026-11-24: StevenMXZ Turnip v27.0.0-R3 and GameHub "Rutabaga" vs v6-rc2

Two newer community drivers, recommended elsewhere as good for Windows emulation (credits below):

| Driver | Source | Mesa | Extensions vs v6-rc2 (174) |
|---|---|---|---|
| Turnip v27.0.0-R3 (StevenMXZ) | [Adreno-Tools-Drivers](https://github.com/StevenMXZ/Adreno-Tools-Drivers) release v40 (2026-11-23), unified A6xx/A7xx/A8xx build | 27.0-devel `c5ef4bdfab` | same 174 |
| Rutabaga 26.10.30 / 26.10.22 | GameHub's Turnip, repackaged by The412Banner ([Nightlies](https://github.com/The412Banner/Nightlies/releases/tag/rutabaga-drivers)); no source published | 26.3-devel (`6e2cf3d72b` for 26.10.22) | 172 / 171: lacks conservative rasterization, HDR metadata, shader maximal reconvergence, quad control, QCOM rotated copy, VALVE BDA alignment; adds depth range unrestricted, frame boundary, pipeline robustness (+ external memory host on 26.10.30) |

All three pass the smoke tests. All three still use upstream's sin/cos range reduction (error 0.61 at
1e7; patch 0002 removes it). The `VK_EXT_device_generated_commands` that the 26.10.30 notes
mention is not exposed on the A22.

**Super Mario Odyssey, Eden, 2X** (GPU-limited, two rounds, cooldown before every run):

| Driver | FPS | GPU MHz / busy | GPU work / frame | flashes |
|---|---|---|---|---|
| v6-rc2 | 54.5, 55.6 | 950 / 98% | 17.15, 16.81 | 0 |
| **StevenMXZ R3** | **59.7, 60.0** | 950 / 89–91% | **14.21, 14.40** | 0 |
| Rutabaga 26.10.30 | 47.6 (a 2nd run was disturbed by a camera bump, a 3rd ran at 2% battery, capped at 684 MHz) | 950 / 99% | 19.75 | 0 |
| Rutabaga 26.10.22 | 48.0, 47.6 | 950 / 99% | 19.55, 19.73 | 0 |

- **R3 needs about 15% less GPU work than v6-rc2** and reaches the 60 FPS target with GPU to
  spare. Same picture, no flicker.
- **Rutabaga is the slowest here**: about 13% fewer FPS and 15% more GPU work than v6-rc2.
- **BOTW** (1X) can't rank them from this batch. Bypass charging stopped at about 23:00 and the
  battery drained from 21% to 1% during the batch (noticed afterwards in the cooldown logs). BOTW
  dropped from 29.5 to about 22 FPS for every driver from the 4% mark on, with the GPU near idle,
  which fits Android's low-battery CPU limits. GPU work per frame was close for all four (14.7–16.4).
  The Odyssey 2X rounds above ran between 21% and 6%, stayed at the full 950 MHz and agree
  between rounds.

**A possible contributor to R3's lead: compression on mutable images.** The v40 build
includes a common mutable-image UBWC patch and Android gralloc changes. The tagged
swapchain script sets the vendor compression request specifically for A8xx. The
G2's A22 maps to FD735, so that script does not establish compressed swapchain
allocation on this device. R3's One UI UBWC hint is scoped to FD740. Sources:
[v40 build](https://github.com/StevenMXZ/Adreno-Tools-Drivers/blob/v40/build_turnip.sh),
[swapchain script](https://github.com/StevenMXZ/Adreno-Tools-Drivers/blob/v40/patches/android/add_ubwc_swapchain_usage.py),
[FD740 patch](https://github.com/StevenMXZ/Adreno-Tools-Drivers/blob/v40/patches/a7xx/0001-oneui-ubwc-hint.patch).

R3's broader mutable policy (ported by StevenMXZ from Vauzi-17's Turnip-Z) removes
the upstream swapped-view fallback and the per-view UBWC check for compatible
format classes. Patch 0007 still falls back for explicitly listed swapped views
and makes its change only on A22. Upstream only keeps compression on
mutable-format images on A7xx gen3 chips (`ubwc_all_formats_compatible`). On gen2 (the A22) it
drops compression, and when the app gives no format list it also drops tiling (fully linear). The
device log confirms Eden hits exactly this case: its render targets are mutable `R8G8B8A8_UNORM`
images with **no format list**.

Other source differences are upstream `bandwidth` render-pass selection in R3
versus this project's A22 `prefer_sysmem` default, and upstream shader-preamble
optimization versus patch 0004. The local Mesa history places R3's `c5ef4bdfab`
54 commits before `ade68f7f4f`, both dated November 23. The r29/API 35 test above
isolates a large gain from the mutable-image policy on R3's base. The contribution
of its individual layout decisions remains open.

Experimental patch `patches-exp/0007` (own implementation, A22 only, `TU_MUTABLE_UBWC=0` /
`debug.mesa.tu.mutable.ubwc=0` turns it off) keeps tiling and compression on such images unless
a format list asks for a swizzled view or an R8G8↔R16 reinterpretation. It fires in Odyssey (log
line `RPG2: kept UBWC on mutable image 1280x720 R8G8B8A8_UNORM (fmt list missing)`), the picture
is correct and there's no flicker. **But the one comparison pair ran at 1% battery with the GPU
capped at 684 MHz** (the G2 shut down right after):

| at 684 MHz | FPS | GPU work / frame |
|---|---|---|
| v6-rc2 | 47.9 | 14.01 |
| v6-rc2 + 0007 | 48.4 | 13.86 |

GPU work per frame varies across clocks (v6-rc2 reads 17.0 at 950 MHz and 14.0 at 684 MHz).
See the 2026-12-03 same-build Odyssey A–B pairs above for the full-clock test of 0007.

**Credit:** StevenMXZ (Turnip v27.0.0-R3; the mutable-UBWC idea in his build is a port of
Vauzi-17's Turnip-Z change). GameHub / The412Banner for the Rutabaga builds. 0007 is my own
implementation; no code was copied from the GPL-3.0 patches.

## 2026-11-23: Super Mario Odyssey at 2X: the GPU gains turn into FPS

At 1X, Odyssey keeps the GPU at its 500 MHz floor, so driver differences only show up as busy %.
At **2X** (Eden per-game resolution, `resolution_setup=6`) the GPU is the limit: every Turnip build
runs at the 950 MHz maximum, 98% busy. So less GPU work per frame becomes more FPS.

Wooded Kingdom ship spawn, cooldown before every run, 20 s flicker capture + 60 s measurement,
order v6gm → v5 → stock → T30, twice:

| Driver | FPS | GPU MHz / busy | GPU work / frame | flashes |
|---|---|---|---|---|
| **v6gm** (v6-rc2 candidate, 0001–0006) | **54.25, 53.75** | 950 / 98% | **17.20, 17.36** | 0, 0 |
| TUNED v5 | 52.28, 51.72 | 950 / 98% | 17.87, 18.05 | 0, 0 |
| MrPurple T30 | 44.87, 45.12 | 950 / 99% | 20.87, 20.75 | 0, 0 |
| Stock 762.31 | (60.0) | 785–797 / 77% | (10.0–10.3) | **broken output** |

- **v6 is about 4% faster than v5 and about 20% faster than T30** at the same maximum clock. The
  4% is patch 0005 (UBWC screen buffers): the compositor no longer copies the frame on the GPU.
- **The stock Qualcomm driver renders Odyssey wrong at 2X**, in both runs: only the top-left
  quarter of the screen shows the game (zoomed in), and the rest is black. Its 60 FPS and low GPU
  work come from that broken output, so they aren't comparable. At 2X the Turnip builds are the
  ones that work.
- Odyssey is still below 60 FPS on Turnip at 2X, so it's GPU-bound here. This is the setting where
  further GPU-side work would be felt.
- After the batch, Odyssey's driver was put back on v6gm.

## 2026-11-23: v6-rc2 on Mesa main, and a fixed GMEM/SYSMEM rule (patch 0006)

### Rebase: TUNED v6rc2

Patches 0001–0005 moved from Mesa main `2b375c25fc` (Nov 10) to `ade68f7f4f` (Nov 22). Only 0002
needed new context (upstream added a comment next to the sin/cos workaround call); the code each
patch adds is unchanged. Built with `-mcpu=cortex-a720+nosve` and `PLATFORM_SDK=36`.

- `tu_smoke`, `--trig`, `--ext`: pass. 174 extensions, the same list as v6-rc1, so nothing DXVK
  needs went missing. The trig fingerprint is identical to v6-rc1's.

### Patch 0006: a fixed per-render-pass GMEM/SYSMEM rule

Patch 0001 sends everything to SYSMEM on the A22, because the adaptive (`profiled`) choice caused
BOTW's one-frame terrain flashes. But some render passes are much faster in GMEM. The issue #1
reporter's FauxVkTest numbers at 4K (thanks, HurzhiiYaroslav) showed SYSMEM losing about 20% on
multi-subpass passes. Patch 0006 adds a new autotune mode, `structural`, and makes it the A22 default:

- **GMEM** if the render pass has 2 or more subpasses, or a resolve attachment that is actually used.
- **SYSMEM** for everything else.
- The choice depends only on the render pass description: no timings, draw counts, history or
  randomness. The same pass gets the same mode every frame.
- Input attachments alone don't count. For dynamic rendering, Turnip always reports
  `colorAttachmentCount + 1` input attachments and `colorAttachmentCount` resolve slots, even when
  unused, so a naive "has inputs or resolves" test would have sent every DXVK pass to GMEM.
- `TU_AUTOTUNE_ALGO` still overrides it. `TU_GMEM_RULE=0` (`debug.mesa.tu.gmem.rule=0`) turns the
  rule off, which brings back plain `prefer_sysmem`. The first GMEM pass of each kind is logged once
  as `RPG2: first GMEM render pass (...)`.

**Synthetic** (`tu_bench`, new `subpass` and `resolve` cases, 1080p, scale 2, two rounds, same
clock; raw output in `results/tu_bench_gmemcases_2026-11-23.txt`):

| Case | Rule picks | Rule | Forced SYSMEM | Forced GMEM |
|---|---|---|---|---|
| `subpass`: G-buffer + lighting via input attachments | GMEM | 1.53 ms | 2.82–2.85 ms | 1.51–1.55 ms |
| `resolve`: 4× MSAA + resolve attachment | GMEM | 3.40–3.44 ms | 6.7–8.5 ms | 3.41 ms |
| `drawcalls`: 10k small quads | SYSMEM | 8.5–8.9 ms | 9.0–11.0 ms | 18.8 ms |
| `fill`: 24 blended fullscreen layers | SYSMEM | 6.9–7.1 ms | 7.0 ms | 4.8–5.0 ms |

- The rule picks the fast mode for deferred shading (−46%) and MSAA resolves (−50 to −60%).
- It still avoids GMEM's 2.2× slowdown on draw-heavy passes.
- It misses one case: blended overdraw in a single pass is about 30% faster in GMEM. The
  description of a pass can't show that, and a draw-count threshold could flip between frames.

**Image check: does GMEM render these passes correctly?** `tu_bench` can now save each scene's
final image (`TU_BENCH_DUMP=<prefix>`). The four scenes were rendered by v6gm with the rule, with
forced SYSMEM and forced GMEM (twice), and by the stock driver, then compared pixel by pixel
(`results/gmem_image_check_2026-11-23.txt`):

| Scene | GMEM vs SYSMEM | GMEM run 1 vs run 2 | GMEM vs stock |
|---|---|---|---|
| `fill` (blending) | identical | identical | identical |
| `drawcalls` (depth test) | identical | identical | identical |
| `subpass` (G-buffer + input attachments) | identical | identical | 21 pixels off by 1 |
| `resolve` (4× MSAA) | 0.43% of pixels off by 1, all on quad edges | identical | **identical** |

- No wrong rendering in GMEM for the passes 0006 targets, and GMEM gives the same picture on every run.
- In the MSAA scene, GMEM's resolve matches the stock driver pixel for pixel. Turnip's SYSMEM
  resolve rounds edge pixels by 1, so for this case GMEM is actually the closer match.
- This covers the risk in synthetic passes only. A game could still use a combination these
  tests don't, so a game that triggers the rule is still needed before calling it proven.

**Games** (Eden, one batch, cooldown before every run, 20 s flicker capture + 60 s measurement;
order v6-rc1 → v6rc2 → v6gm, twice):

| Build | BOTW FPS | BOTW work/frame | Odyssey FPS | Odyssey busy @ 500 MHz | Odyssey work/frame | flashes |
|---|---|---|---|---|---|---|
| v6-rc1 (0001–0005, old Mesa) | 29.4, 29.5 | 16.47, 16.67 | 60.0, 60.0 | 62.1%, 61.9% | 5.18, 5.16 | 1 (130 blocks), 0, 0, 0 |
| v6rc2 (0001–0005, new Mesa) | 28.4, 29.5 | 16.63, 16.48 | 60.0, 60.0 | 64.2%, 61.5% | 5.34, 5.13 | 0 |
| v6gm (0001–0006) | 29.3, 29.3 | 16.54, 16.51 | 60.0, 60.0 | 62.9%, 62.2% | 5.24, 5.18 | 0 |

- **No regression and no gain.** Every difference is within run-to-run noise.
- **Zero new flicker.** The single 130-block event (v6-rc1, BOTW) is scattered pixels in the
  sky and foliage, not a surface flashing (heat map checked).
- **The rule never picked GMEM in either game.** There's no `first GMEM` line in any logcat, so
  in Eden it behaves exactly like `prefer_sysmem`. That's why 0006 can't regress here. It also
  can't help here, because Eden's passes are single-subpass without resolves.
- VulkanWorker is at about 53% (BOTW) instead of about 41% in older sessions. BOTW needs about
  16.5 Mcycles/frame instead of 12–16. That fits Eden's global settings being reset on
  2026-11-23. Odyssey is back at 60 FPS (it was about 50 earlier that day). Only compare within
  this batch.
- 0006 first went into `patches/` (no BOTW/Odyssey regression, zero new flicker), then moved
  back to `patches-exp/` after the game scan below.
**AC Revelations** (GameNative, DXVK, container on v6gm, two runs with cooldown):

- The game runs correctly: 44.8 and 45.2 FPS, CPU-bound ("LIMITED BY: CPU"), 0 flash events.
- **The rule never picked GMEM here either.** A dedicated `MESA` logcat capture over the whole
  run has the game's own Turnip lines (pid = `A:\ACRSP.exe`, so logging from inside Wine does
  reach logcat), but no `first GMEM` line. DXVK never builds multi-subpass render passes, and AC
  renders at 1280×720 without MSAA resolves, so nothing in it matches the rule.
- The FPS is higher than the 35–38 from 2026-11-14, but the save spot and the GameNative version
  have changed since, so that's not a driver gain.
- So in all three games 0006 is a no-op: no regression, no gain. Its benefit stays confined to
  multi-subpass and MSAA-resolve passes, as seen in `tu_bench`. A game with MSAA turned on is
  still needed to see it fire in practice.
- **With in-game Multisampling X4** (game restarted, same spot): MSAA is clearly active. The
  GPU runs at 802 MHz instead of 650–665, and GPU work per frame rises by about 28% (≈13.9 vs ≈10.9
  Mcycles). FPS only drops from 45 to 43.1, since the game is CPU-bound. 0 flash events. **Still
  no `first GMEM` line.** So DXVK resolves AC's MSAA outside the render pass (a separate resolve
  command), not through a resolve attachment, and the rule never sees it. A v6rc2 comparison was
  skipped, because without the rule firing both builds make exactly the same mode choices.
- `gn_acr_run.py` works again: in GameNative 1.4 the Quick Menu's controller settings are under
  the gamepad icon (98, 533). (98, 677) is now the stats tab, and the red button at the bottom
  exits the game.
- One launch stalled in Wine before the game started (black window, no `ACRSP.exe` process, no
  Turnip lines at all). The retry was fine: not driver-related.

**Scan for a game that triggers 0006** (live logcat watch for `first GMEM`, each game on v6gm
with its MSAA option at the highest setting where it has one):

| App / game | Anti-aliasing used | Rule fired? |
|---|---|---|
| Eden: BOTW, Super Mario Odyssey | none (Switch games) | no |
| GameNative: AC Revelations (DX9) | Multisampling X4 (GPU work +28%, so it's active) | no |
| GameNative: Far Cry 2 | "X4" (GPU load about the same as without it) | no |
| GameNative: Trails in the Sky 2nd Chapter Demo | only FXAA/SMAA/TAA/FSR, no MSAA | no |
| Dolphin (Vulkan): Super Mario Eclipse | Full Scene Anti-Aliasing 4x | no |

In practice DXVK and Dolphin resolve MSAA in a separate step after the render pass, and none of
these apps builds multi-subpass passes. So the passes 0006 targets don't occur in the emulators
used on the G2.

**Decision:** 0006 moves back to `patches-exp/`. It is safe (same images as SYSMEM, no
regressions), but it never runs in practice. **v6-rc2 = patches 0001–0005 on Mesa main
`ade68f7f4f`** (`out/turnip-a22-TUNED-v6-rc2-mesa27dev.zip`, same library as the tested TUNED-v6rc2
build). The v6gm runs above count for v6-rc2 too, because the rule never fired in any of them.

Side note: Mario Sunshine Sunburn (romhack) runs noticeably worse in Dolphin's Vulkan backend
than in OpenGL. This happens with the stock Vulkan driver, T30 and other Turnip builds too, so it
looks like a Dolphin Vulkan + game issue, not something in our patches.

## 2026-11-23: Issue #1 follow-up (TP UBWC flag hint, Trails in the Sky 2nd Chapter Demo)

**`enable_tp_ubwc_flag_hint=0` in Eden** (v6-rc1, hint on vs off, 20 s flicker capture per run):

| | Hint on (default) | Hint off |
|---|---|---|
| Odyssey one-frame flashes | 0, 0 | 6, 9 |
| Odyssey, UBWC swapchain off too | 0 | 49, 61 |
| BOTW one-frame flashes | 0 | 107, 157 |

Speed is the same, but with the hint off the image jumps for single frames in both games, with or
without patch 0005. So the hint stays on by default; turning it off is a per-game workaround.

**Trails in the Sky 2nd Chapter Demo** (GameNative, v6-rc1, DXVK 2.7.1-gplasync, Proton
11.0.2-arm64ec-13; play-tested by me). GameNative's "auto-apply known config" had already added
`FD_DEV_FEATURES=enable_tp_ubwc_flag_hint=0` to the container's Environment tab:

| Display server | Hint off (the variable) | Hint on (driver default) |
|---|---|---|
| X11, Vulkan rendering | **correct, no glitches in ~2 h of play** | overexposed surfaces |
| X11, SurfaceFlinger rendering | black-frame flicker | — |
| Gamescope | black-frame flicker (~40% of frames) | overexposed surfaces |

- The overexposure is real and depends on the hint: this game renders wrong with it on, on any display server.
- Turning it off breaks presentation elsewhere: black frames under Gamescope / SurfaceFlinger here,
  one-frame jumps in Eden (table above). So it stays on by default and is a per-game setting.
- The black flicker is the same on v6-rc1, v5 and T30 and with Wrapper or Wrapper-v2 (it follows the
  variable, not the driver build).
- **Recommended for this game:** Display Server X11 with Vulkan rendering, plus
  `FD_DEV_FEATURES=enable_tp_ubwc_flag_hint=0` in the container's Environment tab.
- Tools: `scripts/gn_trails_probe.py` + `scripts/black_frames.py` count black frames.

Test note: Android `debug.mesa.*` properties don't reach Turnip inside GameNative (it runs under
Wine/Box64); set options in the container's **Environment** tab instead (e.g. `FD_DEV_FEATURES`).

## 2026-11-21: UBWC swapchain buffers (idea from StevenMXZ): −13 to −16% GPU work

**Finding.** `dumpsys SurfaceFlinger` with Odyssey running in Eden:

| Driver | Game-window buffers | Layer composition |
|---|---|---|
| Stock Qualcomm 762.31 | usage `0x10000b00`, `RGBA_8888_UBWC`, compressed | `DEVICE/DEVICE` |
| Turnip (v5, and every community Turnip) | usage `0xb00`, `RGBA_8888`, linear | `DEVICE/CLIENT` |

Qualcomm's driver adds gralloc's private usage bit `0x10000000` (Qualcomm "alloc UBWC") to
swapchain buffers; Mesa doesn't. The G2's panel is mounted rotated 90°, and with linear buffers the
display hardware doesn't take the game layer: SurfaceFlinger falls back to compositing (copying and
rotating) the full 1920×1080 frame **on the GPU, every frame**. StevenMXZ's patch notes
(`add_ubwc_swapchain_usage.py`) pointed us at the missing usage bit.

**Patch 0005** (independent implementation; currently in `patches-exp/`, opt-in with
`debug.mesa.android.ubwc.swapchain=1`): adds the bit for colour-attachment swapchain buffers in all
three paths Android uses (`GetSwapchainGrallocUsage`, `…Usage2`, and the
`VkAndroidHardwareBufferUsageANDROID` query, only for optimal-tiled, GPU-framebuffer buffers without
CPU access). Mesa's import side already reads Qualcomm's gralloc handle (`gmsm` marker + UBWC flag
`0x08000000`) and switches the image to `DRM_FORMAT_MOD_QCOM_COMPRESSED`. On the G2 the log shows
all four swapchain buffers imported as UBWC, SurfaceFlinger reports `RGBA_8888_UBWC` +
`DEVICE/DEVICE` like the stock driver, and the picture is correct.

**Measured** (v5 + 0005, switch off vs on, interleaved, cooldown before every run):

| | off | **on** |
|---|---|---|
| Odyssey FPS | 59.6, 59.7 | 59.7, 60.0 |
| Odyssey GPU busy @ 500 MHz | 72.0%, 71.8% | **60.5%, 60.8%** |
| Odyssey work/frame | 6.04, 6.03 | **5.06, 5.07 (−16%)** |
| BOTW GPU clock | 597, 599 MHz | **516, 514 MHz** |
| BOTW work/frame | 13.53, 13.56 | **11.77, 11.75 (−13%)** |

No flicker, picture correct. In Odyssey this puts Turnip below the stock driver (5.7).

**v6-rc1** (patches 0001–0005, UBWC on by default; `debug.mesa.android.ubwc.swapchain=0` turns it
off): Eden shows UBWC buffers + `DEVICE/DEVICE` with no property set. In GameNative (AC Revelations)
the game runs correctly at the same speed, but GameNative allocates its own buffers for its X server,
and those stay linear (`modifier 0x0`), so there's no gain there and no harm. The gain is
GPU time the system compositor no longer spends; it should apply to every Vulkan game in a full-screen
window on the G2.

## 2026-11-20: ir3 Global Code Motion (idea from Balemuni's Apex notes): no effect

`nir_opt_gcm` is already in Mesa's ir3 optimisation loop, off by default, and switched with
`GCM=1` (with value numbering, what Balemuni ships) or `GCM=2`. On Android that's
`debug.mesa.gcm`. It isn't part of any cache key, so every run used a unique `IR3_SHADER_DEBUG`
string (patch 0003) to force fresh shaders. Driver: v5. Cooldown before every run.

| Setting | Odyssey FPS | Odyssey GPU busy @ 500 MHz | BOTW FPS | BOTW work/frame |
|---|---|---|---|---|
| GCM off | 59.9, 59.8 | 71.8%, 72.1% | 30.0, 30.0 | 13.74, 14.05 |
| GCM=1 | 59.9, 59.9 | 71.9%, 71.7% | 30.0, 29.1 | 14.05, 13.88 |
| GCM=2 | 59.6, 59.8 | 71.7%, 71.5% | — | — |

All within run-to-run noise; shader micro-benchmarks unchanged too, and no flicker. Not adopted.
Side result: v5's Odyssey FPS here (59.8–59.9) matches the other drivers, so the 0.4 FPS gap in the
comparison below was noise.
Note: Odyssey at 1X keeps the GPU at its 500 MHz floor, so only GPU busy % can show a difference
there. Future GPU-side tests in Odyssey should use a higher resolution.

## 2026-11-20: v5 vs the newest community drivers (TurnipZ, StevenMXZ, Balemuni)

Studied for ideas (credits below). Downloaded from each author's GitHub release, checked
(only `meta.json` + the library, aarch64, standard system libraries, standard `HMI` export;
Balemuni's zip matches the SHA-256 on their README), installed in Eden.

| Driver | Mesa base | Extensions | Source |
|---|---|---|---|
| **TUNED v5** | 27.0-dev `2b375c25fc` | 174 | this repo |
| TurnipZ 0.4.0 (AlexSanz0902) | 27.0-dev `3228709760` | 142 | not published |
| Turnip v27.0.0-R2 (StevenMXZ) | 27.0-dev `2648b2059f` | 173 | build scripts and patches, GPL-3.0 |
| Apex Universal V2 (Balemuni) | 26.3-dev `b9a2bf372b` | 140 | not published; changes described in notes |

TurnipZ and Balemuni lack 32 extensions DXVK uses (maintenance4–7, synchronization2,
dynamic_rendering, …), probably built for an older Android level (the same mistake we made
before `PLATFORM_SDK=36`), so they're unlikely to run Windows games in GameNative. Eden doesn't
need them.

**Shader micro-benchmark** (`run_fsmodes.sh`, 950 MHz): all four tie on mul/add, sqrt, exp/log and
div/mix; v5 is 14–16% faster on sin/cos, mix and dynamic-loop shaders and 7% on atan (patch 0002).
All three others still apply upstream's sin/cos range reduction (error 0.61 at 1e7).

**Games** (cooldown to ≤40 °C before every run, 20 s flicker capture + 60 s measurement):

| Driver | Odyssey FPS | Odyssey GPU MHz | Odyssey work/frame | BOTW FPS | BOTW work/frame | flashes |
|---|---|---|---|---|---|---|
| **v5** | 59.6, 59.4 | **500** | **6.02, 6.03** | 29.9 | **13.8** | 0 |
| TurnipZ 0.4.0 | 59.7, 59.9 | 624–633 | 7.47, 7.58 | 30.0 | 14.9 | 0 |
| StevenMXZ R2 | 60.0, 59.8 | 617–632 | 7.71, 7.52 | 29.2 | 15.0 | 0 |
| Balemuni V2 | 59.9, 59.9 | 635–641 | 8.00, 7.76 | 29.7 | 15.0 | 0 |

- v5 needs **20–25% less GPU work per frame in Odyssey** and **7–8% less in BOTW** than all three,
  and is the only one that stays at the 500 MHz clock floor. Same picture, cooler GPU.
- FPS is equal: Odyssey at 1X is limited by Eden's GPU-emulation thread (about 81% of a core on every
  driver), BOTW by its 30 FPS cap. v5 is about 0.4 FPS lower in Odyssey in both rounds, under 1%;
  possibly the GPU running at its floor clock. To watch at higher resolutions.
- Eden's submission-thread CPU is the same on all (35–38%): no CPU-side gain to borrow here.
- No one-frame flashes for any driver at these spots.

**Ideas taken from them, still to test on the G2** (credited when used):
- StevenMXZ: request UBWC-compressed swapchain buffers like Qualcomm's driver does (done 2026-11-21, patch 0005, see above)
  (`add_ubwc_swapchain_usage.py`), and check the gralloc UBWC detection (`fix_gralloc_flushall.py`).
  GPL-3.0: we'll write our own implementation, or keep any copied code GPL-3.0 and marked as such.
- Balemuni: ir3 Global Code Motion (tested 2026-11-20, no effect, see above) and a
  4 GB shader cache.

## 2026-11-20: TUNED v5 released

v5-rc2 promoted to **TUNED v5** (GitHub release `v5`, marked Latest). Same driver binary as
v5-rc2 (sha256 `b18c8794a70eca71…`), only the package name in `meta.json` changed. Verified in
BOTW, Super Mario Odyssey and AC Revelations (sections below).

## 2026-11-14: Assassin's Creed Revelations (GameNative / DXVK), v5rc2 vs T30 and v4

Setup: Constantinople square where the save loads, Proton 10 arm64ec + DXVK + Gamescope,
Wrapper-v2. Each run: cooldown to ≤40 °C first (`scripts/cooldown.py`), 20 s flicker capture,
60 s measurement. Automated with `scripts/gn_acr_run.py` and `scripts/gn_driver.py`.

| Driver | FPS | GPU MHz | GPU busy | CPU |
|---|---|---|---|---|
| **v5rc2** | 35.5, 37.7, 36.2 | 632–646 | 65–68% | 54–57% |
| T30 | 35.4, 37.0 | 636–637 | 66–67% | 56% |
| TUNED v4 | 36.3 (1 run) | 630 | 66% | 55% |

- **No regression and no gain.** All three are within run-to-run noise. GameNative's own HUD shows
  "LIMIT CPU": the x86 translation is the bottleneck here, as with Far Cry 2, so GPU-side driver
  changes can't move FPS in this scene.
- The flicker detector isn't usable in this scene: T30 runs showed "flash events", but on
  inspection they were townspeople walking past (HUD and scene intact). No glitches were seen in
  v5rc2 screenshots.
- Thermals: the hottest sensor (sys-therm) reaches about 58 °C after a minute of AC with the fan
  curve at 70%; it takes 3 minutes to cool back to 40 °C.
- v5rc2 has to be imported separately in GameNative (Settings > Driver Manager > Import ZIP);
  it then appears in each game's *Graphics Driver Version* list.

## 2026-11-14: Super Mario Odyssey (Eden), v5rc2 vs v4, T30 and stock

Setup: Wooded Kingdom, Resume spawns at the Odyssey ship (foggy forest), 1X resolution,
60 FPS target, standing still. Drivers interleaved in two rounds (v4 → T30 → stock → v5rc2),
each run 20 s flicker capture + 60 s measurement. Drivers switched automatically with
`scripts/eden_driver.py`.

| Driver | FPS (runs) | GPU MHz | GPU work / frame | Eden `GPU` thread | `VulkanWorker` | flashes |
|---|---|---|---|---|---|---|
| **v5rc2** | 58.9, 59.5, 57.9 | **500** | **6.0, 6.0, 6.1** | 81% | 37% | 0 |
| TUNED v4 | 59.0, 58.6 | 577–612 | 7.45, 7.17 | 81–82% | 37% | 0 |
| T30 | 58.8 | 662 | 8.70 | 81% | 38% | 0 |
| Stock 762.31 | 56.7, 56.6 | 500 | 5.66, 5.70 | 79% | **51–53%** | 0 |

- **v5rc2 needs about 18% less GPU work per frame than v4 and 31% less than T30.** The governor
  holds it at the 500 MHz floor (v4 577–612 MHz, T30 662 MHz), so it runs cooler for the
  same picture. It's within 6% of the stock driver.
- **FPS is limited by Eden's GPU thread** (about 81% of a core on every Turnip build), not by
  the GPU, so all Turnip builds land at about 59 FPS. The stock driver loses about 2.3 FPS because
  its submission thread costs 51–53% of a core vs about 37% for Turnip.
- No one-frame flashes with any driver here, including v4's `profiled` autotune.
- The `500 MHz` rows are at the governor's minimum clock, so their work figure is an upper
  bound; the real GPU need may be lower still.

## 2026-11-14: BOTW terrain flicker → autotune default changed to `prefer_sysmem`

Reported: ground textures in BOTW flicker on TUNED v2/v4/v5rc and on the stock driver,
but not on MrPurple T30 or whitebelyash Turnip V2.

- Eden's whole startup log (features, workarounds, per-game overrides) is identical for T30
  and v5rc apart from the driver name, so Eden takes the same path; the driver differs.
- `scripts/flicker_score.py` scores 12–20 s screen recordings of a static scene: it counts
  16×16 blocks that change for exactly one frame and return. A surface rendered wrong for one
  frame lights up hundreds at once; rain and particles stay under about 50.
- Patch 0001's `profiled` autotune chooses GMEM or SYSMEM per render pass at random, weighted
  by timings, and never drops below a 1% chance for the other mode. In BOTW the occasional
  GMEM frame renders a floor/terrain pass differently: one-frame flashes of 700+ blocks.
  T30 and V2 use upstream's `bandwidth` estimate, which doesn't flip.

Rainy dock save, 20 s capture + 60 s measurement per run:

| Autotune | Flash events | max blocks | GPU work / frame |
|---|---|---|---|
| `profiled` (v4, v5rc) | 10, 1 (plus 1, 2 in 12 s runs) | 731–775 | 12.75, 12.86 |
| `prefer_sysmem` | 0, 0 | 19–21 | 12.63, 11.77 |
| `bandwidth` | 0, 0 | 19–54 | 12.64, 12.52 |
| **v5rc2** (patch 0001 → `prefer_sysmem`) | **0, 0** | 20–23 | **12.54, 11.69** |

**Play-tested by the user on v5rc2:** the terrain flicker is gone, and so is a long-standing
Eden issue where puddles and water rendered milky white unless the game was started in
*Accurate* GPU mode and switched to *Balanced* afterwards. With v5rc2, water renders correctly
in Balanced from the start. That points to the same cause: some water/reflection pass rendered
differently whenever it landed in GMEM.

`prefer_sysmem` was chosen over `bandwidth` because it never uses GMEM (so it can't hit this
kind of difference anywhere) and avoids the 2.5× GMEM slowdown on draw-heavy passes found on
2026-11-10. It is still switchable with `debug.mesa.tu.autotune.algo`.
The stock driver flickering too suggests it has a similar adaptive mode choice.

## 2026-11-13: closing the GPU gap to the stock driver (BOTW)

Setup: Eden (Switch emulator), Zelda: BOTW 1.6.0, Akkala Citadel autosave, 1X resolution,
30 FPS cap, standing still, 60 s per run, 75 s settle after loading.
Metric: GPU work per frame = mean(MHz × busy%) / FPS, in millions of cycles.
Base runs of the same build vary by about ±2%.

### Drivers compared

| Driver | FPS | MHz | busy | work/frame | Eden `GPU` thread | `VulkanWorker` |
|---|---|---|---|---|---|---|
| Stock 762.31 | 28.9 | 645 | 68% | 15.3 | 70% | **69%** |
| T30 | 29.9 | 840 | 71% | 19.9 | 70% | 41% |
| TUNED v4 (two runs) | 29.8 / 29.9 | 710 | 71% | 16.9 / 17.0 | 70% | 40–41% |

Turnip already uses about 28% of a core less than the blob on submission. The blob needed
about 10% less GPU work.

### Render-mode and memory options (Turnip debug properties)

| Option | work/frame | Notes |
|---|---|---|
| base (several runs) | 16.9–17.6 | |
| `TU_DEBUG=sysmem` | 17.4 | `profiled` autotune already behaves like this |
| `TU_AUTOTUNE_ALGO=bandwidth` (upstream default) | 17.8 | patch 0001 is worth about 3.5% |
| `TU_AUTOTUNE_ALGO=profiled_imm` | 16.4 | promising, needs repeats |
| `TU_DEBUG=nobinmerging` | 16.7 | within noise |
| `TU_DEBUG=nocb` | 17.3 | no change |
| `TU_DEBUG=noubwc` | 18.5 | worse |
| `TU_DEBUG=nolrzfc`, `forcecb` | 17.2, 17.8 | FPS dropped to 28 |
| `TU_DEBUG=gmem`, `nolrz` | — | BOTW froze |

### Shader compiler options (`IR3_SHADER_DEBUG`, fresh caches via patch 0003)

| Option | work/frame |
|---|---|
| base (4 runs) | 16.60, 16.82, 16.44, 16.79 |
| **`nopreamble`** (3 runs) | **15.69, 15.23, 15.18** |
| `nopreamble` + `profiled_imm` | 15.34 |
| `thread64` | 16.40 |
| `noaliastex` | 16.72 |
| `noaliasrt` | 17.52 |
| `nodescprefetch` | 18.10 |
| `noearlypreamble` | 19.71 |

The preamble optimization pass (`nir_opt_preamble`, which moves uniform math into a
per-draw preamble) is the cost. The early preamble mechanism and descriptor prefetch help.

### Result: patch 0004 (TUNED v5rc)

Skips only `nir_opt_preamble` on chip `0x43030b00`. Interleaved runs in one session:

| Setting | work/frame | mean |
|---|---|---|
| v5rc default | 16.14, 15.23, 15.94 | **15.77** |
| v5rc with `optpreamble` (v4 behaviour) | 18.13, 17.35, 16.88 | 17.45 |

That is about 10% less GPU work and level with the blob. Synthetic per-op shader benchmarks
(`tu_bench fsmodes`) are unchanged within 1%. Not yet verified: other Eden games and GameNative.

## 2026-11-11: GameNative (DXVK) and the missing extensions

- Our first builds refused to launch Windows games in GameNative while T30 worked.
  Cause: building with `-Dplatform-sdk-version=34`. Mesa hides every extension that
  Android version doesn't allow, so 11 API-35 and 3 API-36 extensions DXVK needs were missing.
  `build_turnip.sh` now uses `PLATFORM_SDK=36` independent of the compiler API level.
  Tip: when a driver works in one app but not another, diff `tu_smoke --ext` output first.
- Far Cry 2 (same spot): v4 45.2 FPS, T30 43.9 FPS, GPU about 60% busy at 835 MHz,
  CPU about 60%: CPU-bound. Pinning GameNative to cores 4–7, 3–7 or all 8 made no
  difference (session-to-session spread is 1–2 FPS).
- v4 runs Assassin's Creed Revelations without T30's graphical glitches.

## 2026-11-10: synthetic baseline

- Community drivers (whitebelyash 26.0, StevenMXZ 26.2 R4 / 26.3 R3, MrPurple T30) and
  ours all behave the same; none has A22-specific handling.
- Draw-call-heavy render pass (10k small depth-tested quads, 1080p): GMEM 16–19 ms vs
  SYSMEM 7 ms at the same clock. Upstream's `bandwidth` autotune picks GMEM → patch 0001.
  Caveat: autotune keys render passes by framebuffer, so after a workload change `profiled`
  can take 300–900 frames to re-adapt.
- Turnip was about 17% slower than the blob on a sin/cos-heavy shader because ir3 wraps every
  sin/cos argument into [-pi, pi]. The A22's native sin/cos are accurate over the full range →
  patch 0002 (bit-identical to the blob).
- Other ops tie with the blob; Turnip is faster on division/mix (about 10%) and atan/tan
  (about 24%), and about 1.8× faster at pipeline compiles.
