#!/bin/bash
# FF4 field-scene self-test: every guard, one command, bounded time.
#
#   ./tools/verify_all.sh          # run everything
#   ./tools/verify_all.sh quick     # skip the slow sweeps (verify_all_maps)
#
# Each check is independent; a failure names itself.  "slow" runs the
# full-map sprite sweep (~10 min) - everything else finishes in ~5 min.
cd "$(dirname "$0")/.." || exit 1

FAIL=0
run() {   # name, command
    printf '%-28s' "$1"
    if timeout "${TMO:-600}" "${@:2}" >/tmp/selftest_$1.log 2>&1; then
        echo "PASS"
    else
        echo "FAIL  (log: /tmp/selftest_$1.log)"
        FAIL=1
    fi
}

# The ROM (ff2.smc) is not in the repository.  Guards that read it are
# SKIPPED when it is absent, with a clear note - the demo and the
# pack-based guards do not need it.
# third_party/ff4 is a submodule (the reference disassembly + the rip
# companion file several tools read).  A fresh clone has it empty:
# initialise it once, quietly, when possible.
if [ ! -f third_party/ff4/vanilla/ff4-en-rip.json ] && [ -d .git ]; then
    git submodule update --init --recursive >/dev/null 2>&1 || true
fi
HAVE_ROM=0
[ -f ff2.smc ] && HAVE_ROM=1
skip_if_no_rom() {
    if [ "$HAVE_ROM" -eq 0 ]; then
        printf '%-28s' "$1"
        echo "SKIP (ff2.smc not present - place your own ROM in the repo root)"
        return 0
    fi
    return 1
}

# always build first: a stale binary makes every guard meaningless
if [ -d build ]; then
    cmake --build build -j"$(nproc)" >/tmp/selftest_build.log 2>&1 || {
        echo "BUILD FAILED (see /tmp/selftest_build.log)"; exit 1; }
fi

TMO=120 run unit_tests       ./build/test_dialog data/gfx/window
TMO=300 run ctest            bash -c 'cd build && ctest --output-on-failure'
if ! skip_if_no_rom palette_tables; then
TMO=120 run palette_tables   python3 tools/ff4_palette_truth.py --verify
fi
if ! skip_if_no_rom window_font; then
TMO=120 run window_font      python3 tools/ff4_window_font.py --verify
fi
if ! skip_if_no_rom anim_gfx_data; then
TMO=120 run anim_gfx_data    python3 tools/ff4_bg_anim.py --verify
fi
TMO=120 run message_box      python3 tools/verify_messagebox.py
if ! skip_if_no_rom layouts_from_rom; then
TMO=300 run layouts_from_rom python3 tools/ff4_layout_rom.py
fi
if ! skip_if_no_rom ff4data_packs; then
TMO=300 run ff4data_packs    python3 tools/ff4data.py --verify
fi
if ! skip_if_no_rom warp_audit; then
TMO=300 run warp_audit       python3 tools/ff4_warp_audit.py
fi
if ! skip_if_no_rom field_animation; then
TMO=400 run field_animation  python3 tools/verify_animation.py
fi
TMO=600 run submap_view      python3 tools/verify_submap_view.py
if ! skip_if_no_rom lava_palette; then
TMO=400 run lava_palette     python3 tools/verify_lava_pal.py
fi
TMO=300 run layout_group     python3 tools/verify_layout_group.py
TMO=300 run bridge_z         python3 tools/verify_bridge_z.py
TMO=300 run world_tile_report python3 tools/verify_world_report.py
if ! skip_if_no_rom water_models; then
TMO=60  run water_models     python3 tools/ff4_water_models.py --verify
fi
TMO=400 run world_water     python3 tools/verify_world_water.py
TMO=400 run play             python3 tools/verify_play.py
TMO=700 run full_game       python3 tools/verify_full_game.py
TMO=120 run char_stats      python3 tools/verify_char_stats.py
if ! skip_if_no_rom spells; then
TMO=180 run spells        python3 tools/verify_spells.py
fi
if ! skip_if_no_rom npc_switch; then
TMO=240 run npc_switch    python3 tools/verify_npc_switch.py
fi
if ! skip_if_no_rom levelup; then
TMO=180 run levelup         python3 tools/verify_levelup.py
fi
TMO=600 run battle_scene     python3 tools/verify_battle_scene.py
if ! skip_if_no_rom monster_stats; then
TMO=120 run monster_stats    python3 tools/verify_monster_stats.py
TMO=120 run ai_data          python3 tools/ff4_ai.py
TMO=120 run ai_conds         python3 tools/verify_ai.py
TMO=120 run rom_triggers     python3 tools/ff4_rom_triggers.py ff2.smc --verify
TMO=300 run romhack          python3 tools/verify_romhack.py
TMO=900 run visual_corpus    python3 tools/verify_visual_corpus.py
TMO=120 run text_expand      python3 tools/verify_text.py
TMO=60  run pi_todo_sync     python3 tools/verify_pi_todo.py
TMO=300 run emu_warp         python3 tools/verify_emu_warp.py
TMO=180 run audit_project    python3 tools/audit_project.py
TMO=300 run release          python3 tools/verify_release.py
fi

if [ "${1:-}" != "quick" ]; then
    if ! skip_if_no_rom sprite_sweep; then
TMO=3600 run sprite_sweep    python3 tools/verify_all_maps.py 0 383
fi
else
    echo "(quick mode: skipping the full sprite sweep)"
fi

if [ "$FAIL" -eq 0 ]; then
    echo
    echo "ALL GUARDS GREEN"
    exit 0
else
    echo
    echo "SOME GUARDS FAILED - see /tmp/selftest_*.log"
    exit 1
fi
