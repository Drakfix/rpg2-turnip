# rpg2-turnip

Mesa **Turnip** (open-source Vulkan) drivers tuned for the **Retroid Pocket G2**
(Snapdragon G2 Gen 2, Adreno "A22"), plus the tools used to measure them on the device.

The A22 reports KGSL chip id `0x43030b00`, which upstream Mesa already treats as an
Adreno 735 (`FD735`). Upstream Turnip runs on it, but nothing in Mesa is tuned for this
chip. This project finds where Turnip loses time on the G2 against Qualcomm's own driver
and patches it, verifying each change in real games on the device.

> Status: hobby project, no warranty. Drivers are loaded per app by emulators
> (Eden, GameNative, Winlator, ...) and never replace the system driver, so switching
> back is one tap in the emulator's driver manager.

## Downloads

Grab a zip from [Releases](../../releases) and install it from the emulator's
GPU driver manager (in Eden: long-press the game → *GPU driver manager* → *Install*).

| Build | Mesa | Patches | State |
|---|---|---|---|
| **TUNED v6.2** (recommended) | main `ade68f7f4f` (27.0-devel) | 0001–0005, 0011, 0013, 0014 | v6.1 plus a cache flush on "wait-only" barriers: no more blocky textures in apps with weak sync (FauxVkTest's Sponza curtains, [issue #1](https://github.com/Drakfix/rpg2-turnip/issues/1)). Same speed in FauxVkTest, Odyssey and Trails. |
| TUNED v6.1 | main `ade68f7f4f` (27.0-devel) | 0001–0005, 0011, 0013 | v6 with two fixes, same speed: Trails in the Sky 2nd Chapter (GameNative) no longer overexposed and no Gamescope black frames, without any `FD_DEV_FEATURES` workaround ([issue #1](https://github.com/Drakfix/rpg2-turnip/issues/1)); no more hidden `CP: AHB bus error` GPU faults. Matches Qualcomm's driver in the 19-case image-format test. |
| TUNED v6 | main `ade68f7f4f` (27.0-devel) | 0001–0005 | v5 + compressed (UBWC) screen buffers on a newer Mesa: 13–16% less GPU work in Eden (Odyssey, BOTW). At 2X in Odyssey: 54 FPS vs 52 (v5) and 45 (T30). Matches Qualcomm's driver bit for bit in a 19-case image-format test. Same binary as v6-rc2. |
| TUNED v6 Eden (experimental) | main `ade68f7f4f` (27.0-devel) | 0001–0005, [0010](patches-exp/0010-tu-opt-in-eden-broad-mutable-ubwc-on-adreno-a22.patch) | v6 plus R3-style extra compression, **only in Eden**; everywhere else it is v6. Not proven safe on this GPU, so pick it per game and go back to v6 if anything looks wrong. Dragon Quest Monsters +3% FPS, Odyssey (Metro) −9% GPU work. |
| TUNED v5 | main `2b375c25fc` (27.0-devel) | 0001–0004 | Previous recommendation. 10–18% less GPU work per frame than v4, no BOTW terrain flicker, water no longer milky in Eden's Balanced mode. Use it if v6's screen buffers cause trouble in some app. |
| TUNED v4 | main `2b375c25fc`, also a 26.3.0 build | 0001 (old `profiled` version), 0002 | Known issue: terrain flicker in BOTW. Kept for comparison. |
| TUNED v6-rc1 / v6-rc2, v5rc / v5rc2 | — | — | Release candidates, superseded by v6 and v5. |

## What the patches do

| Patch | Effect on the A22 | Evidence |
|---|---|---|
| [0001](patches/0001-tu-autotune-default-to-prefer-sysmem-on-adreno-a22.patch) autotune → `prefer_sysmem` | Renders in SYSMEM instead of guessing GMEM vs SYSMEM per render pass. (v4/v5rc used `profiled`, whose random re-tries of GMEM caused BOTW's terrain flicker.) | Draw-heavy synthetic pass: GMEM 16–19 ms vs SYSMEM 7 ms. BOTW: no one-frame flashes, same or less GPU work than `profiled` or `bandwidth`. |
| [0002](patches/0002-ir3-skip-sin-cos-range-reduction-on-adreno-a22.patch) skip sin/cos range reduction | Uses the native sin/cos like Qualcomm's driver does. | Bit-identical to the blob over 262144 inputs; a sin/cos-heavy shader was about 17% faster. |
| [0003](patches/0003-tu-hash-ir3-shader-debug-into-cache-uuid.patch) hash `IR3_SHADER_DEBUG` into the cache UUID | Test plumbing only: compiler options can be A/B tested without stale cached shaders. No effect when unset. | — |
| [0004](patches/0004-ir3-skip-opt-preamble-on-adreno-a22.patch) skip `nir_opt_preamble` | Stops hoisting uniform code into the shader preamble, which costs the A22 more than it saves (descriptor prefetch and early preamble are kept). | BOTW: 15.8 vs 17.5 Mcycles/frame with the pass, on par with the blob (15.3). |
| [0005](patches/0005-vk-android-request-ubwc-swapchain-buffers.patch) UBWC swapchain buffers | Asks gralloc for compressed screen buffers (usage bit `0x10000000`) like Qualcomm's driver. With linear buffers the G2's rotated panel forces Android to composite the game on the GPU every frame. Idea: StevenMXZ; own implementation. `debug.mesa.android.ubwc.swapchain=0` disables it. | Odyssey 6.04 → 5.06 Mcycles/frame (−16%, below stock), BOTW 13.5 → 11.8 (−13%); `DEVICE/DEVICE` composition like stock. |
| [0011](patches/0011-tu-a7xx-write-rb-static-regs-on-br-only.patch) render-backend registers on the BR thread only (since v6.1) | The GPU runs a rendering (BR) and a binning (BV) thread; Mesa wrote some render-backend registers from both, and the hardware rejects the BV copies, so the kernel logged `CP: AHB bus error` on every submit. Rendering was never wrong; this only stops the rejected writes. Found and first fixed by marlupatrocinio's turnip-a22 (their patch 0004); own port. `debug.mesa.tu.rb.br.only=0` disables it. | Bench: 20–50 AHB errors per run → 0, images bit-identical. Odyssey 2X: no change in GPU work per frame (16.12 vs 16.07 Mcycles). A stability fix, not a speed one. |
| [0013](patches/0013-tu-no-ubwc-for-int8-with-tp-flag-hint.patch) no UBWC for 8-bit integer images (since v6.1) | With the texture unit's UBWC flag hint on (needed for Eden), compressed images with 8-bit integer channels (`R8G8B8A8_UINT`) were read back wrong. In Trails in the Sky 2nd Chapter (GameNative) that blew the lighting out into white blobs ([issue #1](https://github.com/Drakfix/rpg2-turnip/issues/1)). Those few images are now left uncompressed; the hint stays on. `debug.mesa.tu.ubwc.int8=1` disables the fix. | Trails: overexposure gone with default settings (no `FD_DEV_FEATURES` workaround). Odyssey 2X: 16.24 vs 16.69 Mcycles/frame (neutral), no one-frame flashes. `tu_viewcheck` matches stock. |
| [0014](patches/0014-tu-flush-on-execution-only-barriers-on-adreno-a22.patch) cache flush on "wait-only" barriers (since v6.2) | Some apps separate two render passes with a barrier that only orders execution and doesn't ask for the written pixels to be made visible. With 0001's direct (SYSMEM) rendering Turnip then skipped the colour-cache flush and the next pass read stale data: blocky curtains in FauxVkTest's Sponza scene ([issue #1](https://github.com/Drakfix/rpg2-turnip/issues/1)). Qualcomm's driver renders it cleanly; 0014 flushes in that case. `debug.mesa.tu.exec.barrier.flush=0` disables it. | FauxVkTest Sponza: clean (blocky with it off), 8.16 vs 8.17 ms. Odyssey 2X: 16.01 vs 16.08 Mcycles/frame, no one-frame flashes. Trails (GameNative): 18.84 vs 18.83. `tu_viewcheck` 19/19. |
| [0006](patches-exp/0006-tu-autotune-structural-gmem-rule-on-adreno-a22.patch) fixed GMEM/SYSMEM rule (**experimental, not in the builds**) | Render passes with several subpasses or a used resolve attachment go to GMEM, everything else stays in SYSMEM, with no per-frame switching. | Deferred-shading test −46%, MSAA resolve −50 to −60%, same image as SYSMEM. But no tested game triggers it (Eden, DXVK in GameNative, Dolphin, even with MSAA on), so it stays out of the builds. |

All builds also use `-mcpu=cortex-a720+nosve` (the G2's CPU has no SVE), which cut
command-recording CPU time by about 6%, and `-Dplatform-sdk-version=36` so DXVK
(GameNative) sees every Vulkan extension it needs.

## Results

TUNED v6 against Qualcomm's system driver 762.31, MrPurple T30 and StevenMXZ Turnip 27.0.0-R3,
December 2026. Cells are **average FPS** (higher is better), except the GPU load row.

| Game | App, scene | TUNED v6 | Stock | T30 | R3 |
|---|---|---:|---:|---:|---:|
| Zelda: Breath of the Wild | Peanuts Native, Kakariko Village | **52.9** | 36.9 | 41.1 | 49.0 |
| Persona 5 Royal | Peanuts Native, Shibuya | 53.7 | 54.7 | 49.8 | 53.5 |
| Super Mario Odyssey, 2X | Eden, Wooded Kingdom | 54.0 | broken picture | 45.0 | **~60** |
| Shadow Generations, 60 FPS patch | Eden, Rail Canyon entrance | **43.8** | black screen | 38.2 | garbled screen |
| Dragon Quest Monsters, 60 FPS patch | Eden, Rosehill | 43.1 | 45.5 | 44.2 | **46.9** |
| Assassin's Creed Revelations | GameNative, Constantinople | 43.1 | broken picture | 42.3 | not tested |
| Skyward Sword HD: GPU load at 60 FPS, lower is better | Eden, Lanayru Sand Sea | 5.3 | 5.5 | 6.5 | 5.1 |

- Mostly **one 30-second pass per driver** in one scene, so treat gaps of a few percent as ties.
- Persona 5 Royal and Skyward are effectively level between v6 and the closest drivers. A repeat of
  v6 vs R3 in Skyward came out 2% apart.
- **v6 trails in Dragon Quest Monsters:** R3 was about 9% and stock about 6% faster (two runs each).
- AC Revelations is not limited by the GPU, so drivers can't separate much there.

### Where R3 is faster, and why v6 is still the default

v6 doesn't beat R3 in two games: **Odyssey at 2X** (~60 vs 54 FPS) and **Dragon Quest Monsters**
(46.9 vs 43.1). I traced both to one thing: R3 keeps more of the images a game renders to
compressed. Turning the same rule on in my build gives the same gain. But on the G2's GPU that rule
returns **wrong colors or data** when a game reads such an image in another format:

- In my 19-case image-format test, R3 gets 9 cases wrong; v6 matches Qualcomm's driver in all 19
  ([details](docs/FINDINGS.md#2026-12-04-patch-0008-fails-a-mutable-view-correctness-test-not-releasable)).
- Logging Eden's own image use shows Odyssey, Dragon Quest and Shadow Generations doing exactly that
  ([audit](docs/FINDINGS.md)). Odyssey and Dragon Quest happen to look fine; **Shadow Generations
  shows a garbled screen on R3**, and Peanuts Native warns about R3 for striped pictures.
- Everywhere else v6 matches or beats R3: BOTW +8%, Shadow Generations renders, Persona 5 Royal and
  Skyward Sword are level.

If you want the extra speed in Eden anyway, try **TUNED v6 Eden (experimental)**: the same rule,
only in Eden and never on the image types that broke Shadow Generations.
- **Known issue:** distant shadows flicker in Odyssey's Wooded Kingdom.

Notes per game: [comparison page](docs/2026-12-04-V6-COMPARISON.md). Every run, including older
v4 and v5 results: [docs/FINDINGS.md](docs/FINDINGS.md).

## Building

Linux or WSL (Ubuntu 24.04 tested), no root needed:

```bash
bash scripts/setup_env.sh                 # NDK, Mesa checkout, meson/mako venv under ~/turnip-build
EXTRA_CFLAGS="-mcpu=cortex-a720+nosve" bash scripts/build_turnip.sh TUNED-v5
```

`build_turnip.sh` resets the Mesa tree, applies `patches/*.patch` in order and writes an
AdrenoTools zip to `out/`. Set `PATCH_DIR` to build with a different patch set.

## Testing on the device

Everything runs over adb (wireless debugging), without root. Put Google's
[platform-tools](https://developer.android.com/tools/releases/platform-tools) in
`tools/platform-tools/`.

- `test/tu_smoke.c`, `test/tu_bench.c`: load any driver `.so` straight from `/data/local/tmp`
  and run correctness checks (`--trig`, `--ext`) or per-shader-op timings.
- `scripts/gamemon.py`: records frame pacing (SurfaceFlinger or GameNative's own metrics),
  GPU clock/busy/temperature and fan data for whatever game is in the foreground.
  `record_run.bat` / `show_runs.bat` are double-click wrappers.
- `scripts/eden_threads.py`: per-thread CPU of Eden (its `GPU` thread runs the driver's
  command recording).
- `scripts/eden_variant.py`: unattended A/B runs. Sets Mesa options through
  `debug.mesa.*` properties, restarts Eden, loads the BOTW save through the touch overlay
  and records. `scripts/compare_runs.py` prints the table.

Methodology and pitfalls (the GPU clock governor, thermals, Eden quirks): [docs/TESTING.md](docs/TESTING.md).

## Repository layout

```
patches/       Mesa patches, applied in order by build_turnip.sh
patches-exp/   experimental patches not in the default set
scripts/       build, packaging, measurement and automation
test/          on-device Vulkan smoke test and micro-benchmarks
results/       recorded runs (JSON) and thermal logs
device-info/   stock driver vulkaninfo and device probes
docs/          findings and testing notes
```

The fan research that began here became its own project:
[G2 Care](https://github.com/Drakfix/g2-care).

## Credits

Turnip and ir3 are by the Mesa / freedreno developers; this repo only carries small
patches on top.

Community drivers I benchmarked against and studied for ideas (thank you!):
- MrPurple666: [purple-turnip](https://github.com/MrPurple666/purple-turnip) (T30)
- StevenMXZ: [Adreno-Tools-Drivers](https://github.com/StevenMXZ/Adreno-Tools-Drivers)
  (26.2 R4, 26.3 R3, 27.0.0-R2). His notes on UBWC swapchain buffers led to patch 0005.
- whitebelyash: [AdrenoToolsDrivers](https://github.com/whitebelyash/AdrenoToolsDrivers) (Turnip 26.0)
- AlexSanz0902: [TurnipZ](https://github.com/AlexSanz0902/turnip-sd865-z) (0.4.0)
- Balemuni: [Balemuni's Aurora](https://github.com/Balemuni/Balemunis-Aurora) (Apex Universal V2).
  Its notes suggested testing ir3 GCM and a larger shader cache.
- K11MCH1: [AdrenoToolsDrivers](https://github.com/K11MCH1/AdrenoToolsDrivers)
- StevenMXZ's Turnip v27.0.0-R3 build carries Vauzi-17's "keep UBWC on mutable images" change
  ([Vauzi-17/710](https://github.com/Vauzi-17/710)), which led to the experimental patch 0007.
- marlupatrocinio: [turnip-a22](https://github.com/marlupatrocinio/turnip-a22) (a22.5), a careful
  G2 driver with Vulkan CTS runs. Its analysis of the `AHB bus error` on `RB_CCU_CNTL` led to patch 0011.
- GameHub's "Rutabaga" Turnip builds, repackaged by The412Banner
  ([Nightlies](https://github.com/The412Banner/Nightlies/releases/tag/rutabaga-drivers)), tested on 2026-11-24.

Any idea or code taken from another driver is credited in the patch that uses it.
Comparisons: [docs/FINDINGS.md](docs/FINDINGS.md).

## AI assistance

This project is developed with the help of an AI coding assistant, Claude (by Anthropic).
Claude wrote most of the patches, scripts and documentation, ran the on-device tests and
analysed the results, working under my direction on my Retroid Pocket G2. I decide what gets
tested, released and published, and I play-test the builds myself. Every claim in
[docs/FINDINGS.md](docs/FINDINGS.md) comes from a measurement on the device, and the raw
runs are in [`results/`](results/).

## License

Scripts, tools and patches: [MIT](LICENSE). Mesa itself is MIT licensed.
