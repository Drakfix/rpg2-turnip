# Retroid Pocket G2 driver research handoff

December 4, 2026 · Codex → Claude Code

Keep TUNED v6-rc2 as the general default. Close the Persona 5 Royal
Central Street tuning pass. The proposed next performance target is a
repeatable, GPU-limited DXVK workload where a reference driver already
shows a measurable advantage. The owner will consult Claude Code before
choosing the next campaign.

## Persona 5 Royal decision

All game measurements used Peanuts Native 0.1.10, Shibuya Central Street
slot 1 (September 20), with the load camera unchanged. v6-rc2 runs this
scene at roughly 53–54 FPS with the GPU near full utilization at 950 MHz.

| Experiment | Result | Decision |
|---|---|---|
| GPU stage and draw traces | SYSMEM draw stages accounted for 84.5% of recorded command-buffer range time. Two recurring 1440×810, 150-draw passes accounted for 41.6%. In the larger pass, one fragment variant accounted for 88.8% of draw time and 89.8% of draws. | Keep the pass signature and shader hashes as evidence. The draw trace includes more than shader execution time. |
| Scoped GMEM override | 53.56 → 42.85 FPS at 950 MHz, work per frame 17.69 → 22.12 Mcycles. One pair completed before a hottest-CPU-zone spot reading of 101 °C stopped testing. | Keep SYSMEM for the pass. The exact slowdown is unreplicated. |
| IR3 inspection and two-output benchmark | No texture samples or private-memory spills in the three matched variants. The fragment variant exports two colors and uses eight reciprocal/square-root operations. In the 950 MHz fullscreen test, a second export added 30–32% with the math enabled. Adding the math with two outputs active moved timing by less than 1%. | Color output was the better synthetic lead. The static compiler stall estimate does not establish an in-game bottleneck. |
| Compression isolation on v6mu | 12.621 → 9.885 ms (−21.7%) with both first-target layouts tiled, in the heavy offscreen workload. The original linear/uncompressed to tiled/compressed comparison dropped 15.602 → 9.874 ms. Neither lighter 500 MHz control improved. | The large saving applies to the heavy benchmark. |
| Compression in Central Street | The target is a mutable R11G11B10 image. Patch 0007 changes the exact pass from one to two compressed color targets. The short trace tails confirm activation. The earlier untraced two-pair A–B–A–B averaged 53.60 FPS off and 53.82 on at 950 MHz. | Keep v6-rc2 for P5R. Leave patch 0007 experimental. |

[Per-run findings and raw evidence](FINDINGS.md#2026-12-04-persona-5-royal-color-target-compression-isolation) · [Scoped GMEM](FINDINGS.md#2026-12-04-persona-5-royal-central-street-scoped-gmem-experiment) · [Untraced v6mu comparisons](FINDINGS.md#2026-12-03-patch-0007-onoff-in-peanuts-native)

The reusable offscreen scenario is in [tu_bench.c](../test/tu_bench.c),
with [p5r_cost.frag](../test/shaders/p5r_cost.frag) and the
[build script](../test/build_smoke.sh). Set TU_BENCH_COST_VIEW_LIST=1
to keep the mutable first target tiled in both v6mu conditions.
TU_BENCH_COST_SMALL_DRAWS=1 reduces each quad to one cell of a 4×4
grid. The final Android build and existing fill scenario passed.
Raw Peanuts captures are under [results](../results/dev.nxnative.android.peanuts/).
The full shader listings and runners are local under the ignored logs
directory. The experimental GMEM recipe and ZIP are under
logs/p5r-pass-build/ and logs/build-p5r-pass.sh. That build remains
diagnostic only.

## Where to go next

1. **Performance.** Pick an installed Windows/DXVK game with a fixed
   camera or repeatable benchmark. Verify the scene is below its frame
   cap, keeps the GPU close to saturation, and responds to a resolution
   change. The existing Assassin's Creed Revelations and Far Cry 2 scenes
   were CPU-limited. Use the same DXVK, backend, container, graphics
   settings and warmed caches with v6-rc2, Qualcomm's stock driver and
   one compatible community build. Check image correctness first.
   Alternate v6-rc2 and the strongest valid reference at least twice.
   At a cap, compare estimated GPU work per frame. Below it, compare
   presents and GPU work at similar clocks. Choose a tuning lever only
   after a reference gap repeats. If none repeats, move to another scene
   before making a patch. [Existing DXVK results](FINDINGS.md#2026-11-14-assassins-creed-revelations-gamenative--dxvk-v5rc2-vs-t30-and-v4)
2. **GPU efficiency.** Broader compression in Odyssey Wooded Kingdom
   took 54.89 → 60.00 FPS at 2×. Metro's clean pairs used about 12–18%
   less estimated GPU work per frame with no repeatable FPS gain. This
   is evidence of lower estimated GPU work, and power or runtime would
   need a controlled measurement. Odyssey remains parked at the owner's
   direction. v6broad-auto stays optional for Odyssey and patch 0008
   remains experimental. [Odyssey campaign](2026-12-03-COMPRESSION-CAMPAIGN.md)
3. **Compatibility.** Trails in the Sky 2nd Chapter Demo already has a
   workable GameNative configuration. X11 with Vulkan rendering and
   enable_tp_ubwc_flag_hint=0 removed the overexposure in the owner's
   setup. Turning the hint off caused flicker on other presentation
   paths and in Eden. Defer the driver fix unless another title exhibits
   the issue or a user needs a path where the workaround flickers. For
   an unrelated DXVK launch regression, the existing extension diff
   workflow is a quick first check. [Trails findings](FINDINGS.md#2026-11-23-issue-1-follow-up-tp-ubwc-flag-hint-trails-in-the-sky-2nd-chapter-demo) · [Extension findings](FINDINGS.md#2026-11-11-gamenative-dxvk-and-the-missing-extensions)

## Workspace and device state

- Main is at 86bbce6 with a mixed uncommitted worktree. This campaign's
  tracked edits are in FINDINGS.md, tu_bench.c and build_smoke.sh, plus
  the new shader and Peanuts result files. The earlier campaign also
  left README, TESTING, cooldown, gamemon, patch 0008 and Odyssey results
  in the worktree. Preserve the existing work and inspect the diff
  before taking on a patch or a future commit.
- The last device session verified Default (v6-rc2) in Peanuts Native,
  cleared the diagnostic properties, restored brightness and stopped
  the app. The G2 lock was released. Future device activity uses the
  serial check and lock in AGENTS.md.
- Nothing was committed, pushed or published during the P5R work or this
  handoff. The old baton is archived by agents.py. The owner is opening
  the Claude Code consultation themselves.
