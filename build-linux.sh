#!/bin/sh
set -eu
cd "$(dirname "$0")"
case "${1:-}" in
    --x86) shift; arch= ;;
    --x64) shift; arch=--x64 ;;
    *) if [ "$(getconf LONG_BIT)" = 64 ]; then arch=--x64; else arch=; fi ;;
esac
python3 tools/engine_flags.py build/wamr-linux.rsp ${arch:+$arch}
python3 tools/bundle_mods.py dist
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -msse2 -mfpmath=sse -mno-avx \
    src/linux.c src/launcher.c src/world.c src/render.c src/cmod.c @build/wamr-linux.rsp -lm -s -o dist/CAssembly
