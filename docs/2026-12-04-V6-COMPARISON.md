# Retroid Pocket G2 driver comparison, December 2026

TUNED v6 against Qualcomm's system driver 762.31, MrPurple T30 and StevenMXZ Turnip 27.0.0-R3.
(The installed v6-rc2 has the same library as the released v6.)

Cells are **average FPS** (higher is better). Where every driver hits the 60 FPS cap, the cell shows
GPU load instead, as million GPU cycles per frame (lower is better: less heat and battery use).

| Game | Where | TUNED v6 | Stock | T30 | R3 |
|---|---|---:|---:|---:|---:|
| Zelda: Breath of the Wild | Peanuts Native, Kakariko Village | **52.9** | 36.9 | 41.1 | 49.0 |
| Persona 5 Royal | Peanuts Native, Shibuya Central Street | 53.7 | 54.7 | 49.8 | 53.5 |
| Super Mario Odyssey, 2X | Eden, Wooded Kingdom | 54.0 | broken picture | 45.0 | **~60** |
| Shadow Generations (60 FPS patch) | Eden, Rail Canyon entrance | **43.8** | black screen | 38.2 | garbled screen |
| Dragon Quest Monsters (60 FPS patch) | Eden, Rosehill | 43.1 | 45.5 | 44.2 | **46.9** |
| Skyward Sword HD, GPU load at 60 FPS | Eden, Lanayru Sand Sea | 5.3 | 5.5 | 6.5 | 5.1 |
| Assassin's Creed Revelations | GameNative, Constantinople | 43.1 | broken picture | 42.3 | not installed |

## How to read it

- **One 30-second pass per driver** (two for Persona 5 Royal, and for the Odyssey numbers). Treat
  gaps of a few percent as ties: Persona (v6, stock, R3) and AC Revelations
  (v6, T30) are all effectively level.
- Dragon Quest (two runs per driver, December 7): R3 and stock are ahead of v6, T30 is level with it.
  R3's lead comes from the same broader compression as in Odyssey (FINDINGS, December 7).
- AC Revelations is not limited by the GPU, so drivers can't separate much there.
- Skyward: a repeat alternating v6 and R3 twice gave 5.4 vs 5.3 (2% apart), a tie.
- Odyssey 2X numbers are from November 23-24 sessions (v6-rc2).
- Shadow Generations and Skyward combine runs from December 4 and 7.
- Odyssey and Dragon Quest are where R3 is faster: it compresses more images. On this GPU that
  returns wrong colors in a synthetic test (see FINDINGS, patch 0008). An Eden-only experimental
  build with the same rule is released as TUNED v6 Eden (experimental).
- Not tested: Far Cry 2, Trails in the Sky 2nd Chapter Demo.

Raw runs and details: [FINDINGS.md](FINDINGS.md#2026-12-07-tuned-v6-vs-stock-t30-and-r3-remaining-games).
