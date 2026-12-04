#!/usr/bin/env bash
# Builds test/tu_viewcheck for Android arm64 (mutable-format view correctness test).
# Output: ~/turnip-build/test/tu_viewcheck, copied to <repo>/out/
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="${ROOT:-$HOME/turnip-build}"
TC="$ROOT/ndk/toolchains/llvm/prebuilt/linux-x86_64/bin"
OUT="$ROOT/test"
mkdir -p "$OUT" "$HERE/../out"
for s in vc_tri.vert vc_pattern.frag vc_fetch.frag vc_fetchu.frag; do
  var="${s%.*}_${s##*.}"
  glslangValidator -V --vn "$var" -o "$OUT/$var.h" "$HERE/shaders/$s" >/dev/null
done
"$TC/aarch64-linux-android34-clang" -O2 -Wall -Wno-unused-variable -I"$OUT" \
  -o "$OUT/tu_viewcheck" "$HERE/tu_viewcheck.c" -ldl -lm
cp "$OUT/tu_viewcheck" "$HERE/../out/tu_viewcheck"
ls -la "$OUT/tu_viewcheck"
