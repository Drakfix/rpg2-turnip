# AHB bus error counts, v6 vs v6 + patch 0011 (2026-12-08)

Tool: `tu_bench <so> 300 all 1` run from `/data/local/tmp` (standalone, no Eden).
Count = new `kgsl ... CP: AHB bus error` lines in `dmesg` across one run
(the kernel rate-limits these to bursts of ~10, so the count is a floor, not a total).
Every logged error is `CP_RL_ERROR_DETAILS_0:0x10008e07` (RB_CCU_CNTL).

| Driver | Env | AHB lines |
|---|---|---|
| stock `/vendor/lib64/hw/vulkan.adreno.so` | - | 0 |
| v6 (release) | default (prefer_sysmem) | 20 |
| v6 | `TU_DEBUG=gmem` | 30 |
| v6 | `TU_DEBUG=sysmem` | 30 |
| v6rb (v6 + 0011) | `TU_RB_BR_ONLY=0` (fix off) | 40 |
| v6rb | `TU_RB_BR_ONLY=1` (fix on) | **0** |
| v6rb | `TU_RB_BR_ONLY=0 TU_DEBUG=gmem` | 50 |
| v6rb | `TU_RB_BR_ONLY=1 TU_DEBUG=gmem` | **0** |

Correctness, v6rb fix off vs on:
- `tu_smoke drv/v6rb.so`: RESULT PASS both (render PASS, compute 0/1024 wrong).
- `TU_BENCH_DUMP` images (fill, heavy_fs, drawcalls), md5 identical off vs on:
  `71ec67b4...` fill, `6de5eeed...` heavy_fs, `3a42c18e...` drawcalls.

Bench frame times in these runs are not a speed comparison (single runs, GPU clock
500-950 MHz between runs).

Build: `out/turnip-a22-TUNED-v6rb-ade68f7f4f-20261208.zip` = patches 0001-0005 +
`patches-exp/0011-tu-a7xx-write-rb-static-regs-on-br-only.patch`,
`-mcpu=cortex-a720+nosve`.
