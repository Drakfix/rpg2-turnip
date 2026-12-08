# Design: R3-level compression in Eden, without R3's wrong colors

Status: **Phase 1 done, gate failed** (2026-12-07): Odyssey, Dragon Quest and Shadow Generations
write and read the same image in different layouts (FINDINGS, Eden view audit rounds 1-2).
The fallback was built as an opt-in experiment instead: `patches-exp/0010`, TUNED-v6eden
(FINDINGS, "Opt-in build TUNED-v6eden"). Released as an experimental pre-release, `v6-eden-exp` (2026-12-08). Revised after a Codex review
(`.handoff/replies/20261207-185859-ask-codex.md`, local).

## Why

On the A22, patch 0008's broad mutable-image rule is worth **+26% FPS in Odyssey 2X** and
**+6% FPS / −14% GPU cycles in Dragon Quest Monsters** (FINDINGS, 2026-12-03 and 2026-12-07).
It is the whole of R3's lead in both games. It can't ship as is: it gives wrong results in
9 of 19 `tu_viewcheck` cases (FINDINGS, 2026-12-04, patch 0008).

## What exactly breaks

0008 keeps mutable images tiled and UBWC-compressed when upstream would make them linear or
uncompressed. On a7xx gen2 that is only wrong when the app uses the image through a
**dangerous view**:

| Access to a retained image | Result | Can the driver avoid it? |
|---|---|---|
| Write and read in RGBA order, or the sRGB/UNORM/SNORM sibling | correct | — |
| **Any write in a channel-swapped (BGRA-order) format, even when the image itself is BGRA** | wrong: the CCU ignores the swap on tiled images (`bgra_nolist_readrgba` fails 43,202 pixels in mode 2) | only at creation: don't retain BGRA-base images; RGBA images are at risk only if written through a BGRA view |
| Sampled through a channel-swapped view | wrong, fixed by `is_mutable` at creation (test mode 2) | yes, at creation |
| Read or copied as another UBWC class (RGBA8 as R32_UINT, R11G11B10 as R32_UINT, ...) | wrong bits | views: no. Copies: yes, the copy code can stage through the base format |

The layout is chosen in `vkCreateImage`, before any view exists. So safety has to come from
knowing the app never accesses the image in a dangerous way, not from fixing views later.
The dangerous accesses are not only views: Turnip's copy path builds its own internal views
with substituted formats (`tu_clear_blit.cc`), so copies, blits, clears and resolves count too.

Why Eden looks fine on 0008 and R3: Eden lists up to 19 view formats on its big render targets
(2560×1440 R10G10B10A2, 3200×1800 RGBA8 sRGB) "just in case", so upstream falls back. If Eden
only ever creates safe views on them, the fallback costs speed for nothing.

## Design

### Phase 1: measure (instrumented build, no layout change)

Add a view audit behind `debug.mesa.rpg2.view.audit=1`:
- In `tu_image_init`, mark every image that 0008 **would** retain. The layout stays upstream.
- Classify **actual accesses**, not view usage flags (a view's flags say what it may do):
  color-attachment stores, clears and resolves at render-pass begin/end, descriptor writes
  (sampled, input attachment, storage), and both sides of attachment feedback loops.
- Record the **hardware channel order of every write format**, even when it equals the
  image's own format, plus the UBWC class of every read format.
- Audit the effective formats in copies (image↔image, buffer↔image), blits, `ClearColorImage`
  and explicit resolves, including Turnip's internal format substitution.
- Log the first examples per class (extent, image format, view format, usage), print totals
  every 30 s, and log `VkApplicationInfo` app and engine names once.

Run it in every Eden game we can, 3-5 minutes each with some movement and a menu:
Odyssey (Wooded, Metro), Dragon Quest Monsters, BOTW, Skyward, Shadow Generations (it was
garbled on R3), plus any other installed titles. Run Peanuts Native and GameNative too, for contrast.

**Go/no-go:** zero swapped-write and cross-class views in every Eden game. Swapped reads are
acceptable only if Phase 2 sets `is_mutable`.

### Phase 2: the gated rule (only if Phase 1 is clean)

1. **Gate.** A new driconf option, `tu_rpg2_mutable_ubwc`, is enabled in Turnip's built-in
   defaults for Eden's app or engine name (exact string from the Phase 1 log). It applies on
   the A22 only. The prop `debug.mesa.rpg2.mutable.ubwc` overrides it: `0` off everywhere, `1`
   forced on (for testing). Other apps (Peanuts Native, GameNative, Winlator) keep v6's rule
   unchanged.
2. **Rule.** 0008's retention, except for BGRA-order base formats, swapchain, external-memory
   and aliased images, which keep v6's rule. Copies that touch a retained image in another
   UBWC class go through the base format. Plus `is_mutable` on retained images if Phase 1 saw swapped
   reads. That costs nothing if no swapped views occur. Its speed must be checked in the Phase 3 runs.
3. **Tripwire.** The audit stays on whenever the gate is on; it costs one compare per view
   creation. On the first dangerous view on a retained image, log
   `RPG2: unsafe view ..., broad compression off for new images` and stop retaining for every
   later image in the process. Images already created stay at risk until Eden recreates them,
   so this limits a glitch rather than preventing it. That's why Phase 1 has to be clean first.

### Phase 3: validation before it goes into `patches/`

- `tu_viewcheck` with the gate off (the test isn't Eden): **0 self-check failures, all hashes
  equal to stock**. This is the AGENTS.md rule for layout changes.
- `tu_viewcheck` with the prop forced to `1`: every case the rule can handle must match
  stock, including the BGRA-base case (now excluded) and a new **cross-class copy using only
  `VkImage` handles**. The remaining failures (writing an RGBA image through a BGRA view) are
  impossible to fix by construction. For those the tripwire must fire every time; they are
  what the gate and Phase 1 exist for.
- Eden: A-B-A-B on one build with the prop at `0`/auto in Odyssey 2X and Dragon Quest (gain
  expected to match 0008), plus a flicker check in BOTW and stills in Shadow Generations.
- Cross-review by Codex (`agents.py review codex`) before it moves to `patches/`.

## If Phase 1 is not clean

- **Only some Eden games have dangerous views:** the gate can't be per game (Eden doesn't tell the
  driver which game is running). Fall back to a separate opt-in build users pick per game in
  Eden's per-game driver manager, with a list of games verified clean.
- **Either way:** ask Eden to list only the view formats it needs. Then upstream Turnip keeps
  compression by itself and every driver gains. This is the clean long-term fix.

## Effort

Phase 1: one build plus about 1-1.5 h of device time. Phase 2: small, mostly 0008 plus the gate.
Phase 3: about 1.5 h on device. Each phase ends with a FINDINGS entry and raw runs.
