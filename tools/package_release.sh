#!/bin/sh
# Build a clean, playable release: no demos, no captures, no test assets.
set -e
cd "$(dirname "$0")/.."
OUT=dist/ff4newlife

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j"$(nproc)" --target ff4 >/dev/null

rm -rf "$OUT"
mkdir -p "$OUT/data"
cp build/ff4 "$OUT/ff4"
chmod 755 "$OUT/ff4"

# runtime data only
for d in maps world gfx submaps battle; do
    [ -d "data/$d" ] && cp -r "data/$d" "$OUT/data/"
done
for f in ff4-en-data.json ff4-en-rip.json map_palettes.bin map_sprite_slots.bin \
         layout_rom.json collision.json; do
    [ -f "data/$f" ] && cp "data/$f" "$OUT/data/"
done

# strip anything that is not needed to play
rm -rf "$OUT/data/visual" "$OUT/data/field" 2>/dev/null || true
find "$OUT/data" -name '*_capture*' -prune -exec rm -rf {} + 2>/dev/null || true
find "$OUT" -name '*.smc' -o -name '*.sfc' -o -name '*.srm' | while read -r f; do rm -f "$f"; done

cat > "$OUT/run.sh" <<'RUN'
#!/bin/sh
cd "$(dirname "$0")"
exec ./ff4 "$@"
RUN
chmod 755 "$OUT/run.sh"

cat > "$OUT/README.txt" <<'TXT'
FINAL FANTASY IV - New Life (Linux x86_64)
==========================================
RUN:   ./run.sh        (or ./ff4)
REQUIRES: SDL2 runtime  ->  sudo apt install libsdl2-2.0-0

The game opens in Baron. Controls:
  Arrows/WASD  walk          Z/Space  talk, confirm, cast
  X  cancel    Enter  menu    F5/F9  save/load
  1/2/3  overworld/underground/moon      Esc  quit

No ROM is required at runtime: data/ is the extracted game data.
To rebuild from your own legally owned ROM, see the source repository
(github.com/jojosarah273/ff4newlife): ./tools/build_from_rom.sh <rom>

FINAL FANTASY IV is (c) Square Enix. Non-commercial fan source port.
TXT
tar -C dist -czf FF4_NewLife-linux-x86_64.tar.gz ff4newlife
du -sh "$OUT" FF4_NewLife-linux-x86_64.tar.gz
