# Retroid Pocket G2 driver test campaign

Tests ran on December 3, 2026. This recap was written on December 4.
[Findings](FINDINGS.md) contains the per-run tables and raw JSON links.
[Testing](TESTING.md) contains the reusable device and app procedures.

## Where we landed

- **TUNED v6-rc2 remains the general default.** Its Mesa base is
  `ade68f7f4f` with patches 0001–0005. Keep its `prefer_sysmem` autotune default.
- **`TUNED-v6broad-auto` is optional.** It enables experimental patch 0008
  automatically on the Adreno A22. It recovered the 60 FPS target in the
  controlled Odyssey Wooded Kingdom test at 2×. The broader patch remains in
  `patches-exp/`.
- Metro Kingdom used less GPU work with 0008 and showed
  no repeatable FPS improvement. The owner's short BOTW and P5R checks showed
  no noticeable difference in play. Broader compression has only demonstrated
  a repeatable FPS gain in the tested Wooded Kingdom scene.
- Odyssey testing is closed for now at the owner's direction. No
  campaign change was committed, pushed or published as a release.

## Device setup and measurement

Wireless ADB was connected to the owner's G2 and the hardware serial was
verified against the local device configuration. Each device session used
the repo lock and explicit ADB target. Driver ZIPs were staged in Android's
Downloads and installed from each app's UI. Device identifiers and local
connection details stay in the private configuration.

The owner enabled bypass charging for the early batches. Battery level and
temperatures were checked before each run, with a 20% battery stop. The usual
cooldown limits were GPU 45 °C, CPU 48 °C, skin 40 °C and battery 37 °C. The
charging device settled above 40 °C skin during Metro testing, so those timed
batches used the same adjusted CPU and skin limits of 55 °C and 44 °C for both
conditions. The screen was dimmed during testing and restored afterward.
Keep Screen Awake was left off for the later batches and the display was
turned off after the automated work.

Most comparisons alternated A–B–A–B, with a warmed shader cache, the same save
and camera, and start/end screenshots. Eden startup logs verified the driver,
toggle and 2× mode. Peanuts Native used the `GameActivity](BLAST)`
SurfaceFlinger layer. The 30-sample recorder covered roughly 36–41 seconds of
presents in these runs. GPU work per frame is estimated as the mean sampled
GPU clock × busy fraction divided by present FPS. This helps at a frame cap or
when the governor lowers clocks, and its magnitude depends on the operating
points sampled.

## Peanuts Native baseline and patch 0007

Both games used Docked, 1× and SGSR 1. The driver path was
**long-press game → Graphics → GPU driver**. Local ZIP import is under
**From a file → Pick a zip file** at the bottom of the picker.

| Test | Scene and result |
|---|---|
| BOTW, v6-rc2 vs Balemuni Apex v2 | Kakariko Village rooftop, save 00:16. The initial camera faced a roof and cliff and ran at 59.6 FPS on v6-rc2. Panning right exposed the village and gave a stronger comparison. v6-rc2 averaged **52.74 FPS** vs **45.95 FPS** on Apex, with about 14.7% lower estimated GPU work per frame. |
| P5R, v6-rc2 vs Balemuni Apex v2 | Shibuya Central Street, slot 1, 9/20 after school. Decline the Thieves Guild network prompt, skip opening cinematics when possible, and keep the load camera fixed. Both drivers averaged about **53 FPS** and saturated the GPU at 950 MHz. The first-pair lead did not repeat. |
| BOTW, 0007 off/on | Same village-facing view, **53.26 → 52.71 FPS** at 950 MHz. The enabled path logged a 1280×720 RGBA8 UNORM mutable image. |
| P5R, 0007 off/on | Same Central Street view, **53.60 → 53.82 FPS** at 950 MHz. The enabled path logged a 1440×810 R11G11B10 float mutable image. |

