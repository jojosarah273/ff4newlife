#!/bin/sh
# Build the whole game from a ROM.
#
#   ./tools/build_from_rom.sh [path/to/ff2.smc]
#
# 1. verifies the ROM (size/header),
# 2. runs the ROM -> data extraction (packs, maps, NPCs, sprites),
# 3. configures and builds the engine,
# 4. sanity-runs the headless guard suite (quick) if asked.
#
# The ROM is never copied into the repository.
set -e
cd "$(dirname "$0")/.."

ROM="${1:-ff2.smc}"
if [ ! -f "$ROM" ]; then
    echo "error: ROM not found: $ROM" >&2
    echo "       put your legally owned FF4 SNES ROM there (or pass a path)" >&2
    exit 1
fi
SIZE=$(wc -c < "$ROM")
case "$SIZE" in
    1048576|1049088) : ;;
    *) echo "error: $ROM is $SIZE bytes, expected 1 MiB (headerless or 512-byte header)" >&2
       exit 1 ;;
esac

# the tools read ./ff2.smc
if [ "$ROM" != "ff2.smc" ]; then
    ln -sf "$(cd "$(dirname "$ROM")" && pwd)/$(basename "$ROM")" ff2.smc
fi

# the reference disassembly (guard inputs) lives in a submodule
if [ -d .git ] && [ ! -f third_party/ff4/field/gfx/map_anim_gfx.asm ]; then
    git submodule update --init --recursive >/dev/null 2>&1 || \
        echo "note: third_party/ff4 submodule unavailable; the guards that"
        echo "      read the disassembly will SKIP"
fi

echo "== 1/3 extracting data from the ROM =="
python3 tools/ff4data.py >/dev/null
python3 tools/ff4_palette_truth.py --export-npc >/dev/null
python3 tools/ff4_palette_truth.py --export-palettes >/dev/null
python3 tools/ff4_palette_truth.py --export-slots >/dev/null
python3 tools/ff4_rom_triggers.py "$ROM" data/submaps >/dev/null   # ROM-direct (romhack-safe)
python3 tools/ff4_palette_truth.py --export-trig >/dev/null || true
echo "   packs + maps + NPCs + palettes + triggers written under data/"

echo "== 2/3 building =="
mkdir -p build
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release >/dev/null
make -j"$(nproc)" >/dev/null
cd ..
echo "   build/ff4 built"

echo "== 3/3 verify (quick) =="
./tools/verify_all.sh quick
echo
echo "run the game:  ./build/ff4"