The 0007 tests used `TUNED-v6mu` with
`debug.mesa.tu.mutable.ubwc=0/1` on the same binary. Swapchain UBWC from
patch 0005 stayed enabled. The enabled captures showed the expected stills.
The P5R startup log rolled out of Android's buffer during recording, so the
runner was changed to retain the early trace separately. TurnipZ 0.4.0
blanked BOTW save and confirmation labels. Peanuts Native's picker separately
warned about striped pictures and broken menus for R3, which was outside the
timed comparison. Both games were restored to **Default** after the automated
Peanuts tests.

[Baseline and raw runs](FINDINGS.md#2026-12-03-peanuts-native-tuned-v6-rc2-vs-balemuni-apex-v2) ·
[0007 Peanuts results](FINDINGS.md#2026-12-03-patch-0007-onoff-in-peanuts-native)

## Finding and reproducing R3's Odyssey gain

All timed checks in this section used the same fixed Wooded Kingdom ship
spawn in Eden at 2×.

1. **Our narrow rule was flat.** [Patch 0007](../patches-exp/0007-tu-keep-ubwc-on-mutable-images-on-adreno-a22.patch) activated
   on a 1280×720 RGBA8 UNORM mutable image without a format list. At 950 MHz,
   it averaged **54.63 FPS off and 54.68 on**. The two pairs moved in opposite
   directions. [Runs](FINDINGS.md#2026-12-03-patch-0007-onoff-in-eden-super-mario-odyssey-at-2x)
2. **R3's render-pass policy did not carry over.** On v6-rc2 at 950 MHz,
   switching from `prefer_sysmem` to `bandwidth` dropped **54.33 → 51.82 FPS**.
   Installed StevenMXZ R3 ran at **58.82 FPS** as a same-session reference.
   The tagged R3 source used a broader mutable-image policy and an older Mesa
   base. Its vendor swapchain allocation request targeted A8xx and its One UI
   hint targeted FD740. [Runs](FINDINGS.md#2026-12-03-odyssey-2x-prefer_sysmem-versus-bandwidth) ·
   [Source comparison](FINDINGS.md#2026-11-24-stevenmxz-turnip-v2700-r3-and-gamehub-rutabaga-vs-v6-rc2)
3. **R3's mutable-image change reproduced the gain on its own base.** Built
   the v40 tag at Mesa `c5ef4bdfab` with and without its common mutable-image
   patch, credited upstream to Vauzi-17's Turnip-Z and ported by StevenMXZ.
   Initial NDK r30/API 36 rebuilds cropped the game to the upper-left quadrant
   at 2× in both conditions, including a variant with an A22 swapchain
   compression request. Those attempts were excluded. Matching the official
   ELF's NDK r29/API 35 produced full-frame local rebuilds, with the mutable
   patch as the only source difference between them. The result was
   **47.31 → 59.66 FPS** and **19.78 → 14.13 Mcycles/frame** at 950 MHz.
   The toolchain and API changes were tested together.
   [Runs](FINDINGS.md#2026-12-03-odyssey-2x-r3s-mutable-image-patch-isolated)
4. **Our broader rule recovered the target.** Built
   [experimental patch 0008](../patches-exp/0008-tu-test-broader-mutable-ubwc-on-adreno-a22.patch)
   independently on `ade68f7f4f` with patches 0001–0005, NDK r30/API 34.
   It keeps eligible tiling and compression on A22 for mutable images whose
   view lists include channel-order swaps. General UBWC eligibility and
   the existing NV12 and R8G8/R16 layout handling still apply. Both enabled
   launches logged eligible 2560×1440 RGB10A2 UNORM and 3200×1800 RGBA8 sRGB
   images with 19 view formats and explicit swaps. The whole broader rule was
   toggled, so the logs identify candidate targets without measuring the
   contribution of any individual format. FPS rose **54.89 → 60.00** and
   estimated GPU work fell **16.97 → 11.09 Mcycles/frame** (34.7%), with both
   enabled runs at the cap and lower governed clocks.
   [Runs](FINDINGS.md#2026-12-03-odyssey-2x-broader-mutable-image-compression-on-v6-rc2)

## Playtest package and rendering observations

- **`TUNED-v6broad`** defaults to broad compression off and
  reads `debug.mesa.rpg2.broad.mutable.ubwc=0/1` on startup. Restart Eden
  between conditions. Use 0008 with patches 0001–0005, without stacking 0007.
- **`rpg2-v6broad-auto.zip`** was built with the same A22
  rule enabled in the binary. The ZIP was hash-verified in G2 Downloads and
  subsequently used by the owner. Install once through **Odyssey → GPU Driver
  Manager → Install**, pick the ZIP, then select `TUNED-v6broad-auto`. Normal
  play needs no ADB. Select `TUNED-v6rc2` in the same menu to switch back.
- The owner reported about 60 FPS at 2× in Wooded Kingdom with
  warmed shaders, plus distant environment shadows turning on and off. The
  supplied clip shows the approach through an ivy-lined passage, with a sign
  on the left and two green tanks in the clearing. The comparison window is
  about 0.8–3.0 seconds, before the tanks fire. The owner saw the flicker on
  **v6-rc2 and R3** too. Mr Purple T30 showed no flicker in that check and
  ran around **45 FPS**. The flicker therefore occurs on the baseline. Its
  cause and relative severity remain open. Only the compression-on clip was
  supplied.
- The owner saw no unusual rendering in a brief BOTW
  `v6broad-auto` playtest and reported similar performance. The P5R
  follow-up produced no noticeable difference. Both checks were qualitative.

## Where compression stopped helping FPS

In Metro Kingdom, the owner's save loaded at the daytime New Donk City ship
spawn. With the same camera and build at 2×, the first broader-compression
pair went **35.36 → 36.95 FPS**. The second went **35.42 → 31.58 FPS**.
During the enabled capture of that pair, Android was compiling the Play Store
app and reporting critical memory pressure. Both captures are in the record.
The repeat with no logged
compilation or critical pressure was **29.95 → 29.97 FPS**. The first and
repeat pairs used **11.5%** and **17.8%** less estimated GPU work per frame.

The short follow-up kept broader compression on and FIFO VSync unchanged.
Going from 2× to 1× gave **37.00 → 40.21 FPS**, with **30 FPS 1% lows** in
both runs. Estimated work fell **13.56 → 7.38 Mcycles/frame**, about 46%.
Eden's GPU emulation thread used about 95% of one CPU core and
`VulkanWorker` about 48% at both resolutions. The FPS difference fell within
prior variation. This points toward an emulation or frame-pacing limit
without isolating one. The 1× capture was retried after confirming 720p/1080p
in Eden's UI, since the native mode omitted the expected startup log line.

The automated session restored v6-rc2, 2×, the empty overrides, manual
brightness 34 and the 60-second screen timeout. Eden was stopped, the
screen was verified off, Keep Screen Awake stayed off, and the lock was
released. [Metro raw runs](FINDINGS.md#2026-12-03-odyssey-2x-broader-compression-in-metro-kingdom) ·
[Resolution and thread check](FINDINGS.md#short-metro-resolution-check)

## Local artifacts and next driver pass

The benchmark and playtest ZIPs are in `logs/broad-mutable-build/`.
The build recipes are `logs/build-broad-mutable.sh` and
`logs/build-broad-default-on.sh`. R3's local isolation recipe is
`logs/r3-build-r29-isolation.sh`. The test runners are
`logs/peanuts_bench.py`, `logs/peanuts_mu.py`, `logs/odyssey_mu.py`,
`logs/odyssey_policy.py`, `logs/odyssey_r3_isolation.py`,
`logs/odyssey_broad.py`, `logs/odyssey_metro.py`, and
`logs/odyssey_metro_scaling.py`. Device traces and screenshots are local
under `logs/peanuts-shots/` and `results/com.miHoYo.Yuanshen/shots/`.
The owner clip and still remain local attachments.

Start the next driver pass with the existing P5R Central Street save. Record
one warmed v6-rc2 baseline with GPU clock and busy, present cadence, and CPU
thread samples. The earlier test saw about 53 FPS at 950 MHz and nearly full
GPU busy, so use the new capture to choose a specific driver lever. Test that
lever in two short same-build off/on pairs. Stop if the profile shows no
clear lever or the first sign of a benefit fails to repeat. Cross-review
0008 before any future move into the shipped patch set.
