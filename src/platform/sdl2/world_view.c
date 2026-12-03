/**
 * @file world_view.c
 * @brief Engine piece: the world-map viewport.
 *
 * In the game only a 256x224 window of the world is visible, and the
 * actor moves inside it while the camera follows.  That is exactly what
 * this does - no mode 7, no HDMA: the world is a bitmap, the viewport is
 * a rectangle, the camera keeps the actor centred (clamped to the world).
 *
 *   world map     2048x2048 px (overworld / underground), 512x512 (moon)
 *   viewport      256x224 logical px, integer-scaled to the window
 *   actor         world pixel position, moved with the arrow keys
 *   camera        actor - viewport/2, clamped to the world bounds
 *
 * Controls:  arrows / WASD  move the actor (camera follows)
 *            T              toggle whole-map view / viewport view
 *            +/- or wheel   zoom (viewport view)
 *            1 / 2 / 3      overworld / underground / moon
 *            R              recentre
 *            Esc / Q        quit
 */
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>
#ifdef FF4_HAVE_SDL2_TTF
#include <SDL_ttf.h>
#endif

#include "ff4/core/ff4_gfx.h"
#include "ff4/core/ff4_window_text.h"
#include "ff4/core/ff4_dialog_layout.h"
#include "ff4/core/ff4_frame.h"
#include "ff4/core/ff4_anim.h"
#include "ff4/platform/app_paths.h"

/* the game stack: FF4_GameState + the asset DB + the menu engine.
 * These are the ff4_core engine modules the guarded tests already
 * validate (test_events/test_menu/test_field/test_scene); the playable
 * demo wires them to the ROM-faithful renderer. */
#include "ff4/core/ff4_state.h"
#include "ff4/engine/asset_db.h"
#include "ff4/engine/menu_engine.h"
#include "ff4/engine/event_engine.h"
#include "ff4/engine/battle_engine.h"
#include "ff4/core/ff4_math.h"

#define WIN_DEFAULT_W 1280
#define WIN_DEFAULT_H 960
/* runtime window size (the window is resizable, and fullscreen changes it) */
static int win_w = WIN_DEFAULT_W;
static int win_h = WIN_DEFAULT_H;

/* FF4_NOCLIP / the N key: disable collision so the renderer (including the
 * overhang layer) can be inspected without being blocked by geometry. */
static int noclip;
/* C key: tint every visible cell green (walkable) / red (blocked) so the
 * collision table can be checked against the real map by eye. */
static int show_coll;
/* Player z-level, mirroring $d2 in move.asm: rebuilt from the tile the player
 * stands on (byte1 & 0x03) and HELD while standing on a bridge (byte1 & 0x04).
 * Water/aquifer and bridge tiles are not flat passable/impassable -- moving is
 * gated on this z matching the destination's z bits. */
static int player_z = 2;
/* global frame counter: NPC idle animation uses this (the game uses $7a for
 * NPCs and $7b for the player, which is why they are not in sync) */
static unsigned frame_counter;
/* tile/water animation phase pins (shared by the sub-map tile anim and
 * the world-water shimmer - both are the $7a 8-frame/phase cadence) */
static int sm_phase_env = -1;            /* FF4_ANIMPHASE pins 0..3 */
static int sm_noanim;                    /* FF4_NOANIM pins phase 0 */
static int dlg_on;                       /* a message box is on screen */
static char dlg_text[1024];

/* ---- message pages: word-wrapped lines, 4 per page ---- */
static char dlg_page[16][FF4_DLG_LINES][FF4_DLG_COLS + 1];
static int dlg_npages = 1, dlg_curpage;

/* ---- the game stack (new game: Cecil + Kain, as the prologue) ---- */
static FF4_AssetDB pdb;
static FF4_GameState pg;
static FF4_MenuCtx pmenu;
static int game_ready;
static int menu_open;
static int msgbox_active;                /* dialog is paged & closable */
static int talk_cooldown;                /* frames before A retriggers */

/* FF4_KEYS="frame:scancode:len,..." scripted input for tests/demos
 * (scancodes: 79 right 80 left 81 down 82 up 29 z 27 esc 20 q
 *  40 enter 22 s 4 a ... - SDL2 values) */
#define KEYS_SCRIPT_MAX 64
static struct { int at, code, len; } keys_script[KEYS_SCRIPT_MAX];
static int keys_script_n;

/* ---- the event VM (ff4_event_*, validated by test_events) ---- */
static void game_sync_position(void);
static void chest_open(int cx, int cy, int xdest, int ydest);
static void event_start(int id);
static void battle_begin(int formation);
static void event_pump(void);
static void event_dialog_closed(void);
static FF4_EventRun erun;

/* ---- battle scene (ff4_battle_*, validated by test_battle) ---- */
static int battle_active;
static int battle_cmd_open;
static int battle_msg;               /* frames of the result banner */
static char battle_msg_text[96];
static FF4_Rng brng;
static uint32_t battle_frames;
static int battle_slot;              /* party slot whose command is asked */
static int battle_cmd_wait;          /* frames the command window has waited */
static int battle_pending_cmd;       /* a magic command awaiting its spell */
static int battle_encounter_cooldown;
static int world_steps;                    /* steps since the last check */
static uint8_t world_rng_state = 0x5A;     /* deterministic LCG for pacing */
static int erun_active;
static int erun_wait_dialog;      /* blocked on the message box */
static int erun_wait_battle;      /* a scripted battle is running */
static int erun_wait_menu;        /* a shop/inn menu is open */
static int erun_skipped;          /* actions we cannot render yet */
/* NPC palette search: H/J shift every NPC palette so the right one can be
 * found by eye; FF4_NPCPAL sets the starting shift. */
/* Found in game by eye: the correct shift differs per map. Baron town is 13,
 * Village of Mist is 5. FF4_NPCPAL, and the [ ] keys, override the table. */
static int npc_pal_shift = 0;
static int npc_pal_forced = 0;

/* Story sprites that appear only under particular event switches. They are drawn
 * from the map's NPC file like any other, so they are filtered by cell here until
 * the event conditions can be evaluated. Positions reported in game; see
 * ff4_cell.txt. */
static const struct { int map, x, y; const char *what; } hidden_npc[] = {
    { 1,  8, 16, "Village of Mist: Kain"  },
    { 1, 14,  9, "Village of Mist: Rydia" },
};

static int npc_is_hidden(int map, int x, int y)
{
    size_t k;
    for (k = 0; k < sizeof hidden_npc / sizeof hidden_npc[0]; ++k)
        if (hidden_npc[k].map == map && hidden_npc[k].x == x && hidden_npc[k].y == y)
            return 1;
    return 0;
}

/* The map's shift is right for most sprites but not all: the game picks each
 * NPC's palette from the map's two (npcPalette1/2), and a few records in the rip
 * carry the other one. Individual cells can be corrected here.
 * Report the cell and the palette that matches, e.g. { 2, 16, 10, 12, "Kaipo" }. */
static const struct { int map, x, y, pal; const char *what; } npc_pal_fix[] = {
    /* { 2, 16, 10, 12, "Kaipo: dancer" }, */
};

/* cast to int: with an empty table the comparison would be `unsigned < 0`,
 * which gcc flags as always-false */
#define NPC_PAL_FIX_COUNT \
    ((int)(sizeof npc_pal_fix / sizeof npc_pal_fix[0]))

static int npc_pal_fix_for(int map, int x, int y, int *out)
{
    int k;
    for (k = 0; k < NPC_PAL_FIX_COUNT; ++k)
        if (npc_pal_fix[k].map == map && npc_pal_fix[k].x == x && npc_pal_fix[k].y == y) {
            *out = npc_pal_fix[k].pal;
            return 1;
        }
    return 0;
}

/* The exported .npc data now carries ABSOLUTE palette indices, taken from
 * data/npc_pal.json (measured in game: Baron 13/1, Mist 5/13).  So the engine
 * adds no base -- H/J remain as a debug offset for searching new maps. */
static int npc_pal_for_map(int map)
{
    (void)map;
    return 0;
}
static int sm_npc_dirty;
static int curtain_this_frame;   /* warp curtain state of the frame just drawn */
/* Mosaic transition (field/event.asm EventCmd_d2 + EventMosaicTbl @fa66):
 * $2106 ramps the block size 0 -> 15 -> 0 over 64 frames (2 frames per step).
 * We apply the same thing as a post pass on the viewport. */
static int mosaic_blk;           /* 1 = off, N = NxN blocks */

static const uint8_t event_mosaic_tbl[32] = {
    0x0F, 0x1F, 0x2F, 0x3F, 0x4F, 0x5F, 0x6F, 0x7F,
    0x8F, 0x9F, 0xAF, 0xBF, 0xCF, 0xDF, 0xEF, 0xFF,
    0xEF, 0xDF, 0xCF, 0xBF, 0xAF, 0x9F, 0x8F, 0x7F,
    0x6F, 0x5F, 0x4F, 0x3F, 0x2F, 0x1F, 0x0F, 0x0F
};
static int show_npcpal = 0;    /* palette readout: K toggles (debug only) */
/* NPCs hold still, for comparing palettes against the real game. Toggled with F,
 * or FF4_NPCFREEZE=1 to start frozen. Animation stops too. */
static int npc_frozen = 0;

/* ---- Palette Inspector Mode ---- */
static int pal_inspect_mode = 0;
static int pal_inspect_npc = -1;  /* selected NPC index, -1 = none */
static int pal_inspect_recorded[32];  /* recorded palettes for each NPC */

/* ---- sub-map state (data/submaps/<id>.{png,over.png,walk,props}) ---- */
static int sm_map = -1;
/* ---- ff4map runtime packs (tools/ff4data.py; docs/ARCHITECTURE.md) ----
 * The uniform data layer: per-map cell arrays + shared art.  The engine
 * renders per cell from the atlas instead of loading baked PNGs; the
 * exporter's PNGs remain the VERIFICATION references for the guards. */
static uint8_t pk_cells[2][1024];      /* BG1 cells, group 0/1 */
static uint8_t pk_bg2c[2][1024];        /* BG2 cells, group 0/1 (0xFF = none) */
static int pk_loaded;                   /* pack available for this map */
static int pk_has_g1, pk_ts, pk_sheet_id, pk_pal_line;
static uint8_t *pk_flags;               /* 0x400 (lo,hi) per sub-tile */
static uint8_t *pk_sheet_idx;           /* 0x400 tiles x 64 idx bytes */
static uint8_t *pk_anim_idx;            /* 4 phases x 16 slots x 64 */
static uint8_t *pk_palettes;            /* lines x 8 x 8 x RGBA */
static SDL_Texture *pk_atlas_o;         /* opaque (BG2): alpha 255 everywhere */
static SDL_Texture *pk_atlas_t;         /* transparent (BG1): alpha 0 at idx 0 */
#define PK_ATLAS_COLS 64
#define PK_ATLAS_ROWS 17                /* 16 static + 1 animated (4 phases) */

/* ---- world packs (data/world/<name>.ff4world; tools/ff4data.py) ---- */
static uint8_t *wp_cells;            /* w*h composed-cell ids */
static uint8_t *wp_base;             /* 128*4 */
static uint8_t *wp_assign;           /* 256 */
static uint8_t *wp_gfx;              /* nart*64 art bytes (8bpp expanded) */
static uint8_t *wp_pal;              /* 64*4 RGBA */
static uint8_t *wp_wateranim;       /* 4 phases x 512 B (FFW2) */
static int wp_w, wp_h, wp_nart, wp_loaded, wp_has_wateranim;

static void wp_free(void)
{
    free(wp_cells); wp_cells = NULL;
    free(wp_base); wp_base = NULL;
    free(wp_assign); wp_assign = NULL;
    free(wp_gfx); wp_gfx = NULL;
    free(wp_pal); wp_pal = NULL;
    free(wp_wateranim); wp_wateranim = NULL;
    wp_loaded = 0;
}

static int wp_load(const char *name)
{
    char path[512];
    uint8_t hdr[12];
    FILE *f;
    size_t n;

    wp_free();
    snprintf(path, sizeof path, "data/world/%s.ff4world", name);
    if (!ff4_resolve_path(path, path, sizeof path))
        return -1;
    f = fopen(path, "rb");
    if (!f)
        return -1;
    if (fread(hdr, 1, 12, f) != 12 ||
        (memcmp(hdr, "FFW1", 4) != 0 && memcmp(hdr, "FFW2", 4) != 0)) {
        fclose(f);
        return -1;
    }
    wp_has_wateranim = (memcmp(hdr, "FFW2", 4) == 0);
    wp_w = hdr[4] | (hdr[5] << 8);
    wp_h = hdr[6] | (hdr[7] << 8);
    wp_nart = hdr[8] | (hdr[9] << 8);
    n = (size_t)wp_w * wp_h;
    wp_cells = (uint8_t *)malloc(n);
    wp_base = (uint8_t *)malloc(512);
    wp_assign = (uint8_t *)malloc(256);
    wp_gfx = (uint8_t *)malloc((size_t)wp_nart * 64);
    wp_pal = (uint8_t *)malloc(64 * 4);
    wp_wateranim = (uint8_t *)malloc(4 * 512);
    if (!wp_cells || !wp_base || !wp_assign || !wp_gfx || !wp_pal ||
        !wp_wateranim ||
        fread(wp_cells, 1, n, f) != n ||
        fread(wp_base, 1, 512, f) != 512 ||
        fread(wp_assign, 1, 256, f) != 256 ||
        fread(wp_gfx, 1, (size_t)wp_nart * 64, f) != (size_t)wp_nart * 64 ||
        fread(wp_pal, 1, 64 * 4, f) != 64 * 4) {
        fclose(f);
        wp_free();
        return -1;
    }
    if (wp_has_wateranim) {
        if (fread(wp_wateranim, 1, 4 * 512, f) != 4 * 512) {
            fclose(f);
            wp_free();
            return -1;
        }
    } else {
        memset(wp_wateranim, 0, 4 * 512);
    }
    fclose(f);
    wp_loaded = 1;
    if (getenv("FF4_TRACE"))
        printf("[world] pack %s: wateranim %d, phase1 slot1 head %02x%02x\n",
               wp_has_wateranim ? "FFW2" : "FFW1", wp_has_wateranim,
               wp_wateranim ? wp_wateranim[512 + 64] : 0,
               wp_wateranim ? wp_wateranim[512 + 65] : 0);
    return 0;
}

static void pk_free_art(void)
{
    free(pk_flags); pk_flags = NULL;
    free(pk_sheet_idx); pk_sheet_idx = NULL;
    free(pk_anim_idx); pk_anim_idx = NULL;
    free(pk_palettes); pk_palettes = NULL;
    if (pk_atlas_o) { SDL_DestroyTexture(pk_atlas_o); pk_atlas_o = NULL; }
    if (pk_atlas_t) { SDL_DestroyTexture(pk_atlas_t); pk_atlas_t = NULL; }
    pk_loaded = 0;
}

static int pk_load(int id, int group)
{
    char path[512];
    FILE *f;
    uint8_t hdr[12];
    long n;

    pk_loaded = 0;
    pk_has_g1 = 0;
    snprintf(path, sizeof path, "data/maps/%d.ff4map", id);
    if (!ff4_resolve_path(path, path, sizeof path))
        return -1;
    f = fopen(path, "rb");
    if (!f)
        return -1;
    if (fread(hdr, 1, 12, f) != 12 || memcmp(hdr, "FFM1", 4) != 0) {
        fclose(f);
        return -1;
    }
    pk_ts = hdr[4] | (hdr[5] << 8);
    pk_sheet_id = hdr[6] | (hdr[7] << 8);
    pk_pal_line = hdr[8];
    pk_has_g1 = hdr[10];
    fseek(f, 12, SEEK_SET);
    if (fread(pk_cells[0], 1, 1024, f) != 1024 ||
        fread(pk_bg2c[0], 1, 1024, f) != 1024) {
        fclose(f);
        return -1;
    }
    if (group && pk_has_g1) {
        fseek(f, 12 + 4096, SEEK_SET);
        if (fread(pk_cells[1], 1, 1024, f) != 1024 ||
            fread(pk_bg2c[1], 1, 1024, f) != 1024) {
            fclose(f);
            return -1;
        }
    } else if (group) {
        memcpy(pk_cells[1], pk_cells[0], 1024);
        memcpy(pk_bg2c[1], pk_bg2c[0], 1024);
    }
    fclose(f);
    pk_loaded = 1;
    return 0;
}            /* -1 = on a world map */
/* FF4_WARPTO may name any map; most maps are not a warp destination, so when
 * no warp entry matches we synthesise a direct jump instead of silently
 * showing the first warp's target. */
static int force_map = -1;
static FF4_GfxSurface sm_img;
static FF4_GfxSurface sm_over;     /* upper z-level cells, RGBA */
static uint8_t sm_walk[1024];
static uint8_t sm_props[2048];     /* 2 bytes per cell: tile b1, b2 */
static uint8_t sm_tileidx[1024];   /* tile index per cell (255 = empty) */
static uint8_t sm_dirs[1024];      /* allowed directions per cell (0x0F = all) */

/* --- NPCs (data/submaps/<id>.npc): "x y dir pal sheet<TAB>text" --- */
#define SM_NPC_MAX 32
/* InitNPCSwitch (field/data/init_npc_switch.asm, ROM 0x?): the boot
 * values of the 512 NPC visibility switch bits.  CheckNPCSwitch
 * (@c3ef) tests bit (gfx_id & 7) of npc_switches[(gfx_id >> 3) +
 * 0x20*($1701 or $0fe5<0)].  Keep this byte-identical to the ROM - the
 * guard tools/verify_npc_switch.py checks it. */
static const uint8_t init_npc_switch[64] = {
    0xDB, 0xFE, 0xFC, 0xF3, 0xBF, 0xE4, 0xFF, 0xFF,
    0x1E, 0xF8, 0xFF, 0xFF, 0x03, 0x7C, 0x1C, 0x67,
    0x0D, 0xB8, 0xFC, 0xFE, 0xD2, 0xFF, 0xFF, 0xBF,
    0x6F, 0xB1, 0xFF, 0xFF, 0x7E, 0xED, 0xDB, 0x8D,
    0xFF, 0x3D, 0xC0, 0x2F, 0xDC, 0x0D, 0xDE, 0xEF,
    0xFF, 0xFF, 0xFF, 0xFF, 0x3F, 0x4F, 0xFF, 0xFF,
    0xFF, 0xEF, 0xFD, 0x83, 0xFF, 0xFF, 0xFC, 0xFD,
    0xFF, 0x6F, 0xFF, 0x7E, 0x3F, 0xFF, 0xFF, 0xFF
};
static uint8_t npc_switches[64];

static struct SmNpc {
    int x, y, dir, pal, sheet, gfx_id;
    int pal_raw;                   /* raw palette field (0-3) from .npc file */
    int pal_fix;                   /* absolute palette, -1 = use computed or pal + shift */
    int empty;
    int random, speed;             /* randomMovement, speed 0..3 */
    int animated;                  /* idle animation on/off */
    int facing, step_px, step_dir, wait;
    int acc;                       /* $08ff: direction-repath accumulator */
    int push;                      /* frames left of 'step aside' for the player */
    int z;                         /* this NPC's z-level (mirrors the player) */
    SDL_Texture *tex[8];           /* [facing*2 + frame] */
    int built;
    char text[320];
} sm_npc[SM_NPC_MAX];
static int sm_npc_count;

static void pal_inspect_init(void)
{    int i;
    pal_inspect_mode = 1;
    pal_inspect_npc = sm_npc_count > 0 ? 0 : -1;
    for (i = 0; i < 32; i++)
        pal_inspect_recorded[i] = -1;  /* -1 = not recorded */
    printf("[palette_inspect] mode enabled, %d NPCs\n", sm_npc_count);
    if (pal_inspect_npc >= 0) {
        printf("[palette_inspect] selected NPC %d at (%d,%d) sheet=%d pal=%d\n",
               pal_inspect_npc, sm_npc[pal_inspect_npc].x,
               sm_npc[pal_inspect_npc].y, sm_npc[pal_inspect_npc].sheet,
               sm_npc[pal_inspect_npc].pal);
    }
}

#define SM_ANIM_PHASES 4
static int sm_w, sm_h;             /* cells */
static int sm_tiles = 32;          /* cells per side (32) */
static int sm_tex_dirty;
static SDL_Texture *sm_tex;
static SDL_Texture *sm_over_tex;
/* Tile animation: field/bg_anim.asm TfrBGAnimGfx advances the phase every
 * 8 frames through 4 phases ($7a & 0x18, gated by $7a & 0x06 == 0).
 * data/submaps/<id>.anim0..3.png hold only the animated cells. */
static FF4_GfxSurface sm_anim[SM_ANIM_PHASES];
static FF4_GfxSurface sm_over_ph[SM_ANIM_PHASES];
static SDL_Texture *sm_over_tex_ph[SM_ANIM_PHASES];
static SDL_Texture *sm_anim_tex[SM_ANIM_PHASES];
static int sm_anim_count;

/* Cell triggers (field/trigger.asm; MapTriggers1/2 decoded by the rip).
 * data/submaps/<id>.trig: "x y map xDest yDest dir event" - fired when the
 * party ENTERS that cell. */
#define SM_TRIG_MAX 32
static struct { int x, y, map, dx, dy, dir, event; } sm_trig[SM_TRIG_MAX];
/* $1701: 0 when the map was entered from the overworld, 1 from the
 * underground/moon.  Selects <id>.trig or <id>.trig1. */
static int sm_trig_group;

/* Same $1701 selects the LAYOUT group (DecodeSubTilemap @feba): group 1
 * reads its tilemap from SubTilemap2 (pointer word 256+id, base 18/8000)
 * - the underground/moon render of the SAME map id.  Emulator-proven for
 * group 0 (the intro airship scene == map 381, group 0, 386/390 cells);
 * group 1 is the ASM rule.  The rip's mapLayouts2 == group 1. */
static int sm_layout_group;

/* filename infix for the layout group ("" or ".g1"), with fallback:
 * only maps whose group-1 layout differs (and layout ids < 128) have a
 * .g1 export.  FF4_LAYOUTG1=1 forces it for testing. */
static const char *sm_layout_infix(int id)
{
    static int cache_id = -1, cache_group = -1, cache_yes;
    int want = sm_layout_group;
    FILE *f;
    char p[512];

    {   /* FF4_LAYOUTG1 overrides in BOTH directions (0 = force group 0) */
        const char *e = getenv("FF4_LAYOUTG1");

        if (e)
            want = atoi(e) ? 1 : 0;
    }
    if (!want)
        return "";
    if (id == cache_id && want == cache_group)
        return cache_yes ? ".g1" : "";
    cache_id = id;
    cache_group = want;
    snprintf(p, sizeof p, "data/submaps/%d.g1.png", id);
    cache_yes = ff4_resolve_path(p, p, sizeof p);
    return cache_yes ? ".g1" : "";
}

static int sm_trig_count;

/* Previous-map stack for exit tiles (props2 & 0x10).  FF4 keeps a ring of
 * previous maps ($172C); we only need to come back from a door. */
#define MAP_STACK_MAX 8
static struct { int is_world, id, cx, cy; } map_stack[MAP_STACK_MAX];
static int map_depth;

/* a pending trigger warp, applied at the curtain midpoint */
static int tw_active;
static struct { int map, x, y, dir, event; } tw;
static int tw_reported;
static int warp_frames;   /* defined below; needed by trigger_warp() */

static void load_sprite_slots(void);
static void sm_trig_load(int id);
static int  sm_trig_find(int cx, int cy);
static void trigger_warp(int map, int x, int y, int dir, int event);
static void actor_sprites_for_map(int map, int char_id);
static void sprite_load(int sheet, int pal);
static int sprite_sheet_id;
static int sprite_pal_id;

/* Content box of the loaded sub-map, in pixels.  A shop interior is a 9x11
 * room inside the 32x32-cell (512x512) canvas; the rest of the canvas is
 * unused.  The camera centres this box when it is smaller than the viewport
 * and clamps to it otherwise, so small rooms sit in the middle of the screen
 * with black around them instead of hugging the top-left corner. */
static int sm_box_x0, sm_box_y0, sm_box_x1, sm_box_y1;

static void sm_compute_box(void)
{
    int x, y, x0 = -1, y0 = -1, x1 = -1, y1 = -1;

    sm_box_x0 = 0; sm_box_y0 = 0;
    sm_box_x1 = sm_img.w; sm_box_y1 = sm_img.h;
    if (!sm_img.pixels)
        return;
    for (y = 0; y < sm_img.h; ++y)
        for (x = 0; x < sm_img.w; ++x) {
            uint32_t p = sm_img.pixels[(size_t)y * sm_img.w + x];

            if ((p & 0x00ffffffu) == 0)      /* black = unused cell */
                continue;
            if (x0 < 0 || x < x0) x0 = x;
            if (y0 < 0 || y < y0) y0 = y;
            if (x > x1) x1 = x;
            if (y > y1) y1 = y;
        }
    if (x0 >= 0) {
        sm_box_x0 = x0 & ~15;              /* snap to cell edges */
        sm_box_y0 = y0 & ~15;
        sm_box_x1 = (x1 | 15) + 1;
        sm_box_y1 = (y1 | 15) + 1;
    }
}

/* forward declarations of the view globals defined below */
static SDL_Renderer *ren;
static double cam_x, cam_y, zoom;
static int vw, vh;
static uint8_t *read_file(const char *path, size_t *len);
/* draw the world viewport per cell from the pack (docs/ARCHITECTURE.md
 * step 1) into an ARGB buffer - one pass, direct pixel writes.
 * Equivalent to compose_view()'s .idx/.pal path - byte-verified by
 * tools/ff4data.py --verify against the reference world PNGs. */
/* TfrBGAnimGfx phase for the water: same $7a cadence as the sub-map
 * tile animation (8 frames per phase, 4 phases), pinned by
 * tools/ff4_water_models.py --verify against emulator VRAM captures */
static int wp_water_phase(void)
{
    if (sm_noanim)
        return 0;
    if (sm_phase_env >= 0 && sm_phase_env <= 3)
        return sm_phase_env;
    return (frame_counter >> 3) & 3;
}

/* The world-water shimmer (TfrBGAnimGfx @cb5f): 8 animated tile slots
 * hold the staged MapAnimGfx phases (byte-proven).  In the engine's
 * palette space the slots carry the same band tiles (base 0x80..0x87):
 * the phase art's nonzero bytes are the wave flecks (index + the
 * tile's palette assign - the ocean blues group), its zero bytes fall
 * back to the static export's art, which is emulator-verified as the
 * correct base.  The staged art drifts one pixel per phase - the
 * visible shimmer. */
static void wp_pass(uint32_t *out, int ou, int ov)
{
    int cx0 = (int)(cam_x / 16), cy0 = (int)(cam_y / 16);
    int cxx, cyy;
    int wphase = wp_water_phase();

    if (!wp_loaded)
        return;
    for (cyy = cy0; cyy <= cy0 + ov / 16 + 1; ++cyy)
        for (cxx = cx0; cxx <= cx0 + ou / 16 + 1; ++cxx) {
            int cx = cxx & (wp_w - 1), cy = cyy & (wp_h - 1);
            int c = wp_cells[(size_t)cy * wp_w + cx];
            int k;

            for (k = 0; k < 4; ++k) {
                int bt = wp_base[c * 4 + k];
                int pb = wp_assign[bt];
                const uint8_t *art = wp_gfx + (size_t)bt * 64;
                const uint8_t *anim = NULL;
                int ox = (cxx * 16 + (k % 2) * 8) - (int)cam_x;
                int oy = (cyy * 16 + (k / 2) * 8) - (int)cam_y;
                int y, x;

                /* the animated slots: base 0x80..0x87 -> slot 0..7 */
                if (bt >= 0x80 && bt <= 0x87)
                    anim = wp_wateranim + wphase * 512 +
                           (size_t)(bt - 0x80) * 64;
                for (y = 0; y < 8; ++y) {
                    int sy = oy + y;

                    if (sy < 0 || sy >= ov)
                        continue;
                    for (x = 0; x < 8; ++x) {
                        int sx = ox + x;
                        int ci;
                        const uint8_t *cc;

                        if (sx < 0 || sx >= ou)
                            continue;
                        ci = art[y * 8 + x];
                        if (anim && anim[y * 8 + x])
                            ci = anim[y * 8 + x];
                        ci = (ci + pb) % 64;
                        cc = wp_pal + ci * 4;
                        out[(size_t)sy * ou + sx] =
                            0xFF000000u | ((uint32_t)cc[0] << 16) |
                            ((uint32_t)cc[1] << 8) | cc[2];
                    }
                }
            }
        }
}


/* ================================================================== */
/*  ENGINE BODY - recovery stage 1 (the world view)                   */
/*                                                                    */
/*  Everything below was rebuilt after the truncation incident        */
/*  (commit 2d695b5).  Stage 1 scope: boot, camera, movement, the      */
/*  world view from the .ff4world packs (wp_pass) with the .idx/.pal  */
/*  compose_view as the A/B fallback (FF4_NOWORLDPACK=1), the actor    */
/*  sprite from the ROM's PlayerSpriteTiles, the lava palette cycle   */
/*  (UpdateLavaPal @c4cd), and the [wtile] cell reporter.             */
/*                                                                    */
/*  Guards that lock this stage: verify_world_report.py,              */
/*  verify_lava_pal.py, and the pack-vs-idx A/B screenshot test.      */
/*  Sub-maps (FF4_WARPTO) return in stage 2.                           */
/* ================================================================== */

static uint8_t *read_file(const char *path, size_t *len)
{
    char full[512];
    FILE *f;
    long n;
    uint8_t *buf;

    if (!ff4_resolve_path(path, full, sizeof full))
        return NULL;
    f = fopen(full, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (uint8_t *)malloc(n ? n : 1);
    if (n && fread(buf, 1, n, f) != (size_t)n) {
        fclose(f);
        free(buf);
        return NULL;
    }
    fclose(f);
    if (len)
        *len = n;
    return buf;
}

/* ----------------------- world map data -------------------------- */

typedef struct World {
    const char *name;          /* display name for [wtile] reports */
    const char *stem;          /* file stem (lowercase) */
    const char *file;          /* data/world/<stem>.png */
    FF4_GfxSurface img;        /* the composed world PNG (whole-map view) */
    int loaded;
    uint8_t *idx;              /* (cells*16)^2 palette indices, 1 byte/px */
    uint8_t *pal;              /* 64 RGBA colors as stored */
    uint8_t *work_pal;         /* pal copy with the lava cycle applied */
    uint8_t *lavapal;          /* 4 sets x 8 BGR555 (underground only) */
    int idx_w, idx_h;          /* pixels */
    int cells;                 /* map cells per side */
    uint8_t *walk;             /* cells*cells byte1 per cell */
    uint8_t *tiles;            /* cells*cells composed tile per cell */
    uint8_t *base;             /* composed tile -> 4 base tiles (128*4) */
    uint8_t *assign;           /* base tile -> palette base (256) */
    uint8_t *props;            /* cells*cells byte2 per cell */
} World;

/* the world map is 256x256 cells (4096x4096 px); the moon is 64x64
 * (1024x1024 px).  Cell = one 16x16 composed tile. */
static World worlds[3] = {
    { .name = "Overworld",   .stem = "overworld",
      .file = "data/world/overworld.png" },
    { .name = "Underground", .stem = "underground",
      .file = "data/world/underground.png" },
    { .name = "Moon",        .stem = "moon",
      .file = "data/world/moon.png" },
};
static int cur = 0;                 /* current world index */
static World *W = &worlds[0];

/* world pixel position of the party (the sprite is centred on it) */
static double ax = 15 * 16 + 8, ay = 16 * 16 + 8;

/* LavaPalTbl (field/pal_anim.asm @c4e0): one step every 16 frames,
 * full cycle 128 frames.  Steps 0..7 select LavaAnimPal sets. */
static const uint8_t lava_pal_tbl[8] = { 0, 1, 2, 3, 3, 2, 1, 0 };
/* FF4_LAVASTEP pins the step index (0..7); -1 = natural cadence */
static int lava_step_env = -1;

/* UpdateLavaPal @c4cd: the underground cycles the 8 colors at
 * palette entries 18..25 (CGRAM group 1) through 4 sets of
 * LavaAnimPal.  Set k lives at lavapal[k*16 .. k*16+15] as BGR555. */
static void world_patch_palette(World *w, int step)
{
    int k;

    if (!w->lavapal)
        return;
    if (step < 0 || step > 7)
        step = 0;
    for (k = 0; k < 8; ++k) {
        unsigned v = w->lavapal[lava_pal_tbl[step] * 16 + k * 2] |
                     ((unsigned)w->lavapal[lava_pal_tbl[step] * 16 + k * 2 + 1] << 8);
        unsigned r = ((v & 0x1F) << 3) | ((v >> 2) & 7);
        unsigned g = (((v >> 5) & 0x1F) << 3) | ((v >> 7) & 7);
        unsigned b = (((v >> 10) & 0x1F) << 3) | ((v >> 12) & 7);

        w->work_pal[(18 + k) * 4 + 0] = (uint8_t)r;
        w->work_pal[(18 + k) * 4 + 1] = (uint8_t)g;
        w->work_pal[(18 + k) * 4 + 2] = (uint8_t)b;
        w->work_pal[(18 + k) * 4 + 3] = 0xFF;
    }
}

/* keep the pack's palette in sync with the lava cycle (wp_pass reads
 * wp_pal directly; entries 18..25 are the cycled ones) */
static void lava_sync_pack(World *w)
{
    if (wp_loaded && wp_pal && w->work_pal)
        memcpy(wp_pal + 18 * 4, w->work_pal + 18 * 4, 8 * 4);
}

static int load_world(int n)
{
    World *w = &worlds[n];
    char p[512];

    if (w->loaded)
        return 0;
    if (n < 0 || n > 2)
        return -1;
    if (ff4_image_load(w->file, &w->img) != 0) {
        fprintf(stderr, "[world] cannot load %s\n", w->file);
        return -1;
    }
    snprintf(p, sizeof p, "data/world/%s.idx", w->stem);
    w->idx = read_file(p, NULL);
    snprintf(p, sizeof p, "data/world/%s.pal", w->stem);
    w->pal = read_file(p, NULL);
    snprintf(p, sizeof p, "data/world/%s.walk", w->stem);
    w->walk = read_file(p, NULL);
    snprintf(p, sizeof p, "data/world/%s.tiles", w->stem);
    w->tiles = read_file(p, NULL);
    snprintf(p, sizeof p, "data/world/%s.base", w->stem);
    w->base = read_file(p, NULL);
    snprintf(p, sizeof p, "data/world/%s.assign", w->stem);
    w->assign = read_file(p, NULL);
    snprintf(p, sizeof p, "data/world/%s.props", w->stem);
    w->props = read_file(p, NULL);
    snprintf(p, sizeof p, "data/world/%s.lavapal", w->stem);
    w->lavapal = read_file(p, NULL);

    w->cells = (n == 2) ? 64 : 256;
    w->idx_w = w->idx_h = w->cells * 16;

    if (!w->idx || !w->pal) {
        fprintf(stderr, "[world] %s missing .idx/.pal data\n", w->name);
        return -1;
    }
    w->work_pal = (uint8_t *)malloc(64 * 4);
    memcpy(w->work_pal, w->pal, 64 * 4);
    world_patch_palette(w, 0);

    /* the per-world pack (data/world/<name>.ff4world); FF4_NOWORLDPACK
     * forces the compose_view (.idx/.pal) path for the A/B check */
    wp_free();
    wp_loaded = 0;
    if (getenv("FF4_NOWORLDPACK"))
        printf("[world] pack disabled (FF4_NOWORLDPACK), compose_view path\n");
    else if (wp_load(w->stem) != 0)
        printf("[world] no pack for %s, compose_view path\n", w->name);
    lava_sync_pack(w);

    cur = n;
    W = w;
    w->loaded = 1;
    return 0;
}

/* on-foot world passability (CheckPlayerMoveWorld, move.asm): the
 * walk table holds byte1 per cell; bit 1 is walkable on foot.  The
 * recorded V/B cell reports agree (byte1 0x02/0x03 pass, 0x00/0x01
 * blocked).  FF4_NOCLIP bypasses. */
static int world_passable(int cx, int cy)
{
    if (noclip || !W->walk)
        return 1;
    if (cx < 0 || cy < 0 || cx >= W->cells || cy >= W->cells)
        return 0;
    return (W->walk[(size_t)cy * W->cells + cx] & 0x02) ? 1 : 0;
}

/* -------------------------- camera -------------------------------- */

/* camera keeps the actor centred, clamped to the world bounds */
static void update_camera(void)
{
    cam_x = ax - vw / 2.0;
    cam_y = ay - vh / 2.0;
    if (cam_x < 0) cam_x = 0;
    if (cam_y < 0) cam_y = 0;
    if (cam_x > W->idx_w - vw) cam_x = W->idx_w - vw;
    if (cam_y > W->idx_h - vh) cam_y = W->idx_h - vh;
}

/* ------------------------- actor sprite --------------------------- */

/* PlayerSpriteTiles @c0c4 (ROM, byte-verified): frame = facing*2+step,
 * each frame = 4 bytes (tile, attrs).  Attrs bit 6 (0x40) = hflip.
 * Facing from move.asm $1705: 0=up 1=right 2=down 3=left. */
static const uint8_t player_sprite_tiles[8][8] = {
    /* facing 0 = up */
    { 4,0x20, 5,0x20, 6,0x20, 7,0x20 },
    { 4,0x20, 5,0x20, 7,0x60, 6,0x60 },
    /* facing 1 = right (side art hflipped) */
    { 9,0x60, 8,0x60,11,0x60,10,0x60 },
    {13,0x60,12,0x60,15,0x60,14,0x60 },
    /* facing 2 = down */
    { 0,0x20, 1,0x20, 2,0x20, 3,0x20 },
    { 0,0x20, 1,0x20, 3,0x60, 2,0x60 },
    /* facing 3 = left */
    { 8,0x20, 9,0x20,10,0x20,11,0x20 },
    {12,0x20,13,0x20,14,0x20,15,0x20 },
};

/* party leader = mapSpriteGraphics slot 0 (Cecil), palette from
 * map_sprite_slots.bin slot 0 (pal 1).  The sheet is 4bpp SNES
 * planar, expanded at load to 64 index bytes per tile. */
static uint8_t *spr_sheet;          /* tiles*64 palette indices, MSB-left */
static int spr_sheet_len;
static uint8_t spr_rgba[8][4];       /* 8 colors RGBA, MapSpritePal entry */
static uint8_t *spr_slotpal;          /* data/gfx/pal/map_sprite_pal.bin */
static int spr_loaded;

/* facing & animation state ($1705, $7b, $06 in DrawPlayerSub) */
static int facing = 2;              /* down */
static int moving;                  /* $ab */
static unsigned walk_anim;          /* $7b while moving: pose clock */
static int party_frame;             /* $7b */
static int move_phase;              /* $ab bit 0 analogue */

static void sprite_load(int sheet, int pal)
{
    char p[512];
    uint8_t *raw;
    size_t rawlen = 0;
    int nt, t;

    snprintf(p, sizeof p, "data/gfx/gfx/mapSpriteGraphics[%d].bin", sheet);
    raw = read_file(p, &rawlen);
    if (!raw) {
        fprintf(stderr, "[sprite] missing %s\n", p);
        return;
    }
    /* the rip stores these sheets already expanded: one palette index
     * per byte, logical (screen) order, 64 bytes per 8x8 tile - so
     * logical tile T is at T*64 (the old engine's sprite_blit rule) */
    if (rawlen % 64) {
        fprintf(stderr, "[sprite] %s: bad size %lu\n", p,
                (unsigned long)rawlen);
        free(raw);
        return;
    }
    nt = (int)(rawlen / 64);
    free(spr_sheet);
    spr_sheet = raw;                 /* take ownership */
    spr_sheet_len = nt;
    (void)t;

    /* `pal` is a MapSpritePal entry (the CGRAM slot model): 8 BGR555
     * colours from data/gfx/pal/map_sprite_pal.bin - the palette the
     * 488/488 sprite verification was done against */
    free(spr_slotpal);
    spr_slotpal = read_file("data/gfx/pal/map_sprite_pal.bin", NULL);
    if (spr_slotpal && pal >= 0 && pal * 16 + 16 <= 576) {
        int k;

        for (k = 0; k < 8; ++k) {
            unsigned w = (unsigned)spr_slotpal[pal * 16 + k * 2] |
                         ((unsigned)spr_slotpal[pal * 16 + k * 2 + 1] << 8);

            spr_rgba[k][0] = (uint8_t)(((w & 0x1F) << 3) | ((w >> 2) & 7));
            spr_rgba[k][1] = (uint8_t)((((w >> 5) & 0x1F) << 3) |
                                       ((w >> 7) & 7));
            spr_rgba[k][2] = (uint8_t)((((w >> 10) & 0x1F) << 3) |
                                       ((w >> 12) & 7));
            spr_rgba[k][3] = 0xFF;
        }
    } else {
        fprintf(stderr, "[sprite] map_sprite_pal.bin entry %d missing\n", pal);
        return;
    }
    spr_loaded = 1;
}

/* data/map_sprite_slots.bin: 384 maps x 4 slots x (sheet, pal) */
static int sm_slot_sheet[4], sm_slot_pal[4];

static void load_sprite_slots(void)
{
    uint8_t *d = read_file("data/map_sprite_slots.bin", NULL);
    int k;

    if (!d)
        return;
    for (k = 0; k < 4; ++k) {
        sm_slot_sheet[k] = d[0 * 8 + k * 2];
        sm_slot_pal[k]   = d[0 * 8 + k * 2 + 1];
    }
    free(d);
}

/* draw one 8x8 sprite tile at (x, y) scale z, mirroring horizontally
 * if flip.  Color 0 is transparent. */
static void spr_tile(SDL_Renderer *r, int tile, int flip,
                     int x, int y, double z)
{
    const uint8_t *t = spr_sheet + (size_t)tile * 64;
    int px, py;

    if (!spr_loaded || tile < 0 || tile >= spr_sheet_len)
        return;
    for (py = 0; py < 8; ++py)
        for (px = 0; px < 8; ++px) {
            int sx = flip ? 7 - px : px;
            int ci = t[py * 8 + px];

            if (!ci)
                continue;
            SDL_SetRenderDrawColor(r, spr_rgba[ci][0], spr_rgba[ci][1],
                                   spr_rgba[ci][2], 0xFF);
            SDL_RenderFillRect(r, &(SDL_Rect){ x + (int)(sx * z),
                                               y + (int)(py * z),
                                               (int)(z + 0.5),
                                               (int)(z + 0.5) });
        }
}

/* DrawPlayerSub @b284: frame index = facing*2 + step, the four
 * subtiles are laid out 2x2 (top pair = head, bottom pair = feet);
 * $06 = 1 while stepping (the 1px walk bob).  `half` selects the OAM
 * priority halves for the byte2 & 0x08 bridge split (0 = whole,
 * 1 = top pair only, 2 = bottom pair only). */
#define ACTOR_WHOLE 0
#define ACTOR_TOP   1
#define ACTOR_BOTTOM 2

static void draw_actor_half(SDL_Renderer *r, int sx, int sy, double z,
                            int half)
{
    /* ROM rule (field/move.asm @a884 + field/sprite.asm @b20f):
     *   $7b increments ONCE PER MOVING FRAME, and the pose is ($7b >> 3) & 3
     *   - a pose change every 8 moving frames (7.5 Hz), not every 2 px.
     * My earlier per-2px cadence flickered the legs at 30 Hz (the "jerky"
     * report) and bobbed at the same rate.  The 1-px body dip ($06) lasts one
     * 8-frame pose (phase 2). */
    int phase = (walk_anim >> 3) & 3;
    int frame = facing * 2 + ((moving && (phase & 1)) ? 1 : 0);
    int bob = (moving && phase == 2) ? 1 : 0;
    int k;

    if (frame < 0 || frame > 7)
        frame = 0;
    sx -= (int)(bob * z);
    sy -= (int)(bob * z);
    for (k = 0; k < 4; ++k) {
        if (half == ACTOR_TOP && k >= 2)
            continue;
        if (half == ACTOR_BOTTOM && k < 2)
            continue;
        int tile = player_sprite_tiles[frame][k * 2];
        int flip = (player_sprite_tiles[frame][k * 2 + 1] & 0x40) ? 1 : 0;

        spr_tile(r, tile, flip,
                 sx + (int)((k % 2) * 8 * z), sy + (int)((k / 2) * 8 * z), z);
    }
}

static void draw_actor(SDL_Renderer *r, int sx, int sy, double z)
{
    draw_actor_half(r, sx, sy, z, ACTOR_WHOLE);
}

/* ---------------------- the world viewport ------------------------ */

/* compose the viewport from .idx + work_pal (the pre-pack path; the
 * A/B reference for wp_pass).  The .idx file is the composed world
 * ALREADY assign-shifted - its bytes are final palette indices, the
 * same values wp_pass computes as (raw art + assign) % 64 - so a
 * pixel maps directly: ci = idx[px].  Proven against the reference
 * world PNGs by tools/ff4data.py --verify. */
static void compose_view(World *w, int cx, int cy, uint32_t *out,
                          int ou, int ov)
{
    int x, y;

    for (y = 0; y < ov; ++y) {
        int sy = cy + y;

        if (sy < 0 || sy >= w->idx_h) {
            for (x = 0; x < ou; ++x)
                out[(size_t)y * ou + x] = 0xFF000000u;
            continue;
        }
        for (x = 0; x < ou; ++x) {
            int sx = cx + x;
            uint8_t ci;

            if (sx < 0 || sx >= w->idx_w)
                ci = 0;
            else
                ci = w->idx[(size_t)sy * w->idx_w + sx];
            out[(size_t)y * ou + x] =
                0xFF000000u | ((uint32_t)w->work_pal[ci * 4 + 0] << 16) |
                ((uint32_t)w->work_pal[ci * 4 + 1] << 8) |
                w->work_pal[ci * 4 + 2];
        }
    }
}

/* whole-map view (T): the composed PNG scaled to fit the window */
static void draw_whole_map(SDL_Renderer *r)
{
    SDL_Texture *tex;
    double s = (win_w < (double)win_h * W->img.w / W->img.h)
                   ? (double)win_w / W->img.w
                   : (double)win_h / W->img.h;
    int dw = (int)(W->img.w * s), dh = (int)(W->img.h * s);

    tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888,
                            SDL_TEXTUREACCESS_STATIC, W->img.w, W->img.h);
    SDL_UpdateTexture(tex, NULL, W->img.pixels, (size_t)W->img.w * 4);
    SDL_RenderCopy(r, tex, NULL,
                  &(SDL_Rect){ (win_w - dw) / 2, (win_h - dh) / 2, dw, dh });
    SDL_DestroyTexture(tex);
}

/* ------------------- the [wtile] cell reporter --------------------- */
/* V/B tile reporter (data/world/water_tiles.txt).  The batch hook
 * FF4_REPORT_CELL="<world> x,y x,y ..." replays recorded sessions
 * (verify_world_report.py); interactive V reports the cursor cell.  */

/* water band (data/world/water_tiles.txt): the same base tiles in
 * every world - 0x80..0x9f plus foam 0xac/0xad. */
static int world_base_is_water(int bt)
{
    return (bt >= 0x80 && bt <= 0x9F) || bt == 0xAC || bt == 0xAD;
}

/* engine-defined cell fingerprint: FNV-1a over the 16x16 .idx block */
static uint32_t world_cell_fp(World *w, int cx, int cy)
{
    uint32_t h = 2166136261u;
    int y, x;

    for (y = 0; y < 16; ++y) {
        const uint8_t *row = w->idx + (size_t)(cy * 16 + y) * w->idx_w + cx * 16;

        for (x = 0; x < 16; ++x) {
            h ^= row[x];
            h *= 16777619u;
        }
    }
    return h;
}

static int tile_report;      /* V mode on */
static int cur_cx, cur_cy;   /* the report cursor, in cells */

static void report_world_cell(FILE *log, int cx, int cy)
{
    World *w = W;
    int comp = w->tiles[(size_t)cy * w->cells + cx];
    int b[4], nw = 0, k;
    char base_txt[128];
    uint32_t fp;
    int nx[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
    int ny[8] = { -1,-1,-1,  0, 0,  1, 1, 1 };

    for (k = 0; k < 4; ++k) {
        b[k] = w->base[comp * 4 + k];
        if (world_base_is_water(b[k]))
            ++nw;
    }
    fp = world_cell_fp(w, cx, cy);
    snprintf(base_txt, sizeof base_txt,
             "%d(0x%02X%s),%d(0x%02X%s),%d(0x%02X%s),%d(0x%02X%s)",
             b[0], b[0], world_base_is_water(b[0]) ? "W" : "",
             b[1], b[1], world_base_is_water(b[1]) ? "W" : "",
             b[2], b[2], world_base_is_water(b[2]) ? "W" : "",
             b[3], b[3], world_base_is_water(b[3]) ? "W" : "");

    /* one-line echo on stdout (verify_world_report greps this) */
    printf("[wtile] cell=(%d,%d) composed=%d (0x%02X) base=%s water=%d/4\n",
           cx, cy, comp, comp, base_txt, nw);

    /* full block: stdout + FF4_CELLFILE log */
    printf("[wtile] world=%d (%s) at (%d,%d) composed=%d (0x%02X)\n",
           cur, w->name, cx, cy, comp, comp);
    if (log) {
        fprintf(log, "[wtile] world=%d (%s) at (%d,%d) composed=%d (0x%02X)\n",
                cur, w->name, cx, cy, comp, comp);
        fprintf(log, "  base=%s water=%d/4 fp=%08X\n", base_txt, nw, fp);
        fprintf(log, "  neighbours:");
        for (k = 0; k < 8; ++k) {
            int x = cx + nx[k], y = cy + ny[k];

            if (x < 0 || y < 0 || x >= w->cells || y >= w->cells)
                fprintf(log, " -1");
            else
                fprintf(log, " %d", w->tiles[(size_t)y * w->cells + x]);
        }
        fprintf(log, "\n");
        fprintf(log, "  w%d %d %d 0x%02X %d %d %d %d %08X\n",
                cur, cx, cy, comp, b[0], b[1], b[2], b[3], fp);
    }
}

/* FF4_REPORT_CELL batch: "<world> x,y x,y ..." - report every cell,
 * log to FF4_CELLFILE (default ff4_cell.txt), exit.  Returns 1 if the
 * env var was present and the batch ran. */
static int run_report_env(void)
{
    const char *spec = getenv("FF4_REPORT_CELL");
    const char *file = getenv("FF4_CELLFILE");
    char buf[4096], *tok;
    FILE *log;

    if (!spec || !*spec)
        return 0;
    snprintf(buf, sizeof buf, "%s", spec);
    tok = strtok(buf, " \t");
    if (!tok)
        return 0;
    if (load_world(atoi(tok)) != 0) {
        fprintf(stderr, "[wtile] bad world '%s'\n", tok);
        return 1;
    }
    log = fopen(file ? file : "ff4_cell.txt", "w");
    while ((tok = strtok(NULL, " \t,")) != NULL) {
        int cx = atoi(tok);
        int cy;

        tok = strtok(NULL, " \t,");
        if (!tok)
            break;
        cy = atoi(tok);
        if (cx < 0 || cy < 0 || cx >= W->cells || cy >= W->cells) {
            printf("[wtile] cell=(%d,%d) out of range\n", cx, cy);
            continue;
        }
        report_world_cell(log, cx, cy);
    }
    if (log)
        fclose(log);
    printf("[wtile] batch report written to %s\n",
           file ? file : "ff4_cell.txt");
    return 1;
}

/* B key: bulk-report one representative cell per distinct composed
 * tile on the map. */
static void report_distinct_cells(FILE *log)
{
    uint8_t seen[256];
    int x, y;

    memset(seen, 0, sizeof seen);
    for (y = 0; y < W->cells; ++y)
        for (x = 0; x < W->cells; ++x) {
            int comp = W->tiles[(size_t)y * W->cells + x];

            if (seen[comp])
                continue;
            seen[comp] = 1;
            report_world_cell(log, x, y);
        }
}

/* --------------------------- shots -------------------------------- */

static void save_shot(SDL_Renderer *r)
{
    const char *out = getenv("FF4_SHOT");
    SDL_Surface *sf;
    uint32_t *px = NULL;
    int pitch;

    if (!out)
        return;
    sf = SDL_CreateRGBSurfaceWithFormat(0, win_w, win_h, 32,
                                        SDL_PIXELFORMAT_ABGR8888);
    if (!sf)
        return;
    /* ff4_png_write emits the buffer bytes as PNG RGBA, so read back in
     * ABGR8888 - memory order R,G,B,A - or the channels swap */
    SDL_RenderReadPixels(r, NULL, SDL_PIXELFORMAT_ABGR8888, sf->pixels,
                         sf->pitch);
    pitch = sf->pitch;
    if (pitch == win_w * 4)
        ff4_png_write(out, win_w, win_h, (const uint32_t *)sf->pixels);
    else {
        int y;

        px = (uint32_t *)malloc((size_t)win_w * win_h * 4);
        for (y = 0; y < win_h; ++y)
            memcpy(px + (size_t)y * win_w,
                   (uint8_t *)sf->pixels + (size_t)y * pitch, win_w * 4);
        ff4_png_write(out, win_w, win_h, px);
        free(px);
    }
    SDL_FreeSurface(sf);
    printf("[shot] %s (%dx%d)\n", out, win_w, win_h);
}


/* ================================================================== */
/*  SUB-MAPS - recovery stage 2                                        */
/*                                                                    */
/*  Renders from the .ff4map packs (docs/ARCHITECTURE.md): per cell,   */
/*  per sub-sprite j: lo/hi flags give sheet tile sidx, palette group  */
/*  grp, hflip = !(hi & 0x40) (torch-audit convention), vflip =        */
/*  hi & 0x80, front = hi & 0x20 (FF4KSTER rule, validated: front      */
/*  tiles draw above the actor).  Two 512x512 layers per phase:       */
/*  base = BG2 (opaque) + BG1 non-front, front = BG1 front.  Draw      */
/*  order: base -> sprites -> front.  Byte-identical to the reference */
/*  composites by construction (same decode as tools/ff4data.py       */
/*  --verify).                                                        */
/* ================================================================== */

static int in_world = 1;                 /* 0 = on a sub-map */
static int trace;                       /* FF4_TRACE */
static int autowalk = -1;                /* FF4_AUTOWALK: held direction */
/* key state built purely from SDL events: SDL_GetKeyboardState can see
 * the real display server's keys even under the dummy driver, which
 * made headless guard runs drift one or two cells */
static Uint8 held[SDL_NUM_SCANCODES];
static int submap_load(int id, int group);
static void sm_actor_set(int x, int y, int dir);
static const Uint8 dummy_keys_up[512] = { [SDL_SCANCODE_UP] = 1 };
static const Uint8 dummy_keys_right[512] = { [SDL_SCANCODE_RIGHT] = 1 };
static const Uint8 dummy_keys_down[512] = { [SDL_SCANCODE_DOWN] = 1 };
static const Uint8 dummy_keys_left[512] = { [SDL_SCANCODE_LEFT] = 1 };
static int sm_actor_visible(void);
static void sm_draw_sprites(SDL_Renderer *r, int ox, int oy);
static int sm_actor_split;               /* the head pending above the front */
static void draw_dialog(SDL_Renderer *r, int ox, int oy, double z);
static void draw_menu(SDL_Renderer *r, int ox, int oy, double z);
static int sm_actor_zmode(int cx, int cy);
static void sm_actor_blit(SDL_Renderer *r, int ox, int oy, int half);

/* the cell program: per group, per cell, per sub-sprite */
struct sm_prog {
    const uint8_t *src;   /* 64 art bytes (static path) */
    int slot;             /* anim slot 0..15, -1 = static */
    int grp8;             /* palette group * 8 */
    unsigned char hf, vf, front;
};
static struct sm_prog sm_cellp_bg1[2][1024][4];
static struct sm_prog sm_cellp_bg2[2][1024][4];
static int sm_layer_dirty = 1;           /* re-render the layers */
static int sm_cur_phase = -1;

static uint32_t *sm_lay_base;            /* 512*512 ARGB */
static uint32_t *sm_lay_front;
static SDL_Texture *sm_lay_base_tex;
static SDL_Texture *sm_lay_front_tex;

/* TfrBGAnimGfx @cb5f: phase advances every 8 frames, $7a & 0x18 */
static int sm_anim_phase(void)
{
    if (sm_noanim)
        return 0;
    if (sm_phase_env >= 0 && sm_phase_env <= 3)
        return sm_phase_env;
    return (frame_counter >> 3) & 3;
}

/* decode one sub-sprite's flags into the program */
static int sm_prog_decode(struct sm_prog *e, int b, int j)
{
    int lo = pk_flags[b * 2 + j * 0x100];
    int hi = pk_flags[b * 2 + j * 0x100 + 1];
    int sidx = lo + (hi & 3) * 0x100;

    e->grp8 = ((hi >> 2) & 7) * 8;
    e->hf = !(hi & 0x40);                 /* inverted on purpose */
    e->vf = !!(hi & 0x80);
    e->front = !!(hi & 0x20);
    if (sidx >= 0x120 && sidx <= 0x12F) {
        e->slot = sidx - 0x120;
        e->src = NULL;
    } else {
        e->slot = -1;
        e->src = pk_sheet_idx + (size_t)sidx * 64;
    }
    return 1;
}

/* draw one program entry into a 512x512 layer at cell (cx,cy) sub j */
static void sm_draw_sub(uint32_t *dst, int cx, int cy, int j,
                        const struct sm_prog *e, int phase, int opaque)
{
    const uint8_t *t = e->slot >= 0
        ? pk_anim_idx + ((size_t)(phase * 16 + e->slot) * 64)
        : e->src;
    int pl = 0x100 * (pk_pal_line & 0xFF);
    int ox = cx * 16 + (j % 2) * 8;
    int oy = cy * 16 + (j / 2) * 8;
    int x, y;

    for (y = 0; y < 8; ++y) {
        int sy = e->vf ? 7 - y : y;

        for (x = 0; x < 8; ++x) {
            int sx = e->hf ? 7 - x : x;
            int c = t[sy * 8 + sx];
            int co;

            if (!c && !opaque)
                continue;
            co = pl + (e->grp8 + (c & 7)) * 4;
            dst[(size_t)(oy + y) * 512 + ox + x] =
                0xFF000000u |
                ((uint32_t)pk_palettes[co + 0] << 16) |
                ((uint32_t)pk_palettes[co + 1] << 8) |
                pk_palettes[co + 2];
        }
    }
}

/* rebuild the two layers for (group, phase) */
static void sm_render_layers(int group, int phase)
{
    int i, j, cx, cy;

    memset(sm_lay_base, 0, (size_t)512 * 512 * 4);       /* opaque black */
    memset(sm_lay_front, 0, (size_t)512 * 512 * 4);
    for (i = 0; i < 1024; ++i) {
        int b2 = pk_bg2c[group][i];
        int b1 = pk_cells[group][i];

        cx = i % 32;
        cy = i / 32;
        if (b2 < 128)
            for (j = 0; j < 4; ++j)
                sm_draw_sub(sm_lay_base, cx, cy, j,
                            &sm_cellp_bg2[group][i][j], phase, 1);
        if (b1 < 128)
            for (j = 0; j < 4; ++j) {
                const struct sm_prog *e = &sm_cellp_bg1[group][i][j];

                sm_draw_sub(e->front ? sm_lay_front : sm_lay_base,
                            cx, cy, j, e, phase, 0);
            }
    }
    sm_cur_phase = phase;
}

/* content box: non-black bounds of base+front at phase 0, snapped to
 * cells - identical to the guard's content_box(<id>.png) because the
 * layers ARE the composite's pixels */
static void sm_pack_compute_box(void)
{
    int x, y, x0 = -1, y0 = -1, x1 = -1, y1 = -1;
    int phase_save = sm_cur_phase;

    if (sm_cur_phase != 0)
        sm_render_layers(in_world ? 0 : sm_layout_group, 0);
    for (y = 0; y < 512; ++y)
        for (x = 0; x < 512; ++x) {
            uint32_t p = sm_lay_base[(size_t)y * 512 + x] |
                         sm_lay_front[(size_t)y * 512 + x];

            if ((p & 0x00FFFFFFu) == 0)
                continue;
            if (x0 < 0 || x < x0) x0 = x;
            if (y0 < 0 || y < y0) y0 = y;
            if (x > x1) x1 = x;
            if (y > y1) y1 = y;
        }
    if (x0 < 0) {
        sm_box_x0 = sm_box_y0 = 0;
        sm_box_x1 = sm_box_y1 = 512;
    } else {
        sm_box_x0 = x0 & ~15;
        sm_box_y0 = y0 & ~15;
        sm_box_x1 = (x1 | 15) + 1;
        sm_box_y1 = (y1 | 15) + 1;
    }
    if (phase_save != 0)
        sm_render_layers(sm_layout_group, phase_save);
    sm_layer_dirty = 1;
}

static void sm_layer_upload(SDL_Renderer *r)
{
    if (!sm_lay_base_tex) {
        sm_lay_base_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888,
                                            SDL_TEXTUREACCESS_STREAMING,
                                            512, 512);
        /* textures default to SDL_BLENDMODE_NONE: the front layer must
         * blend or its transparent pixels erase the base */
        SDL_SetTextureBlendMode(sm_lay_base_tex, SDL_BLENDMODE_NONE);
    }
    if (!sm_lay_front_tex) {
        sm_lay_front_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888,
                                             SDL_TEXTUREACCESS_STREAMING,
                                             512, 512);
        SDL_SetTextureBlendMode(sm_lay_front_tex, SDL_BLENDMODE_BLEND);
    }
    SDL_UpdateTexture(sm_lay_base_tex, NULL, sm_lay_base, 512 * 4);
    SDL_UpdateTexture(sm_lay_front_tex, NULL, sm_lay_front, 512 * 4);
}

/* ---------------- NPC files (data/submaps/<id>.npc) ---------------- */

static void sm_npc_load(int id)
{
    char p[512];
    FILE *f;
    char line[512];
    int n = 0;

    sm_npc_count = 0;
    snprintf(p, sizeof p, "data/submaps/%d.npc", id);
    if (!ff4_resolve_path(p, p, sizeof p))
        return;
    f = fopen(p, "r");
    if (!f)
        return;
    while (n < SM_NPC_MAX && fgets(line, sizeof line, f)) {
        int fld[9];
        char *tab = strchr(line, '\t');
        int k, got = 0;

        for (k = 0; k < 9; ++k)
            fld[k] = 0;
        { int nf = sscanf(line, "%d %d %d %d %d %d %d %d %d",
                          &fld[0], &fld[1], &fld[2], &fld[3], &fld[4],
                          &fld[5], &fld[6], &fld[7], &fld[8]);

          got = nf;                 /* number of fields parsed (8 or 9) */
          if (got < 8)
              continue; }
        sm_npc[n].x = fld[0];
        sm_npc[n].y = fld[1];
        sm_npc[n].dir = fld[2];
        sm_npc[n].pal = fld[3];          /* ABSOLUTE npcPalettes index */
        sm_npc[n].sheet = fld[4];
        sm_npc[n].gfx_id = got >= 9 ? fld[8] : -1;
        sm_npc[n].random = fld[5];
        sm_npc[n].speed = fld[6];
        sm_npc[n].animated = fld[7];
        sm_npc[n].empty = npc_is_hidden(id, fld[0], fld[1]);
        /* CheckNPCSwitch: gfx_id is the switch byte; $1701 (our trigger
         * group) selects the upper 0x20 switch bytes */
        if (!sm_npc[n].empty && sm_npc[n].gfx_id >= 0) {
            int gi = sm_npc[n].gfx_id;
            int idx = (gi >> 3) + (sm_trig_group ? 0x20 : 0);

            if (!((npc_switches[idx & 0x3F] >> (gi & 7)) & 1))
                sm_npc[n].empty = 1;
        }
        sm_npc[n].built = 0;
        if (tab) {
            char *nl = strchr(tab, '\n');

            if (nl)
                *nl = 0;
            snprintf(sm_npc[n].text, sizeof sm_npc[n].text, "%s", tab + 1);
        } else {
            sm_npc[n].text[0] = 0;
        }
        ++n;
    }
    fclose(f);
    sm_npc_count = n;
}

/* ---------------- cell triggers (data/submaps/<id>.trig[1]) --------- */

static void sm_trig_load(int id)
{
    char p[512];
    FILE *f;
    char line[256];
    int n = 0;

    sm_trig_count = 0;
    snprintf(p, sizeof p, "data/submaps/%d.trig%s", id,
             sm_trig_group ? "1" : "");
    if (!ff4_resolve_path(p, p, sizeof p))
        return;
    f = fopen(p, "r");
    if (!f)
        return;
    while (n < SM_TRIG_MAX && fgets(line, sizeof line, f)) {
        struct { int x, y, map, dx, dy, dir, event; } t;

        if (sscanf(line, "%d %d %d %d %d %d %d",
                   &t.x, &t.y, &t.map, &t.dx, &t.dy, &t.dir, &t.event) != 7)
            continue;
        sm_trig[n].x = t.x;
        sm_trig[n].y = t.y;
        sm_trig[n].map = t.map;
        sm_trig[n].dx = t.dx;
        sm_trig[n].dy = t.dy;
        sm_trig[n].dir = t.dir;
        sm_trig[n].event = t.event;
        ++n;
    }
    fclose(f);
    sm_trig_count = n;
    if (trace)
        printf("[trig] %d triggers on map %d\n", n, id);
}

static int sm_trig_find(int cx, int cy)
{
    int k;

    for (k = 0; k < sm_trig_count; ++k)
        if (sm_trig[k].x == cx && sm_trig[k].y == cy)
            return k;
    return -1;
}

/* ---------------- the warp state machine --------------------------- */

static int warp_frames_cur = -1;          /* >=0 while the curtain runs */
static struct { int map, x, y, dir, event; } tw_pending;
static int trace;

/* apply a warp: to a sub-map or a world, preserving $1701 for map->map */
static void warp_apply(int map, int x, int y, int dir, int event)
{
    if (map >= 251 && map <= 253) {
        int w = map - 251;

        if (trace)
            printf("[warp] event %d -> world %d at (%d,%d) dir %d\n",
                   event, w, x, y, dir);
        if (load_world(w) == 0) {
            ax = x * 16 + 8;
            ay = y * 16 + 8;
            facing = dir & 3;
            in_world = 1;
            sm_trig_group = (w == 1) ? 1 : 0;    /* $1701 from the source */
            update_camera();
        }
        return;
    }
    if (map >= 251) {
        /* 254/255 = spare world slots (event/overlay records): skip */
        if (trace)
            printf("[warp] event %d -> spare slot %d, ignored\n",
                   event, map);
        return;
    }
    if (trace)
        printf("[warp] event %d -> map %d at (%d,%d) dir %d\n",
               event, map, x, y, dir);
    /* $1701 is preserved for map->map warps; a sub-map keeps its group */
    if (submap_load(map, sm_trig_group) == 0) {
        sm_actor_set(x, y, dir);
        update_camera();
    }
}

static void trigger_warp(int map, int x, int y, int dir, int event)
{
    if (map_depth < MAP_STACK_MAX) {
        map_stack[map_depth].is_world = in_world;
        map_stack[map_depth].id = in_world ? cur : sm_map;
        map_stack[map_depth].cx = (int)ax / 16;
        map_stack[map_depth].cy = (int)ay / 16;
        ++map_depth;
    }
    tw_pending.map = map;
    tw_pending.x = x;
    tw_pending.y = y;
    tw_pending.dir = dir;
    tw_pending.event = event;
    /* an event script drives the trigger when one is named: it can show
     * dialogue, move the party, set flags, then warp itself.  The direct
     * warp stays for scripts without one (and as the fallback). */
    if (event != 0 && game_ready && !getenv("FF4_NOEVENTS")) {
        warp_frames_cur = 32;
        event_start(event);
        if (erun_active)
            return;
    }
    warp_frames_cur = 32;                 /* the curtain */
    if (trace)
        printf("[trig] event %d -> %d at (%d,%d) dir %d (curtain)\n",
               event, map, x, y, dir);
}

/* exit tiles: props2 & 0x10 - pop the previous map */
static void exit_tile_fire(int cx, int cy)
{
    if (map_depth <= 0) {
        if (trace)
            printf("[exit] (%d,%d) with an empty stack - ignored\n",
                   cx, cy);
        return;
    }
    --map_depth;
    {
        int m = map_stack[map_depth].id;
        int x = map_stack[map_depth].cx;
        int y = map_stack[map_depth].cy;

        if (map_stack[map_depth].is_world) {
            if (load_world(m) == 0) {
                ax = x * 16 + 8;
                ay = y * 16 + 8;
                in_world = 1;
                sm_trig_group = (m == 1) ? 1 : 0;
                update_camera();
            }
        } else {
            if (submap_load(m, sm_trig_group) == 0) {
                sm_actor_set(x, y, facing);
                update_camera();
            }
        }
        if (trace)
            printf("[exit] (%d,%d) -> back to %s %d at (%d,%d)\n",
                   cx, cy, map_stack[map_depth].is_world ? "world" : "map",
                   m, x, y);
    }
}

/* place the actor at cell (x,y), nudged to the nearest walkable cell
 * (the guards sample walkable cells, but a warp target can be a wall) */
static void sm_actor_set(int x, int y, int dir)
{
    int bx = x, by = y, r;

    if (x >= 0 && y >= 0 && x < 32 && y < 32 && !sm_walk[y * 32 + x] &&
        !noclip) {
        for (r = 1; r <= 3 && !sm_walk[by * 32 + bx]; ++r) {
            int dx, dy;

            for (dy = -r; dy <= r; ++dy)
                for (dx = -r; dx <= r; ++dx) {
                    int nx = x + dx, ny = y + dy;

                    if (nx < 0 || ny < 0 || nx > 31 || ny > 31)
                        continue;
                    if (sm_walk[ny * 32 + nx]) {
                        bx = nx;
                        by = ny;
                        dx = r + 1;
                        dy = r + 1;
                        break;
                    }
                }
        }
    }
    ax = bx * 16 + 8;
    ay = by * 16 + 8;
    facing = dir & 3;
    player_z = sm_props[(by * 32 + bx) * 2] & 3;   /* $d2 from the cell */
    if (trace)
        printf("[actor] cell=(%d,%d) facing %d z=%d\n", bx, by, facing,
               player_z);
    if (bx != x || by != y)
        printf("[actor] spawn cell impassable, moved to (%d,%d)\n", bx, by);
}

/* ---------------- sub-map load ------------------------------------ */

static int submap_load(int id, int group)
{
    char p[512];
    const char *infx;
    int g, i, j;

    if (pk_load(id, group) != 0) {
        fprintf(stderr, "[submap] no pack for map %d\n", id);
        return -1;
    }
    g = (group && pk_has_g1) ? 1 : 0;
    sm_layout_group = g;

    /* art + flags for this tileset */
    snprintf(p, sizeof p, "data/gfx/sheets/sheet%d.idx", pk_sheet_id);
    free(pk_sheet_idx);
    pk_sheet_idx = read_file(p, NULL);
    snprintf(p, sizeof p, "data/gfx/anim/ts%d.idx", pk_ts);
    free(pk_anim_idx);
    pk_anim_idx = read_file(p, NULL);
    snprintf(p, sizeof p, "data/gfx/tileflags/ts%d.bin", pk_ts);
    free(pk_flags);
    pk_flags = read_file(p, NULL);
    free(pk_palettes);
    pk_palettes = read_file("data/gfx/palettes.bin", NULL);
    if (!pk_sheet_idx || !pk_anim_idx || !pk_flags || !pk_palettes) {
        fprintf(stderr, "[submap] map %d: art files missing\n", id);
        return -1;
    }

    /* the cell programs for the selected group: BG1 and BG2 separate */
    for (i = 0; i < 1024; ++i) {
        int b1 = pk_cells[g][i];
        int b2 = pk_bg2c[g][i];

        for (j = 0; j < 4; ++j) {
            if (b1 < 128)
                sm_prog_decode(&sm_cellp_bg1[g][i][j], b1, j);
            if (b2 < 128)
                sm_prog_decode(&sm_cellp_bg2[g][i][j], b2, j);
        }
    }

    infx = sm_layout_infix(id);
    snprintf(p, sizeof p, "data/submaps/%d%s.props", id, infx);
    { uint8_t *d = read_file(p, NULL);

      if (d) { memcpy(sm_props, d, 2048); free(d); }
      else memset(sm_props, 0, sizeof sm_props); }
    snprintf(p, sizeof p, "data/submaps/%d%s.walk", id, infx);
    { uint8_t *d = read_file(p, NULL);

      if (d) { memcpy(sm_walk, d, 1024); free(d); }
      else memset(sm_walk, 0, sizeof sm_walk); }
    snprintf(p, sizeof p, "data/submaps/%d%s.dirs", id, infx);
    { uint8_t *d = read_file(p, NULL);

      if (d) { memcpy(sm_dirs, d, 1024); free(d); }
      else memset(sm_dirs, 0, sizeof sm_dirs); }

    if (!sm_lay_base) {
        sm_lay_base = (uint32_t *)malloc((size_t)512 * 512 * 4);
        sm_lay_front = (uint32_t *)malloc((size_t)512 * 512 * 4);
    }
    sm_render_layers(g, 0);
    { const char *lay = getenv("FF4_SM_LAYER");

      if (lay && sm_lay_base) {
          ff4_png_write(lay, 512, 512, sm_lay_base);
          { char f2[600];

            snprintf(f2, sizeof f2, "%s.front", lay);
            ff4_png_write(f2, 512, 512, sm_lay_front); }
      } }
    /* NB: these debug dumps go through ff4_png_write, which emits the
     * buffer bytes as RGBA - the in-memory layers are ARGB, so the
     * dumps are r/b-swapped.  For pixel-exact dumps swap in python. */
    sm_pack_compute_box();
    sm_trig_load(id);
    sm_npc_load(id);

    if (trace)
        printf("[npc] map %d: %d npcs loaded\n", id, sm_npc_count);
    if (dlg_on) {
        int best = -1, bd = 1 << 30;
        int px0 = (int)ax / 16, py0 = (int)ay / 16;

        for (i = 0; i < sm_npc_count; ++i) {
            int d = (sm_npc[i].x - px0) * (sm_npc[i].x - px0) +
                   (sm_npc[i].y - py0) * (sm_npc[i].y - py0);

            if (d < bd && sm_npc[i].text[0]) {
                bd = d;
                best = i;
            }
        }
        snprintf(dlg_text, sizeof dlg_text, "%s",
                 best >= 0 ? sm_npc[best].text : "........");
    }
    sm_map = id;
    in_world = 0;
    if (trace)
        printf("[submap] map %d group %d: tileset %d sheet %d pal %d, "
               "box (%d,%d)-(%d,%d)\n",
               id, g, pk_ts, pk_sheet_id, pk_pal_line,
               sm_box_x0, sm_box_y0, sm_box_x1, sm_box_y1);
    return 0;
}

/* the direct jump (FF4_WARPTO): entry world from data/world/entryworld.bin
 * (maps whose every warp entry comes from one world; 255 = mixed/none) */
static int warp_to_map(int id)
{
    uint8_t *ew = read_file("data/world/entryworld.bin", NULL);
    int group = 0;
    const char *e;

    if (ew && ew[id] == 1)
        group = 1;                       /* underground-only entry */
    free(ew);
    if ((e = getenv("FF4_LAYOUTG1")) && *e)
        group = atoi(e) ? 1 : 0;         /* forced either way */
    sm_trig_group = group;
    return submap_load(id, group);
}

/* ---------------- sub-map camera ----------------------------------- */

static void update_camera_sm(void)
{
    /* Per-pixel camera.  The old `ax & ~15` quantised the camera to the
     * actor's CELL, so the background jumped a whole 16-px tile while the
     * sprite slid inside it - the "animation happens and the sprite is in
     * the next tile" report.  The SNES scrolls on the pixel (and sub-pixel
     * via $5a/$5c), so the camera follows the pixel position. */
    int axc = (int)ax;
    int ayc = (int)ay;
    int bw = sm_box_x1 - sm_box_x0, bh = sm_box_y1 - sm_box_y0;

    if (bw <= vw) {
        cam_x = sm_box_x0 - (vw - bw) / 2;     /* centred; may be negative */
    } else {
        /* the guard's rule: ax + 8 - (vw/2 - 8) with ax = cell*16 */
        cam_x = axc - (vw / 2 - 8) + 8;
        if (cam_x < sm_box_x0)
            cam_x = sm_box_x0;
        if (cam_x > sm_box_x0 + bw - vw)
            cam_x = sm_box_x0 + bw - vw;
    }
    if (bh <= vh) {
        cam_y = sm_box_y0 - (vh - bh) / 2;
    } else {
        /* ay + 8 - (vh/2 + 7) */
        cam_y = ayc - (vh / 2 + 7) + 8;
        if (cam_y < sm_box_y0)
            cam_y = sm_box_y0;
        if (cam_y > sm_box_y0 + bh - vh)
            cam_y = sm_box_y0 + bh - vh;
    }
}

/* ---------------- sub-map drawing ---------------------------------- */

static void draw_submap_view(SDL_Renderer *r)
{
    int phase = sm_anim_phase();
    int ox = (win_w - (int)(vw * zoom)) / 2;
    int oy = (win_h - (int)(vh * zoom)) / 2;
    int cx = (int)cam_x, cy = (int)cam_y;

    if (phase != sm_cur_phase || sm_layer_dirty) {
        sm_render_layers(sm_layout_group, phase);
        sm_layer_dirty = 0;
        sm_layer_upload(r);
    }
    /* the 256x224 window over the 512x512 layers; a negative camera
     * (small centred rooms) shows black around the room */
    {
        SDL_Rect src = { cx < 0 ? 0 : cx, cy < 0 ? 0 : cy,
                         cx < 0 ? vw + cx : (cx + vw > 512 ? 512 - cx : vw),
                         cy < 0 ? vh + cy : (cy + vh > 512 ? 512 - cy : vh) };
        SDL_Rect dst = { ox + (cx < 0 ? -cx : 0) * (int)zoom,
                         oy + (cy < 0 ? -cy : 0) * (int)zoom,
                         src.w * (int)zoom, src.h * (int)zoom };

        if (!getenv("FF4_NOBASE"))
            SDL_RenderCopy(r, sm_lay_base_tex, &src, &dst);
        /* sprites */
        sm_draw_sprites(r, ox, oy);
        if (!getenv("FF4_NOFRONT"))
            SDL_RenderCopy(r, sm_lay_front_tex, &src, &dst);
        if (sm_actor_split)
            sm_actor_blit(r, ox, oy, ACTOR_TOP);  /* head above the art */
    }
    if (dlg_on)
        draw_dialog(r, ox, oy, zoom);
    if (menu_open)
        draw_menu(r, ox, oy, zoom);
}

/* NPCSpriteTbl @f846 (field_data.asm), pinned by tools/ff4_palette_truth.py:
 * 8 frames x 4 OAM entries (x, y, tile, attr); frames = facing*2+step.
 * NOTE: y offsets 1/9 - the OAM row shift is part of the table. */
static const uint8_t npc_sprite_tbl[8][4][4] = {
    { {0x00, 0x01, 0x04, 0x2C}, {0x00, 0x09, 0x06, 0x2C}, {0x08, 0x01, 0x05, 0x2C}, {0x08, 0x09, 0x07, 0x2C} },
    { {0x00, 0x01, 0x04, 0x2C}, {0x00, 0x09, 0x07, 0x6C}, {0x08, 0x01, 0x05, 0x2C}, {0x08, 0x09, 0x06, 0x6C} },
    { {0x00, 0x01, 0x09, 0x6C}, {0x00, 0x09, 0x0B, 0x6C}, {0x08, 0x01, 0x08, 0x6C}, {0x08, 0x09, 0x0A, 0x6C} },
    { {0x00, 0x00, 0x0D, 0x6C}, {0x00, 0x08, 0x0F, 0x6C}, {0x08, 0x00, 0x0C, 0x6C}, {0x08, 0x08, 0x0E, 0x6C} },
    { {0x00, 0x01, 0x00, 0x2C}, {0x00, 0x09, 0x02, 0x2C}, {0x08, 0x01, 0x01, 0x2C}, {0x08, 0x09, 0x03, 0x2C} },
    { {0x00, 0x01, 0x00, 0x2C}, {0x00, 0x09, 0x03, 0x6C}, {0x08, 0x01, 0x01, 0x2C}, {0x08, 0x09, 0x02, 0x6C} },
    { {0x00, 0x01, 0x08, 0x2C}, {0x00, 0x09, 0x0A, 0x2C}, {0x08, 0x01, 0x09, 0x2C}, {0x08, 0x09, 0x0B, 0x2C} },
    { {0x00, 0x00, 0x0C, 0x2C}, {0x00, 0x08, 0x0E, 0x2C}, {0x08, 0x00, 0x0D, 0x2C}, {0x08, 0x08, 0x0F, 0x2C} },
};
static void npc_draw_one(SDL_Renderer *r, int i, int ox, int oy)
{
    char p[512];
    static int cur_sheet = -1, cur_pal = -1;
    static uint8_t *sh = NULL; static size_t shlen = 0;
    static uint8_t npal[8][4];
    int frame = sm_npc[i].dir * 2 +
                (sm_npc[i].animated && !npc_frozen &&
                 (frame_counter & 0x10) ? 1 : 0);
    int k;

    if (cur_sheet != sm_npc[i].sheet || cur_pal != sm_npc[i].pal) {
        snprintf(p, sizeof p, "data/gfx/gfx/mapSpriteGraphics[%d].bin",
                 sm_npc[i].sheet);
        free(sh);
        sh = read_file(p, &shlen);
        { const uint8_t *sp = read_file("data/gfx/pal/map_sprite_pal.bin",
                                        NULL);
          /* N.B. leaks the buffer per NPC; bounded by the NPC count and
           * only on sheet/palette change - fix with a shared cache later */
          static const uint8_t *cached = NULL;


          if (cached != sp) free(cached), cached = sp;
          if (cached && sm_npc[i].pal * 16 + 16 <= 576) {
              int k;

              for (k = 0; k < 8; ++k) {
                  unsigned w = (unsigned)cached[sm_npc[i].pal * 16 + k * 2] |
                               ((unsigned)cached[sm_npc[i].pal * 16 +
                                               k * 2 + 1] << 8);

                  npal[k][0] = (uint8_t)(((w & 0x1F) << 3) | ((w >> 2) & 7));
                  npal[k][1] = (uint8_t)((((w >> 5) & 0x1F) << 3) |
                                         ((w >> 7) & 7));
                  npal[k][2] = (uint8_t)((((w >> 10) & 0x1F) << 3) |
                                         ((w >> 12) & 7));
              }
          } }
        cur_sheet = sm_npc[i].sheet;
        cur_pal = sm_npc[i].pal;
    }
        if (!sh || shlen < 4 * 64) {
        if (trace)
            printf("[npc] %d sheet %d too short (%lu)\n", i,
                   sm_npc[i].sheet, (unsigned long)shlen);
        return;                 /* a pose needs 4 tiles; the per-entry
                                 * bounds check skips art beyond the sheet */
    }
    /* NPCSpriteTbl (field_data.asm @f846, pinned by tools/
     * ff4_palette_truth.py): 4 OAM entries per frame with per-entry x/y
     * offsets - note y = 1/9, the row shift the guard's reference
     * already includes.  Attr bit 6 = horizontal flip. */

    for (k = 0; k < 4; ++k) {
        int ex = npc_sprite_tbl[frame][k][0];
        int ey = npc_sprite_tbl[frame][k][1];
        int tile = npc_sprite_tbl[frame][k][2];
        int attr = npc_sprite_tbl[frame][k][3];
        const uint8_t *art = sh + (size_t)tile * 64;
        int x, y;

        if ((size_t)tile * 64 + 64 > shlen)
            continue;           /* short sheet: entry beyond the art */


        for (y = 0; y < 8; ++y)
            for (x = 0; x < 8; ++x) {
                int sxx = (attr & 0x40) ? 7 - x : x;
                int ci = art[y * 8 + sxx];

                if (!ci)
                    continue;
                SDL_SetRenderDrawColor(r, npal[ci][0], npal[ci][1],
                                       npal[ci][2], 0xFF);
                SDL_RenderFillRect(r, &(SDL_Rect){
                    ox + (int)((sm_npc[i].x * 16 + ex + x - cam_x) * zoom),
                    oy + (int)((sm_npc[i].y * 16 + ey + y - cam_y) * zoom),
                    (int)(zoom + 0.5), (int)(zoom + 0.5) });
            }
    }
}

/* the actor's z mode on its cell (DrawPlayerSub @b2d6 + the @b284 split),
 * the emulator-verified lane-aware rule:
 *   hide iff (byte2 & 0x04) && !(byte1 & 0x04) && !((byte1 & 3) & lane)
 *   (a bridge cell, byte1 & 0x04, is always visible)
 *   split iff byte2 & 0x08 (top pair high OAM priority, bottom low)
 * returns 0 = hidden, 1 = whole sprite under the front tiles,
 * 2 = split (feet under, head above).  FF4_NOBRIDGESPLIT pins 1. */
static int sm_actor_split = 0;      /* the head is pending above the front */

static int sm_actor_zmode(int cx, int cy)
{
    int b1, b2, split;

    if (cx < 0 || cy < 0 || cx > 31 || cy > 31)
        return 1;
    b1 = sm_props[(cy * 32 + cx) * 2];
    b2 = sm_props[(cy * 32 + cx) * 2 + 1];
    split = (b2 & 0x08) && !getenv("FF4_NOBRIDGESPLIT");
    if (!(b2 & 0x04))
        return split ? 2 : 1;
    if (b1 & 0x04)
        return split ? 2 : 1;        /* a bridge: always visible */
    return ((b1 & 3) & player_z) ? (split ? 2 : 1) : 0;
}

static void sm_actor_blit(SDL_Renderer *r, int ox, int oy, int half)
{
    draw_actor_half(r,
                    ox + (int)(((int)ax - cam_x - 8) * zoom),
                    oy + (int)(((int)ay - cam_y - 8) * zoom), zoom, half);
}

static void sm_draw_sprites(SDL_Renderer *r, int ox, int oy)
{
    int i;
    int zm = sm_actor_zmode((int)ax / 16, (int)ay / 16);

    sm_actor_split = 0;
    for (i = 0; i < sm_npc_count; ++i)
        if (!sm_npc[i].empty)
            npc_draw_one(r, i, ox, oy);
    if (zm == 0)
        return;                     /* hidden (lane-aware hide rule) */
    if (zm == 2) {
        sm_actor_blit(r, ox, oy, ACTOR_BOTTOM);   /* feet under the edge */
        sm_actor_split = 1;
    } else {
        sm_actor_blit(r, ox, oy, ACTOR_WHOLE);
    }
}


/* ================================================================== */
/*  THE PLAYABLE LAYER (the audit's convergence: real renderer +       */
/*  the ff4_core game stack)                                          */
/*                                                                    */
/*  world_view.c has the ROM-verified field rendering, warps, NPCs    */
/*  and the message box.  ff4_core has the verified game state, the   */
/*  asset DB and the menu engine (test_events / test_menu / test_field*/
/*  pass).  This layer joins them: one party, one inventory, one      */
/*  menu, talkable NPCs, and a scripted-input hook so the whole thing */
/*  is testable headless.                                             */
/* ================================================================== */

static void game_init(void)
{
    char p[512];

    snprintf(p, sizeof p, "data/ff4-en-data.json");
    if (!ff4_resolve_path(p, p, sizeof p)) {
        fprintf(stderr, "[game] data/ff4-en-data.json missing - "
                        "menus unavailable\n");
        return;
    }
    /* the FULL loader (items, monsters, dialogue, event scripts...);
     * ff4_db_load_rip only reads the character table - the audit found
     * the playable layer was running with an almost empty DB */
    if (ff4_db_load(&pdb, p) != 0) {
        fprintf(stderr, "[game] asset DB load failed: %s\n", pdb.error);
        return;
    }
    ff4_state_init(&pg);

    /* the prologue party (Baron castle): Cecil and Kain, loaded from the
     * ROM's CharProp table (ff4_party_add only sets the id) */
    {
        static const FF4_CharacterId start[2] = { FF4_CHAR_CECIL_DK,
                                                  FF4_CHAR_KAIN_1 };
        int k;

        for (k = 0; k < 2; ++k) {
            FF4_PartyMember *m;
            const FF4_CharDef *c;

            ff4_party_add(&pg, start[k], (uint8_t)k);
            m = &pg.party[k];
            c = ff4_char(&pdb, start[k]);
            if (!c)
                continue;
            m->job = c->job;
            m->right_handed = c->right_handed;
            m->left_handed = c->left_handed;
            m->level = c->level;
            m->exp = c->exp;
            m->exp_last_level = c->exp_last_level;
            m->max_hp = c->hp;
            m->hp = c->cur_hp;
            m->max_mp = c->mp;
            m->mp = c->cur_mp;
            m->base_str = c->str;
            m->base_agi = c->agi;
            m->base_sta = c->sta;
            m->base_int = c->intel;
            m->base_spr = c->spr;
            m->str = c->str;
            m->agi = c->agi;
            m->sta = c->sta;
            m->int_ = c->intel;
            m->spr = c->spr;
            m->crit_rate = c->crit_pct;
            m->crit_bonus = c->crit_bonus;
            m->speed_mod = c->speed_mod;
            /* starting equipment (CharInitEquip row) + derived stats
             * (attack_power/def/hit - ff4_calc_stats) */
            m->equip[FF4_EQ_RIGHT_HAND] = c->eq_right;
            m->right_qty = c->eq_right_qty;
            m->equip[FF4_EQ_LEFT_HAND] = c->eq_left;
            m->left_qty = c->eq_left_qty;
            m->equip[FF4_EQ_HEAD] = c->eq_head;
            m->equip[FF4_EQ_BODY] = c->eq_body;
            m->equip[FF4_EQ_FINGER] = c->eq_finger;
            ff4_calc_stats(&pdb, m);
        }
    }
    /* FF4_PARTY=3,4: a test/demo party (char ids) */
    { const char *pp = getenv("FF4_PARTY");

      if (pp && *pp) {
          char buf[64];
          char *tok;
          int slot = 0;

          memset(pg.party, 0, sizeof pg.party);
          snprintf(buf, sizeof buf, "%s", pp);
          for (tok = strtok(buf, ","); tok && slot < FF4_PARTY_MAX;
               tok = strtok(NULL, ",")) {
              int id = atoi(tok);
              const FF4_CharDef *c;
              FF4_PartyMember *m;

              if (id <= 0)
                  continue;
              ff4_party_add(&pg, (FF4_CharacterId)id, (uint8_t)slot);
              m = &pg.party[slot];
              c = ff4_char(&pdb, (uint8_t)id);
              if (c) {
                  m->job = c->job;
                  m->level = c->level;
                  m->exp = c->exp;
                  m->exp_last_level = c->exp_last_level;
                  m->max_hp = m->hp = c->hp;
                  m->max_mp = m->mp = c->mp;
                  m->base_str = c->str; m->base_agi = c->agi;
                  m->base_sta = c->sta; m->base_int = c->intel;
                  m->base_spr = c->spr;
                  m->equip[FF4_EQ_RIGHT_HAND] = c->eq_right;
                  m->equip[FF4_EQ_LEFT_HAND] = c->eq_left;
                  m->equip[FF4_EQ_HEAD] = c->eq_head;
                  m->equip[FF4_EQ_BODY] = c->eq_body;
                  m->equip[FF4_EQ_FINGER] = c->eq_finger;
                  ff4_calc_stats(&pdb, m);
              }
              ++slot;
          }
      } }
    /* the class spell lists (SpellListTbl) for everyone present */
    { int k;

      for (k = 0; k < FF4_PARTY_MAX; ++k)
          if (pg.party[k].id != FF4_CHAR_NONE)
              ff4_magic_init_char(&pdb, &pg, k); }
    pg.inventory.gil = 300;            /* the prologue purse ($16A0) */
    ff4_inventory_add(&pg.inventory, 1, 3);   /* a few potions */
    ff4_inventory_add(&pg.inventory, 2, 1);
    memcpy(npc_switches, init_npc_switch, sizeof npc_switches);
    menu_open = 0;
    game_ready = 1;

    /* FF4_DUMP_MONSTERS=path: write the resolved monster table (the
     * ROM-verified stat groups) and exit - the external-reference guard
     * tools/verify_monster_stats.py compares this against the ROM. */
    /* FF4_DUMP_MAGIC=path: per-character spell lists (class table) */
    { const char *dp = getenv("FF4_DUMP_MAGIC");

      if (dp && *dp) {
          FILE *f = fopen(dp, "w");
          int k;

          if (f) {
              fprintf(f, "id,class,level,white,black,summon\n");
              for (k = 0; k < FF4_DB_CHARS; ++k) {
                  const FF4_CharDef *c = &pdb.chars[k];
                  FF4_PartyMember m;
                  int i, li;

                  memset(&m, 0, sizeof m);
                  m.id = c->id;
                  m.job = c->job;
                  m.level = c->level;
                  pg.party[0] = m;
                  ff4_magic_init_char(&pdb, &pg, 0);
                  fprintf(f, "%d,%d,%d,", m.id, (int)m.job, m.level);
                  for (li = 0; li < 3; ++li) {
                      const FF4_SpellSlot *sp = li == 0 ? pg.magic[0].white
                                             : li == 1 ? pg.magic[0].black
                                                       : pg.magic[0].summon;
                      for (i = 0; i < pg.magic[0].count[li]; ++i)
                          fprintf(f, "%s%d", i ? "/" : "", (int)sp[i].id);
                      fprintf(f, "%s", li < 2 ? "," : "\n");
                  }
              }
              fclose(f);
              printf("[dump] magic lists -> %s\n", dp);
          }
          exit(0);
      } }

    /* FF4_DUMP_NPCS=path: per-map NPC visibility (x, y, gfx id, hidden)
     * computed with the ROM's InitNPCSwitch; the guard compares it with
     * an independent ROM decode of NPCProp + CheckNPCSwitch. */
    { const char *dp = getenv("FF4_DUMP_NPCS");

      if (dp && *dp) {
          FILE *f = fopen(dp, "w");
          int m, i;

          if (f) {
              fprintf(f, "map,x,y,gfx,hidden\n");
              for (m = 0; m < 384; ++m) {
                  sm_trig_group = 0;
                  sm_npc_load(m);
                  for (i = 0; i < sm_npc_count; ++i)
                      fprintf(f, "%d,%d,%d,%d,%d\n", m, sm_npc[i].x,
                              sm_npc[i].y, sm_npc[i].gfx_id,
                              sm_npc[i].empty ? 1 : 0);
              }
              fclose(f);
              printf("[dump] npc visibility -> %s\n", dp);
          }
          exit(0);
      } }

    /* FF4_DUMP_LEVELUP=path: walk every character from its starting level
     * to 69 through the REAL level-up path (LevelUpProp growth + the
     * cumulative EXP thresholds) with a deterministic RNG (table[i]=i),
     * dumping each level.  The external guard replicates the ROM tables
     * and the RNG in python and compares every row. */
    { const char *dp = getenv("FF4_DUMP_LEVELUP");

      if (dp && *dp) {
          FILE *f = fopen(dp, "w");
          int k;

          if (f) {
              fprintf(f, "id,level,str,agi,sta,int,spr,hp,mp,exp_next\n");
              for (k = 0; k < FF4_DB_CHARS; ++k) {
                  const FF4_CharDef *c = &pdb.chars[k];
                  FF4_PartyMember m;
                  FF4_Rng rng;
                  uint8_t tab[256];
                  int i;

                  for (i = 0; i < 256; ++i)
                      tab[i] = (uint8_t)i;
                  ff4_rng_init(&rng, tab);
                  ff4_rng_seed(&rng, 0);
                  memset(&m, 0, sizeof m);
                  m.id = c->id;
                  m.job = c->job;
                  m.level = c->level;
                  m.exp = c->exp;
                  m.exp_last_level = c->exp_last_level;
                  m.max_hp = m.hp = c->hp;
                  m.max_mp = m.mp = c->mp;
                  m.base_str = c->str;
                  m.base_agi = c->agi;
                  m.base_sta = c->sta;
                  m.base_int = c->intel;
                  m.base_spr = c->spr;
                  ff4_calc_stats(&pdb, &m);
                  fprintf(f, "%d,%d,%d,%d,%d,%d,%d,%u,%u,%u\n",
                          m.id, m.level, m.base_str, m.base_agi, m.base_sta,
                          m.base_int, m.base_spr, (unsigned)m.max_hp,
                          (unsigned)m.max_mp, (unsigned)m.exp_last_level);
                  while (m.level < 70) {
                      uint32_t delta = ff4_exp_delta(&pdb, &m);
                      uint32_t need;
                      uint8_t gained;

                      if (!delta)
                          break;
                      need = m.exp_last_level + delta;
                      gained = ff4_exp_apply_db(&pdb, &m,
                                                need - m.exp, &rng);
                      if (!gained)
                          break;
                      fprintf(f, "%d,%d,%d,%d,%d,%d,%d,%u,%u,%u\n",
                              m.id, m.level, m.base_str, m.base_agi,
                              m.base_sta, m.base_int, m.base_spr,
                              (unsigned)m.max_hp, (unsigned)m.max_mp,
                              (unsigned)m.exp_last_level);
                  }
              }
              fclose(f);
              printf("[dump] levelup -> %s\n", dp);
          }
          exit(0);
      } }

    /* FF4_DUMP_STATS=path: the character stat pipeline for all ids:
     * starting CharProp + CharInitEquip, ff4_calc_stats called TWICE (it
     * must be idempotent), and the full derived block.  The external
     * guard tools/verify_char_stats.py recomputes it from the ROM's
     * EquipStatTbl and the rip's equipment rows. */
    { const char *dp = getenv("FF4_DUMP_STATS");

      if (dp && *dp) {
          FILE *f = fopen(dp, "w");
          int k;

          if (f) {
              fprintf(f, "id,level,base_str,base_agi,base_sta,base_int,"
                         "base_spr,eq0,eq1,eq2,eq3,eq4,"
                         "str,agi,sta,int,spr,atk,hit,atk_mult,"
                         "def,def_rate,def_mult,mdef,mdef_rate,mdef_mult,"
                         "crit\n");
              /* iterate the DB's 14 character rows (ids 01..09,0B,0E,
               * 12,13,15 - not 1..18; ff4_char searches by id) */
              for (k = 0; k < FF4_DB_CHARS; ++k) {
                  FF4_PartyMember m;
                  const FF4_CharDef *c = &pdb.chars[k];

                  if (!c->id)
                      continue;
                  memset(&m, 0, sizeof m);
                  m.id = c->id;
                  m.job = c->job;
                  m.level = c->level;
                  m.base_str = c->str;
                  m.base_agi = c->agi;
                  m.base_sta = c->sta;
                  m.base_int = c->intel;
                  m.base_spr = c->spr;
                  m.crit_rate = c->crit_pct;
                  m.crit_bonus = c->crit_bonus;
                  m.equip[FF4_EQ_RIGHT_HAND] = c->eq_right;
                  m.equip[FF4_EQ_LEFT_HAND] = c->eq_left;
                  m.equip[FF4_EQ_HEAD] = c->eq_head;
                  m.equip[FF4_EQ_BODY] = c->eq_body;
                  m.equip[FF4_EQ_FINGER] = c->eq_finger;
                  ff4_calc_stats(&pdb, &m);
                  ff4_calc_stats(&pdb, &m);   /* must not change */
                  fprintf(f, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,"
                             "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,"
                             "%d\n",
                          (int)m.id, m.level, m.base_str, m.base_agi,
                          m.base_sta,
                          m.base_int, m.base_spr,
                          m.equip[0], m.equip[1], m.equip[2], m.equip[3],
                          m.equip[4],
                          m.str, m.agi, m.sta, m.int_, m.spr,
                          m.attack_power, m.hit_rate, m.attack_mult,
                          m.def, m.def_rate, m.def_mult,
                          m.mag_def, m.mag_def_rate, m.mag_def_mult,
                          m.crit_rate);
              }
              fclose(f);
              printf("[dump] character stats -> %s\n", dp);
          }
          exit(0);
      } }

    { const char *dp = getenv("FF4_DUMP_MONSTERS");

      if (dp && *dp) {
          FILE *f = fopen(dp, "w");
          int k;

          if (f) {
              fprintf(f, "id,name,level,hp,attack,defense,mdef,"
                         "atk_mult,atk_rate,def_mult,def_rate\n");
              for (k = 0; k < FF4_DB_MONSTERS; ++k) {
                  const FF4_MonsterDef *m = &pdb.monsters[k];

                  fprintf(f, "%d,%s,%d,%u,%d,%d,%d,%d,%d,%d,%d\n",
                          k, m->name, m->level, (unsigned)m->hp,
                          m->attack, m->defense, m->magic_defense,
                          m->atk_def_multi, m->atk_def_percent,
                          m->def_multi, m->def_percent);
              }
              fclose(f);
              printf("[dump] %d monsters -> %s\n", FF4_DB_MONSTERS, dp);
          }
          exit(0);
      } }
    if (getenv("FF4_TRACE"))
        printf("[game] dialog: map0=\"%.40s\" item221=\"%s\"\n",
               pdb.map_dialog[0], ff4_item_name(&pdb, 221));
    printf("[game] party %d+%d, gil %u, items %u\n",
           pg.party[0].id, pg.party[1].id, (unsigned)pg.inventory.gil,
           (unsigned)ff4_inventory_count(&pg.inventory));
}

/* mirror the walking position into the game state (menus/saves read it) */
static void game_sync_position(void)
{
    if (!game_ready)
        return;
    if (in_world) {
        pg.world.map_type = FF4_MAP_OVERWORLD;
        pg.world.world = (FF4_World)cur;
        pg.world.map_id = 0;
    } else {
        pg.world.map_type = FF4_MAP_SUB;
        pg.world.map_id = (uint8_t)sm_map;
    }
    pg.world.x = (uint16_t)((int)ax / 16);
    pg.world.y = (uint16_t)((int)ay / 16);
    pg.world.facing = (FF4_Direction)(facing & 3);
}

/* ---- text pages ---------------------------------------------------- */

/* Character id -> display name.  db->chars covers the 14 CharProp rows; the
 * event text also uses the alternate instances ($0A Tellah-2, $0C Tellah-3,
 * $0D Yang-2, $0F Kain-2, $10 Rosa-2, $11 Rydia-adult, $14 Kain-3) and the
 * event-only Anna ($16, characterNames[13]).  Instances resolve to their
 * base character; Anna is the one literal. */
static const char *sm_char_name(uint8_t id)
{
    static const struct { uint8_t id, base; } alias[] = {
        { 0x0A, 0x04 }, { 0x0C, 0x04 }, { 0x0D, 0x07 }, { 0x0F, 0x02 },
        { 0x10, 0x06 }, { 0x11, 0x03 }, { 0x14, 0x02 },
    };
    const FF4_CharDef *cd;
    size_t i;

    if (id == 0x16)
        return "Anna";                 /* ROM characterNames[13] */
    cd = game_ready ? ff4_char(&pdb, id) : NULL;
    if (cd && cd->name[0])
        return cd->name;
    for (i = 0; i < sizeof alias / sizeof alias[0]; ++i)
        if (alias[i].id == id) {
            cd = game_ready ? ff4_char(&pdb, alias[i].base) : NULL;
            if (cd && cd->name[0])
                return cd->name;
        }
    return NULL;
}

/* clean \\charNN escapes, word-wrap into 26-column lines, 4 per page */
static void dlg_set_text(const char *src)
{
    char clean[1024];
    int m = 0, k, llen = 0, nlines = 0;

    for (k = 0; src[k] && m < (int)sizeof clean - 1; ++k) {
        char ch = src[k];

        if (ch == '\\') {
            /* \charNN = the name of character NN (the ROM's event text
             * uses it constantly: "\char09 was arrested"); other escapes
             * are icons/pauses we cannot draw yet -> '?' */
            if (!strncmp(src + k, "\\char", 5) && isxdigit((unsigned char)src[k + 5]) &&
                isxdigit((unsigned char)src[k + 6])) {
                char hex[3] = { src[k + 5], src[k + 6], 0 };
                const char *nm = game_ready
                    ? sm_char_name((uint8_t)strtol(hex, NULL, 16)) : NULL;

                if (nm) {
                    int j;

                    for (j = 0; nm[j] && m < (int)sizeof clean - 1; ++j)
                        clean[m++] = nm[j];
                    k += 6;
                    continue;
                }
            }
            while (src[k + 1] && isalnum((unsigned char)src[k + 1]))
                ++k;
            clean[m++] = '?';
        } else if (ch == '\n') {
            clean[m++] = ' ';
        } else if ((unsigned char)ch >= 0x20 && (unsigned char)ch < 0x7F) {
            clean[m++] = ch;
        }
    }
    clean[m] = 0;

    dlg_npages = 0;
    dlg_curpage = 0;
    memset(dlg_page, 0, sizeof dlg_page);
    for (k = 0; clean[k] && dlg_npages < 16; ) {
        int wlen = 0;

        while (clean[k + wlen] && clean[k + wlen] != ' ')
            ++wlen;
        if (wlen > FF4_DLG_COLS)
            wlen = FF4_DLG_COLS;
        if (llen && llen + wlen + 1 > FF4_DLG_COLS) {
            dlg_page[dlg_npages][nlines][llen] = 0;
            if (++nlines >= FF4_DLG_LINES) {
                ++dlg_npages;
                nlines = 0;
                if (dlg_npages >= 16)
                    break;
            }
            llen = 0;
        }
        while (wlen-- > 0 && clean[k] && llen < FF4_DLG_COLS)
            dlg_page[dlg_npages][nlines][llen++] = clean[k++];
        if (llen && llen < FF4_DLG_COLS && clean[k] == ' ')
            dlg_page[dlg_npages][nlines][llen++] = clean[k++];
    }
    if (llen)
        dlg_page[dlg_npages][nlines][llen] = 0;
    dlg_npages = dlg_npages + 1;
    if (dlg_npages > 16)
        dlg_npages = 16;
    dlg_page[dlg_npages - 1][FF4_DLG_LINES - 1][FF4_DLG_COLS] = 0;
    msgbox_active = 1;
    dlg_on = 1;
    /* NOTE: never snprintf(dlg_text, ..., dlg_text) - overlapping
     * src/dst is UB and glibc returned an empty string (the event
     * dialogue printed blank).  Callers own dlg_text. */
}

/* ---- talk ---------------------------------------------------------- */

/* the NPC the party leader is facing (then the one on its own cell) */
static int sm_npc_facing(void)
{
    int cx = (int)ax / 16, cy = (int)ay / 16;
    int tx = cx, ty = cy;
    int i;

    switch (facing & 3) {
    case 0: --ty; break;              /* up */
    case 1: ++tx; break;              /* right */
    case 2: ++ty; break;              /* down */
    default: --tx; break;             /* left */
    }
    for (i = 0; i < sm_npc_count; ++i) {
        if (sm_npc[i].empty)
            continue;
        if (sm_npc[i].x == tx && sm_npc[i].y == ty)
            return i;
    }
    for (i = 0; i < sm_npc_count; ++i) {
        if (sm_npc[i].empty)
            continue;
        if (sm_npc[i].x == cx && sm_npc[i].y == cy)
            return i;
    }
    return -1;
}

/* NPCs block the party (the ROM's CheckPlayerMove tests the NPC map;
 * our field movement only checked tiles). */
static int sm_npc_at(int cx, int cy)
{
    int i;

    for (i = 0; i < sm_npc_count; ++i)
        if (!sm_npc[i].empty && sm_npc[i].x == cx && sm_npc[i].y == cy)
            return i;
    return -1;
}

/* the NPC turns to face the party when spoken to (npc.asm's talk
 * reaction; direction = opposite of the player's facing) */
static void sm_npc_face_player(int n)
{
    if (n < 0 || n >= sm_npc_count)
        return;
    sm_npc[n].dir = (facing + 2) & 3;
}

static void talk_try(void)
{
    int n;
    int tx = (int)ax / 16, ty = (int)ay / 16;

    if (in_world || talk_cooldown > 0)
        return;
    /* chests are on wall cells: face one and press Z (the real game's
     * rule - a chest record with map 0xFE on the faced cell) */
    switch (facing & 3) {
    case 0: --ty; break;
    case 1: ++tx; break;
    case 2: ++ty; break;
    default: --tx; break;
    }
    if (tx >= 0 && ty >= 0 && tx < 32 && ty < 32) {
        int k = sm_trig_find(tx, ty);

        if (k >= 0 && sm_trig[k].map == 0xFE) {
            chest_open(tx, ty, sm_trig[k].dx, sm_trig[k].dy);
            talk_cooldown = 10;
            return;
        }
    }
    n = sm_npc_facing();
    if (n < 0 || !sm_npc[n].text[0]) {
        printf("[talk] nobody to talk to\n");
        return;
    }
    printf("[talk] npc %d at (%d,%d): %.60s\n", n, sm_npc[n].x,
           sm_npc[n].y, sm_npc[n].text);
    sm_npc_face_player(n);
    printf("[talk] npc %d now faces %d (player facing %d)\n", n,
           sm_npc[n].dir, facing);
    snprintf(dlg_text, sizeof dlg_text, "%s", sm_npc[n].text);
    dlg_set_text(dlg_text);
    talk_cooldown = 10;
}

/* ---- the menu ------------------------------------------------------ */

static void menu_try_open(void)
{
    if (!game_ready || menu_open)
        return;
    game_sync_position();
    ff4_menu_open(&pdb, &pg, &pmenu, FF4_MENU_MAIN);
    menu_open = 1;
    printf("[menu] open (main)\n");
}

static void menu_feed(FF4_MenuInput in)
{
    FF4_MenuResult r;

    /* pmenu.open is the source of truth: the battle command window uses
     * the same context while menu_open (the field flag) is 0 - guarding
     * on menu_open made the battle d-pad dead. */
    if (!pmenu.open)
        return;
    r = ff4_menu_input(&pdb, &pg, &pmenu, in);
    /* the engine's res.done means "selection taken"; the menu is closed
     * only when the context itself closes (X on Main / the Exit row) */
    if (!pmenu.open) {
        menu_open = 0;
        printf("[menu] closed\n");
    } else {
        printf("[menu] screen %d cursor %d\n", (int)pmenu.screen,
               pmenu.list.cursor);
    }
    if (erun_wait_menu && !menu_open) {
        erun_wait_menu = 0;
        ff4_event_ack(&erun);
    }
}

/* ---- save / load (a modern amenity; the format is ours, versioned) -- */
/* "FF4S" + u8 version, then the playable slice of FF4_GameState:
 * world position, gold, party (id/level/hp/mp/exp), inventory.  The map
 * is reloaded on load, so a save resumes in the same room. */

#define FF4_SAVE_MAGIC "FF4S"
#define FF4_SAVE_VER   2   /* v2: story switches, base stats, spells */

static const char *save_path(void)
{
    static char p[512];
    const char *e = getenv("FF4_SAVE");

    if (e && *e)
        return e;
    if (!ff4_resolve_path("data", p, sizeof p))
        return "ff4save.dat";
    /* the repo root: put the save next to data/ */
    {
        size_t n = strlen(p);

        if (n > 5) {
            p[n - 5] = 0;              /* strip "/data" */
            snprintf(p + strlen(p), sizeof p - strlen(p), "/ff4save.dat");
        }
    }
    return p;
}

static int game_save(void)
{
    FILE *f;
    const char *path = save_path();
    uint8_t buf[8];
    int i;

    if (!game_ready)
        return -1;
    game_sync_position();
    f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "[save] cannot write %s\n", path);
        return -1;
    }
    memcpy(buf, FF4_SAVE_MAGIC, 4);
    buf[4] = FF4_SAVE_VER;
    buf[5] = (uint8_t)pg.world.map_type;
    buf[6] = (uint8_t)pg.world.world;
    buf[7] = pg.world.map_id;
    fwrite(buf, 1, 8, f);
    fwrite(&pg.world.x, 2, 1, f);
    fwrite(&pg.world.y, 2, 1, f);
    fwrite(&pg.world.facing, 1, 1, f);
    fwrite(&pg.inventory.gil, 2, 1, f);
    for (i = 0; i < FF4_PARTY_MAX; ++i) {
        const FF4_PartyMember *m = &pg.party[i];
        uint8_t rec[29];
        uint32_t e;
        int k;

        memset(rec, 0, sizeof rec);
        rec[0] = m->id; rec[1] = m->level;
        rec[2] = (uint8_t)(m->hp & 0xFF); rec[3] = (uint8_t)(m->hp >> 8);
        rec[4] = (uint8_t)(m->max_hp & 0xFF); rec[5] = (uint8_t)(m->max_hp >> 8);
        rec[6] = (uint8_t)(m->mp & 0xFF); rec[7] = (uint8_t)(m->mp >> 8);
        rec[8] = (uint8_t)(m->max_mp & 0xFF); rec[9] = (uint8_t)(m->max_mp >> 8);
        rec[10] = m->base_str; rec[11] = m->base_agi; rec[12] = m->base_sta;
        rec[13] = m->base_int; rec[14] = m->base_spr;
        for (k = 0; k < FF4_EQ_SLOTS; ++k)
            rec[15 + k] = m->equip[k];
        e = m->exp;
        rec[20] = (uint8_t)(e & 0xFF); rec[21] = (uint8_t)(e >> 8);
        rec[22] = (uint8_t)(e >> 16); rec[23] = (uint8_t)(e >> 24);
        e = m->exp_last_level;
        rec[24] = (uint8_t)(e & 0xFF); rec[25] = (uint8_t)(e >> 8);
        rec[26] = (uint8_t)(e >> 16); rec[27] = (uint8_t)(e >> 24);
        rec[28] = m->right_qty;
        fwrite(rec, 1, sizeof rec, f);
        /* magic lists: 3 kinds x (count + 24 ids) */
        for (k = 0; k < 3; ++k) {
            const FF4_SpellSlot *sp = k == 0 ? m ? pg.magic[i].white
                                               : NULL
                                        : k == 1 ? pg.magic[i].black
                                                 : pg.magic[i].summon;
            uint8_t cnt = pg.magic[i].count[k];
            uint8_t ids[FF4_SPELLS_PER_LIST];

            memset(ids, 0, sizeof ids);
            for (int j = 0; j < cnt && j < FF4_SPELLS_PER_LIST; ++j)
                ids[j] = (uint8_t)sp[j].id;
            fwrite(&cnt, 1, 1, f);
            fwrite(ids, 1, sizeof ids, f);
        }
    }
    fwrite(&pg.inventory.count, 1, 1, f);
    fwrite(pg.inventory.slots, sizeof pg.inventory.slots[0],
           FF4_INVENTORY_SLOTS, f);
    /* story state: event switches, treasure flags, NPC visibility */
    fwrite(pg.world.event_switches, 1, sizeof pg.world.event_switches, f);
    fwrite(pg.world.treasure_switches, 1, sizeof pg.world.treasure_switches, f);
    fwrite(pg.world.npc_switches, 1, sizeof pg.world.npc_switches, f);
    fclose(f);
    { unsigned h = 2166136261u; size_t k;

      for (k = 0; k < sizeof pg.world.event_switches; ++k) {
          h ^= pg.world.event_switches[k]; h *= 16777619u; }
      for (k = 0; k < sizeof pg.world.npc_switches; ++k) {
          h ^= pg.world.npc_switches[k]; h *= 16777619u; }
      for (i = 0; i < FF4_PARTY_MAX; ++i)
          for (int j = 0; j < 3; ++j) {
              h ^= pg.magic[i].count[j]; h *= 16777619u;
          }
      printf("[save] wrote %s (map %d at %d,%d) state %08x\n", path,
             (int)pg.world.map_id, (int)pg.world.x, (int)pg.world.y, h); }
    return 0;
}

static int game_load(void)
{
    FILE *f;
    const char *path = save_path();
    uint8_t buf[8];
    uint16_t x, y, gil;
    uint8_t facing, cnt;
    int i;

    f = fopen(path, "rb");
    if (!f)
        return -1;
    if (fread(buf, 1, 8, f) != 8 || memcmp(buf, FF4_SAVE_MAGIC, 4) != 0 ||
        buf[4] != FF4_SAVE_VER) {
        fclose(f);
        fprintf(stderr, "[load] %s: bad header\n", path);
        return -1;
    }
    fread(&x, 2, 1, f);
    fread(&y, 2, 1, f);
    fread(&facing, 1, 1, f);
    fread(&gil, 2, 1, f);
    pg.world.map_type = (FF4_MapType)buf[5];
    pg.world.world = (FF4_World)buf[6];
    pg.world.map_id = buf[7];
    pg.world.x = x;
    pg.world.y = y;
    pg.world.facing = (FF4_Direction)(facing & 3);
    pg.inventory.gil = gil;
    for (i = 0; i < FF4_PARTY_MAX; ++i) {
        uint8_t rec[29];
        FF4_PartyMember *m = &pg.party[i];
        int k;

        if (fread(rec, 1, sizeof rec, f) != sizeof rec)
            break;
        m->id = rec[0];
        m->level = rec[1];
        m->hp = (uint16_t)(rec[2] | (rec[3] << 8));
        m->max_hp = (uint16_t)(rec[4] | (rec[5] << 8));
        m->mp = (uint16_t)(rec[6] | (rec[7] << 8));
        m->max_mp = (uint16_t)(rec[8] | (rec[9] << 8));
        m->base_str = rec[10]; m->base_agi = rec[11];
        m->base_sta = rec[12]; m->base_int = rec[13];
        m->base_spr = rec[14];
        for (k = 0; k < FF4_EQ_SLOTS; ++k)
            m->equip[k] = rec[15 + k];
        m->exp = (uint32_t)rec[20] | ((uint32_t)rec[21] << 8) |
                 ((uint32_t)rec[22] << 16) | ((uint32_t)rec[23] << 24);
        m->exp_last_level = (uint32_t)rec[24] | ((uint32_t)rec[25] << 8) |
                            ((uint32_t)rec[26] << 16) |
                            ((uint32_t)rec[27] << 24);
        m->right_qty = rec[28];
        if (m->id)
            ff4_calc_stats(&pdb, m);
        memset(&pg.magic[i], 0, sizeof pg.magic[i]);
        for (k = 0; k < 3; ++k) {
            uint8_t ids[FF4_SPELLS_PER_LIST];
            uint8_t mc = 0;

            if (fread(&mc, 1, 1, f) != 1)
                break;
            if (fread(ids, 1, sizeof ids, f) != sizeof ids)
                break;
            pg.magic[i].count[k] = mc > FF4_SPELLS_PER_LIST
                                       ? FF4_SPELLS_PER_LIST : mc;
            for (int j = 0; j < pg.magic[i].count[k]; ++j) {
                FF4_SpellSlot *sp = k == 0 ? pg.magic[i].white
                                    : k == 1 ? pg.magic[i].black
                                             : pg.magic[i].summon;

                sp[j].id = (FF4_SpellId)ids[j];
            }
        }
    }
    if (fread(&cnt, 1, 1, f) == 1) {
        pg.inventory.count = cnt;
        fread(pg.inventory.slots, sizeof pg.inventory.slots[0],
              FF4_INVENTORY_SLOTS, f);
    }
    fread(pg.world.event_switches, 1, sizeof pg.world.event_switches, f);
    fread(pg.world.treasure_switches, 1, sizeof pg.world.treasure_switches, f);
    if (fread(pg.world.npc_switches, 1, sizeof pg.world.npc_switches, f) ==
        sizeof pg.world.npc_switches)
        memcpy(npc_switches, pg.world.npc_switches, sizeof npc_switches);
    fclose(f);

    /* resume in the saved place */
    if (buf[5] == FF4_MAP_SUB && submap_load(buf[7], 0) == 0) {
        ax = x * 16 + 8;
        ay = y * 16 + 8;
        facing = facing & 3;
        update_camera_sm();
    } else if (buf[5] == FF4_MAP_OVERWORLD && load_world(buf[6]) == 0) {
        ax = x * 16 + 8;
        ay = y * 16 + 8;
        facing = facing & 3;
        update_camera();
    }
    { unsigned h = 2166136261u; size_t k;

      for (k = 0; k < sizeof pg.world.event_switches; ++k) {
          h ^= pg.world.event_switches[k]; h *= 16777619u; }
      for (k = 0; k < sizeof pg.world.npc_switches; ++k) {
          h ^= pg.world.npc_switches[k]; h *= 16777619u; }
      for (i = 0; i < FF4_PARTY_MAX; ++i)
          for (int j = 0; j < 3; ++j) {
              h ^= pg.magic[i].count[j]; h *= 16777619u;
          }
      printf("[load] %s: map %d at %d,%d, gil %u state %08x\n", path,
             (int)pg.world.map_id, (int)pg.world.x, (int)pg.world.y,
             (unsigned)pg.inventory.gil, h); }
    return 0;
}

/* ---- scripted input (tests/demo) ---------------------------------- */

static void keys_script_parse(const char *spec)
{
    const char *c = spec;

    while (*c && keys_script_n < KEYS_SCRIPT_MAX) {
        keys_script[keys_script_n].at = (int)strtol(c, (char **)&c, 10);
        if (*c != ':')
            break;
        ++c;
        keys_script[keys_script_n].code = (int)strtol(c, (char **)&c, 10);
        if (*c != ':')
            break;
        ++c;
        keys_script[keys_script_n].len = (int)strtol(c, (char **)&c, 10);
        ++keys_script_n;
        while (*c == ',' || *c == ' ')
            ++c;
    }
}

/* Inject the script as real SDL key events at their start/end frames:
 * the whole input path (actions, menu, dialog, held state) is the same
 * as a human's, so a scripted run exercises the real code. */
static void keys_script_pump(void)
{
    int i;

    for (i = 0; i < keys_script_n; ++i) {
        SDL_Event ev;

        if ((int)frame_counter != keys_script[i].at &&
            (int)frame_counter != keys_script[i].at + keys_script[i].len)
            continue;
        if (keys_script[i].code < 0 || keys_script[i].code >= SDL_NUM_SCANCODES)
            continue;
        SDL_zero(ev);
        ev.type = ((int)frame_counter == keys_script[i].at)
                      ? SDL_KEYDOWN : SDL_KEYUP;
        ev.key.type = ev.type;
        ev.key.keysym.scancode = (SDL_Scancode)keys_script[i].code;
        ev.key.keysym.sym = SDL_GetKeyFromScancode(
            (SDL_Scancode)keys_script[i].code);
        ev.key.state = (ev.type == SDL_KEYDOWN) ? SDL_PRESSED : SDL_RELEASED;
        SDL_PushEvent(&ev);
    }
}

static void keys_script_apply(Uint8 *keys)
{
    int i;

    for (i = 0; i < keys_script_n; ++i)
        if ((int)frame_counter >= keys_script[i].at &&
            (int)frame_counter < keys_script[i].at + keys_script[i].len &&
            keys_script[i].code >= 0 && keys_script[i].code < SDL_NUM_SCANCODES)
            keys[keys_script[i].code] = 1;
}

/* ---- chests (trigger records with map == 0xFE) -------------------- */
/* Record: x, y, 0xFE, xDest, yDest.  xDest bit 0x80 = "gives item"
 * (item id = yDest); otherwise it is a gil amount (trigger.asm @999b).
 * Opened chests are remembered per cell so they do not repeat. */
static uint8_t chest_opened[1024 / 8];

static int chest_is_open(int cx, int cy)
{
    int bit = cy * 32 + cx;

    return (chest_opened[bit >> 3] >> (bit & 7)) & 1;
}

static void chest_mark_open(int cx, int cy)
{
    int bit = cy * 32 + cx;

    chest_opened[bit >> 3] |= (uint8_t)(1u << (bit & 7));
}

static void chest_open(int cx, int cy, int xdest, int ydest)
{
    char msg[96];

    if (chest_is_open(cx, cy))
        return;
    chest_mark_open(cx, cy);
    if (game_ready && (xdest & 0x80)) {
        int item = ydest & 0xFF;

        ff4_inventory_add(&pg.inventory, (FF4_ItemId)item, 1);
        snprintf(msg, sizeof msg, "Obtained the %s!",
                 ff4_item_name(&pdb, (uint8_t)item));
        printf("[chest] map cell (%d,%d): item %d (%s)\n", cx, cy, item,
               ff4_item_name(&pdb, (uint8_t)item));
    } else {
        unsigned gil = (unsigned)(xdest & 0x7F) * 10u;

        if (game_ready)
            pg.inventory.gil = (uint16_t)(pg.inventory.gil + gil);
        snprintf(msg, sizeof msg, "Obtained %u gil!", gil);
        printf("[chest] map cell (%d,%d): %u gil\n", cx, cy, gil);
    }
    dlg_set_text(msg);
}

/* ---- event scripts on the field ---------------------------------- */
/* A tile trigger names an event id; the script lives in the asset DB as
 * eventScript[<id>] and runs on the verified interpreter.  Actions the
 * renderer cannot show yet (battle, shop, cinema) are logged and
 * acknowledged so the script continues - the same policy the framework
 * demo used.  Dialogue blocks on the message box; closing it acks. */

static void event_start(int id)
{
    char key[32];
    const FF4_Blob *b;

    if (!game_ready) {
        printf("[event] %d skipped (no asset db)\n", id);
        return;
    }
    snprintf(key, sizeof key, "eventScript[%d]", id);
    b = ff4_db_blob(&pdb, key);
    if (!b || !b->len) {
        printf("[event] %d: no script data\n", id);
        return;
    }
    ff4_event_run_begin(&erun, &pg, &pdb, b->data, b->len);
    erun_active = 1;
    erun_wait_dialog = 0;
    printf("[event] %d start (%zu bytes)\n", id, (size_t)b->len);
}

static void event_pump(void)
{
    int steps;

    if (!erun_active)
        return;
    if (erun_wait_dialog)
        return;
    for (steps = 0; steps < 200 && erun_active; ++steps) {
        FF4_EventAction a = ff4_event_step(&erun);

        if (erun.state == FF4_EVENT_DONE) {
            erun_active = 0;
            printf("[event] done\n");
            break;
        }
        if (a.kind == FF4_EVT_ACT_NONE)
            break;
        switch (a.kind) {
        case FF4_EVT_ACT_DIALOGUE:
            game_sync_position();
            snprintf(dlg_text, sizeof dlg_text, "%s", a.text ? a.text : "");
            dlg_set_text(dlg_text);
            erun_wait_dialog = 1;
            printf("[event] dialogue(kind %d param %d): \"%.60s\"\n",
                   (int)a.kind, a.param, a.text ? a.text : "(null)");
            return;
        case FF4_EVT_ACT_MOVE: {
            /* move the party leader (obj 0) on the field grid */
            int cx = (int)ax / 16, cy = (int)ay / 16;

            if (a.obj == 0) {
                if (a.act >= 0 && a.act < 4)
                    facing = a.act;
                else {
                    int nx = cx, ny = cy;
                    switch (facing & 3) {
                    case 0: --ny; break;
                    case 1: ++nx; break;
                    case 2: ++ny; break;
                    default: --nx; break;
                    }
                    if (noclip || (nx >= 0 && ny >= 0 && nx < 32 && ny < 32 &&
                                   sm_walk[ny * 32 + nx])) {
                        ax = nx * 16 + 8;
                        ay = ny * 16 + 8;
                        update_camera_sm();
                    }
                }
            }
            break;
        }
        case FF4_EVT_ACT_BATTLE:
            /* scripted battle: start it and block the event until the
             * battle resolves (the intro's guards, boss fights, ...) */
            printf("[event] battle %d\n", a.param);
            battle_begin(a.param);
            if (battle_active) {
                erun_wait_battle = 1;
                return;
            }
            ++erun_skipped;
            ff4_event_ack(&erun);
            break;
        case FF4_EVT_ACT_SCREEN:
            /* the event's MAP action sets g.world to the new place: apply
             * it like a warp (this is how the intro moves the party) */
            if (a.param == (int)FF4_EVT_MAP) {
                printf("[event] map -> %d at (%d,%d)\n",
                       (int)pg.world.map_id, (int)pg.world.x,
                       (int)pg.world.y);
                warp_apply((int)pg.world.map_id, (int)pg.world.x,
                           (int)pg.world.y, (int)pg.world.facing, 0);
            } else {
                printf("[event] action %d param %d (renderer pending)\n",
                       (int)a.kind, a.param);
            }
            ++erun_skipped;
            ff4_event_ack(&erun);
            break;
        case FF4_EVT_ACT_SHOP:
            menu_open = 1;
            pmenu.value = a.param;
            pmenu.shop_mode = 0;
            ff4_menu_open(&pdb, &pg, &pmenu, FF4_MENU_SHOP);
            erun_wait_menu = 1;
            printf("[event] shop %d\n", a.param);
            return;
        case FF4_EVT_ACT_INN: {
            int i;

            /* the inn: charge and fully restore the party */
            printf("[event] inn %d gil\n", a.param);
            if (pg.inventory.gil >= a.param) {
                pg.inventory.gil = (uint16_t)(pg.inventory.gil - a.param);
                for (i = 0; i < FF4_PARTY_MAX; ++i)
                    if (pg.party[i].id != FF4_CHAR_NONE) {
                        pg.party[i].hp = pg.party[i].max_hp;
                        pg.party[i].mp = pg.party[i].max_mp;
                        pg.party[i].status[0] = 0;
                        pg.party[i].status[1] = 0;
                        pg.party[i].status[2] = 0;
                        pg.party[i].status[3] = 0;
                    }
            }
            ++erun_skipped;
            ff4_event_ack(&erun);
            break;
        }
        case FF4_EVT_ACT_CINEMATIC:
        case FF4_EVT_ACT_NAMINGWAY:
        case FF4_EVT_ACT_BIG_CHOCOBO:
            printf("[event] action %d param %d (renderer pending)\n",
                   (int)a.kind, a.param);
            ++erun_skipped;
            ff4_event_ack(&erun);
            break;
        case FF4_EVT_ACT_SONG:
        case FF4_EVT_ACT_SFX:
            printf("[event] sound %d\n", a.param);
            break;
        default:
            break;
        }
        if (erun.state == FF4_EVENT_BLOCKED)
            break;
    }
}

/* when the message box closes, release a dialogue-blocked event */
static void event_dialog_closed(void)
{
    if (erun_wait_dialog) {
        erun_wait_dialog = 0;
        ff4_event_ack(&erun);
    }
}

/* ------------------- message box (FF4_DIALOG) ---------------------- */
/* The box + glyphs are the WindowGfx bank (data/gfx/window, generated
 * from ROM 0x57000/0x687D0): 256 2bpp tiles, 16-colour BGR555
 * palette.  Geometry is locked in include/ff4/core/ff4_dialog_layout.h
 * (measured on a real snes9x frame - do not change).  The decoded text
 * byte IS the tile number (DecodeDlgText @b21f), so glyph tile ==
 * ff4_ascii_to_code[ch].  Top-left, on top, SNES 256x224 space only. */
static uint8_t *dlg_gfx, *dlg_pal;

static void dlg_load(void)
{
    if (dlg_gfx)
        return;
    dlg_gfx = read_file("data/gfx/window/window_gfx.bin", NULL);
    dlg_pal = read_file("data/gfx/window/window_pal.bin", NULL);
}

static void dlg_tile(SDL_Renderer *r, int tile, int x, int y,
                     int ox, int oy, double z)
{
    const uint8_t *g;
    int py, px;

    if (!dlg_gfx || !dlg_pal || tile < 0 || tile > 255)
        return;
    g = dlg_gfx + (size_t)tile * 16;
    for (py = 0; py < 8; ++py) {
        unsigned p0 = g[py * 2], p1 = g[py * 2 + 1];

        for (px = 0; px < 8; ++px) {
            int ci = (int)(((p0 >> (7 - px)) & 1) |
                           (((p1 >> (7 - px)) & 1) << 1));
            unsigned w, rr, gg, bb;

            if (!ci)
                continue;
            w = (unsigned)dlg_pal[ci * 2] | ((unsigned)dlg_pal[ci * 2 + 1] << 8);
            rr = ((w & 0x1F) << 3) | ((w >> 2) & 7);
            gg = (((w >> 5) & 0x1F) << 3) | ((w >> 7) & 7);
            bb = (((w >> 10) & 0x1F) << 3) | ((w >> 12) & 7);
            SDL_SetRenderDrawColor(r, rr, gg, bb, 0xFF);
            SDL_RenderFillRect(r, &(SDL_Rect){
                ox + (int)((x + px) * z), oy + (int)((y + py) * z),
                (int)(z + 0.5), (int)(z + 0.5) });
        }
    }
}

static void draw_dialog(SDL_Renderer *r, int ox, int oy, double z)
{
    int row, col;

    if (!dlg_on || !dlg_gfx)
        return;
    /* the box: top / body / bottom strips (TfrDlgWindow @b75f) */
    dlg_tile(r, FF4_DLG_TILE_TL, FF4_DLG_X, FF4_DLG_TOP_Y, ox, oy, z);
    for (col = 1; col < FF4_DLG_W / 8 - 1; ++col)
        dlg_tile(r, FF4_DLG_TILE_TOP, FF4_DLG_X + col * 8,
                 FF4_DLG_TOP_Y, ox, oy, z);
    dlg_tile(r, FF4_DLG_TILE_TR, FF4_DLG_X + (FF4_DLG_W / 8 - 1) * 8,
             FF4_DLG_TOP_Y, ox, oy, z);
    for (row = 1; row <= FF4_DLG_BODY_ROWS; ++row) {
        dlg_tile(r, FF4_DLG_TILE_L, FF4_DLG_X,
                 FF4_DLG_TOP_Y + row * 8, ox, oy, z);
        for (col = 1; col < FF4_DLG_W / 8 - 1; ++col)
            dlg_tile(r, FF4_DLG_TILE_BODY, FF4_DLG_X + col * 8,
                     FF4_DLG_TOP_Y + row * 8, ox, oy, z);
        dlg_tile(r, FF4_DLG_TILE_R, FF4_DLG_X + (FF4_DLG_W / 8 - 1) * 8,
                 FF4_DLG_TOP_Y + row * 8, ox, oy, z);
    }
    dlg_tile(r, FF4_DLG_TILE_BL, FF4_DLG_X,
             FF4_DLG_TOP_Y + (FF4_DLG_ROWS - 1) * 8, ox, oy, z);
    for (col = 1; col < FF4_DLG_W / 8 - 1; ++col)
        dlg_tile(r, FF4_DLG_TILE_BOT, FF4_DLG_X + col * 8,
                 FF4_DLG_TOP_Y + (FF4_DLG_ROWS - 1) * 8, ox, oy, z);
    dlg_tile(r, FF4_DLG_TILE_BR, FF4_DLG_X + (FF4_DLG_W / 8 - 1) * 8,
             FF4_DLG_TOP_Y + (FF4_DLG_ROWS - 1) * 8, ox, oy, z);

    /* the text: the current page's lines (word-wrapped into 26-column
     * rows by dlg_set_text; glyph tile == ff4_ascii_to_code[ch]) */
    {
        int line, col;

        for (line = 0; line < FF4_DLG_LINES; ++line) {
            const char *t = dlg_page[dlg_curpage][line];

            for (col = 0; t[col] && col < FF4_DLG_COLS; ++col) {
                int code;

                if ((unsigned char)t[col] < 0x20 ||
                    (unsigned char)t[col] >= 0x7F)
                    continue;
                code = ff4_ascii_to_code[(int)t[col] - 0x20];
                if (code == 0xFF)
                    continue;
                dlg_tile(r, code, FF4_DLG_TEXT_X + col * 8,
                         FF4_DLG_TEXT_Y0 + line * FF4_DLG_TEXT_PITCH,
                         ox, oy, z);
            }
        }
        if (dlg_npages > 1) {
            char mark[8];
            int ml = snprintf(mark, sizeof mark, "%d/%d",
                              dlg_curpage + 1, dlg_npages);

            for (col = 0; col < ml; ++col)
                dlg_tile(r, ff4_ascii_to_code[(int)mark[col] - 0x20],
                         FF4_DLG_X + FF4_DLG_W - 8 * ml - 8 + col * 8,
                         FF4_DLG_TOP_Y + FF4_DLG_ROWS * 8 - 16, ox, oy, z);
        }
    }
}


/* draw a string with the window font at (x,y) in the dialog's pixel space */
static void dlg_text_out(SDL_Renderer *r, int x, int y, const char *t,
                         int ox, int oy, double z)
{
    int col;

    for (col = 0; t[col]; ++col) {
        int code;

        if ((unsigned char)t[col] < 0x20 || (unsigned char)t[col] >= 0x7F)
            continue;
        code = ff4_ascii_to_code[(int)t[col] - 0x20];
        if (code == 0xFF)
            continue;
        dlg_tile(r, code, x + col * 8, y, ox, oy, z);
    }
}

/* The menu: an FF4-style window in the top-left, drawn with the same
 * WindowGfx bank as the message box.  Rows come from the menu engine
 * (ff4_menu_*, validated by tests/test_menu). */
static void draw_menu(SDL_Renderer *r, int ox, int oy, double z)
{
    int rows = 8, cols = 20;
    int row, col;

    /* the menu ctx is shared by the field menu and the battle command
     * window: pmenu.open is the source of truth (menu_open was only the
     * field flag, which left the battle commands invisible) */
    if (!pmenu.open)
        return;
    rows = pmenu.list.count > 8 ? 8 : pmenu.list.count;
    if (pmenu.list.count > 0 && pmenu.list.count > 8)
        rows = 8;
    if (rows < 3)
        rows = 3;

    /* the frame */
    dlg_tile(r, FF4_DLG_TILE_TL, FF4_DLG_X, FF4_DLG_TOP_Y, ox, oy, z);
    for (col = 1; col < cols - 1; ++col)
        dlg_tile(r, FF4_DLG_TILE_TOP, FF4_DLG_X + col * 8, FF4_DLG_TOP_Y,
                 ox, oy, z);
    dlg_tile(r, FF4_DLG_TILE_TR, FF4_DLG_X + (cols - 1) * 8, FF4_DLG_TOP_Y,
             ox, oy, z);
    for (row = 1; row <= rows; ++row) {
        dlg_tile(r, FF4_DLG_TILE_L, FF4_DLG_X, FF4_DLG_TOP_Y + row * 8,
                 ox, oy, z);
        for (col = 1; col < cols - 1; ++col)
            dlg_tile(r, FF4_DLG_TILE_BODY, FF4_DLG_X + col * 8,
                     FF4_DLG_TOP_Y + row * 8, ox, oy, z);
        dlg_tile(r, FF4_DLG_TILE_R, FF4_DLG_X + (cols - 1) * 8,
                 FF4_DLG_TOP_Y + row * 8, ox, oy, z);
    }
    dlg_tile(r, FF4_DLG_TILE_BL, FF4_DLG_X,
             FF4_DLG_TOP_Y + (rows + 1) * 8, ox, oy, z);
    for (col = 1; col < cols - 1; ++col)
        dlg_tile(r, FF4_DLG_TILE_BOT, FF4_DLG_X + col * 8,
                 FF4_DLG_TOP_Y + (rows + 1) * 8, ox, oy, z);
    dlg_tile(r, FF4_DLG_TILE_BR, FF4_DLG_X + (cols - 1) * 8,
             FF4_DLG_TOP_Y + (rows + 1) * 8, ox, oy, z);

    /* the title + rows */
    if (pmenu.list.title)
        dlg_text_out(r, FF4_DLG_TEXT_X, FF4_DLG_TOP_Y + 10,
                     pmenu.list.title, ox, oy, z);
    for (row = 0; row < rows; ++row) {
        int idx = pmenu.list.top + row;
        int y = FF4_DLG_TOP_Y + 26 + row * 16;

        if (idx >= pmenu.list.count)
            break;
        if (idx == pmenu.list.cursor)
            dlg_text_out(r, FF4_DLG_X + 16, y, ">", ox, oy, z);
        dlg_text_out(r, FF4_DLG_TEXT_X, y,
                     pmenu.list.rows[idx].text ? pmenu.list.rows[idx].text
                                               : "", ox, oy, z);
    }
    /* the party's gil on the bottom border (not in battle - the battle
     * window is small and the monster labels live to its right) */
    if (pmenu.screen != FF4_MENU_BATTLE_CMD) {
        char g[24];

        snprintf(g, sizeof g, "%ug", (unsigned)pg.inventory.gil);
        dlg_text_out(r, FF4_DLG_X + FF4_DLG_W - 8 * (int)strlen(g) - 8,
                     FF4_DLG_TOP_Y + (rows + 1) * 8, g, ox, oy, z);
    }
}

/* ================================================================== */
/*  BATTLE SCENE                                                      */
/*                                                                    */
/*  The verified battle engine (test_battle) drives a real ATB loop:  */
/*  random encounters from the field, ready-time commands, damage,    */
/*  victory rewards and a return to the field.  The UI is drawn with  */
/*  the WindowGfx font; monster/background *art* is the next fidelity */
/*  step (the battle gfx blobs' layout decode is documented in        */
/*  docs/TODO.md) - the data and the rules are the game's.            */
/* ================================================================== */

static void battle_begin(int formation)
{
    FF4_BattleOpts o;

    if (!game_ready || formation < 0)
        return;
    memset(&o, 0, sizeof o);
    o.battle_bg = 0;
    o.music = 0;
    /* the engine's RNG is the game's 256-byte table (never NULL) */
    ff4_rng_init(&brng, pg.battle.rng_table);
    ff4_rng_seed(&brng, (uint8_t)(pg.inventory.gil + frame_counter));
    if (ff4_battle_start(&pdb, &pg, (uint8_t)formation, &o) != 0) {
        printf("[battle] formation %d failed to start\n", formation);
        return;
    }
    if (getenv("FF4_TRACE"))
        printf("[battle] cecil atk %d def %d hit %d | m0 id %d def %d hp %d "
               "(db def %d)\n",
               pg.battle.party[0].attack_power, pg.battle.party[0].def,
               pg.battle.party[0].hit_rate,
               pg.battle.monsters[0].core.id,
               pg.battle.monsters[0].core.def,
               pg.battle.monsters[0].core.max_hp,
               pdb.monsters[pg.battle.monsters[0].core.id].defense);
    battle_active = 1;
    battle_cmd_open = 0;
    battle_msg = 0;
    battle_frames = 0;
    battle_slot = -1;
    battle_pending_cmd = 0;
    battle_msg_text[0] = 0;
    printf("[battle] start formation %d: %d monsters, bg %d\n", formation,
           (int)pg.battle.total_monsters, (int)pg.battle.battle_bg);
}

static void battle_try_encounter(void)
{
    int f;

    if (battle_active || !game_ready || battle_encounter_cooldown > 0)
        return;
    if (getenv("FF4_NOBATTLES"))
        return;
    ++pg.world.frame_counter;
    f = ff4_field_random_battle(&pdb, &pg);
    if (f >= 0) {
        battle_begin(f);
        battle_encounter_cooldown = 120;
    }
}

static void battle_log(const char *fmt, int a)
{
    snprintf(battle_msg_text, sizeof battle_msg_text, fmt, a);
    battle_msg = 90;
    printf("[battle] %s\n", battle_msg_text);
}

/* world-map encounters: the ROM keeps per-world formation groups
 * (battleGroupWorld: 3 groups x 8 formations).  The exact trigger
 * pacing lives in worldTriggers; until that is decoded we pace with a
 * step counter (documented approximation) so the world is playable. */
static void world_try_encounter(void)
{
    int n;

    if (battle_active || !game_ready || battle_encounter_cooldown > 0 ||
        getenv("FF4_NOBATTLES"))
        return;
    world_rng_state = (uint8_t)(world_rng_state * 37 + 11);
    n = 24 + (world_rng_state % 40);
    if (++world_steps < n)
        return;
    world_steps = 0;
    if (cur < FF4_DB_BATTLE_GROUPS_WORLD)
        battle_begin(pdb.formation_groups_world[cur][world_rng_state & 7]);
}

/* one frame of the battle: ATB, then the actor's turn */
static void battle_tick(void)
{
    int i, ready = -1;
    bool defeat = false;

    if (!battle_active)
        return;
    ++battle_frames;
    if (battle_encounter_cooldown > 0)
        --battle_encounter_cooldown;
    if (battle_msg > 0)
        --battle_msg;

    ff4_battle_atb(&pdb, &pg, 1);
    if (getenv("FF4_TRACE") && battle_frames % 60 == 0) {
        printf("[battle] f%u atb0=%u/%u ready=%d | m0 %d/%d m1 %d/%d | "
               "cecil %d/%d\n",
               battle_frames, pg.battle.timers[0].value,
               pg.battle.atb_duration[0],
               (int)ff4_battle_ready(&pg.battle, 0),
               pg.battle.monsters[0].core.hp, pg.battle.monsters[0].core.max_hp,
               pg.battle.monsters[1].core.hp, pg.battle.monsters[1].core.max_hp,
               pg.battle.party[0].hp, pg.battle.party[0].max_hp);
    }

    /* monsters act on their own */
    for (i = FF4_PARTY_MAX; i < FF4_PARTY_MAX + FF4_MONSTER_SLOTS_MAX; ++i) {
        if (!pg.battle.present[i] || !ff4_battle_ready(&pg.battle, i))
            continue;
        ff4_battle_auto_command(&pg.battle, i);
        ff4_battle_execute(&brng, &pdb, &pg, i);
        break;
    }
    /* a ready character asks for a command (auto-fight on no input) */
    if (!battle_cmd_open) {
        for (i = 0; i < FF4_PARTY_MAX; ++i)
            if (pg.battle.present[i] && ff4_battle_ready(&pg.battle, i)) {
                ready = i;
                break;
            }
        if (ready >= 0) {
            if (getenv("FF4_TRACE"))
                printf("[battle] asking slot %d (rows before %d)\n",
                       ready, pmenu.list.count);
            battle_slot = ready;
            ff4_menu_open(&pdb, &pg, &pmenu, FF4_MENU_BATTLE_CMD);
            ff4_menu_build_battle_cmds(&pdb, &pmenu.list,
                                       &pg.battle.party[ready]);
            battle_cmd_open = 1;
            battle_cmd_wait = 0;
        }
    }
    /* unattended play (the demo/guard): auto-fight after a while, like
     * pressing X - the menu is not a hang */
    if (battle_cmd_open && ++battle_cmd_wait >
        (getenv("FF4_CMDTIMEOUT") ? atoi(getenv("FF4_CMDTIMEOUT")) : 90)) {
        if (battle_pending_cmd && pmenu.list.count > 0) {
            int spell = pmenu.list.rows[pmenu.list.cursor].value;

            ff4_battle_set_command(&pg.battle, battle_slot,
                                  (FF4_BattleCommand)battle_pending_cmd,
                                  (uint8_t)spell, 0xFF, 0x01);
            battle_pending_cmd = 0;
        } else {
            ff4_battle_auto_command(&pg.battle, battle_slot);
        }
        ff4_battle_execute(&brng, &pdb, &pg, battle_slot);
        battle_cmd_open = 0;
        pmenu.open = 0;
    }

    ff4_battle_update_dead(&pg.battle);
    if (ff4_battle_check_end(&pg.battle, &defeat)) {
        if (defeat) {
            battle_log("The party has fallen...%s", 0);
            printf("[battle] defeat\n");
        } else {
            uint16_t gil = pg.inventory.gil;

            ff4_battle_win_rewards(&brng, &pdb, &pg);
            printf("[battle] victory: +%u gil\n",
                   (unsigned)(pg.inventory.gil - gil));
            battle_log("Victory!  +%u gil", (int)(pg.inventory.gil - gil));
        }
        ff4_battle_finish(&pg.battle);
        ff4_battle_sync_back(&pg);
        if (erun_wait_battle) {
            erun_wait_battle = 0;
            ff4_event_ack(&erun);
        }
        battle_active = 0;
        battle_cmd_open = 0;
        battle_slot = -1;
        battle_pending_cmd = 0;
    }
}

/* the character's confirmed battle command */
static void battle_confirm(void)
{
    int cmd, tab;

    if (!battle_active || !battle_cmd_open)
        return;
    if (pmenu.list.count <= 0)
        return;
    /* second step: the spell was chosen */
    if (battle_pending_cmd) {
        int spell = pmenu.list.rows[pmenu.list.cursor].value;

        ff4_battle_set_command(&pg.battle, battle_slot,
                              (FF4_BattleCommand)battle_pending_cmd,
                              (uint8_t)spell, 0xFF, 0x01);
        ff4_battle_execute(&brng, &pdb, &pg, battle_slot);
        printf("[battle] slot %d magic cmd %d spell %d\n", battle_slot,
               battle_pending_cmd, spell);
        battle_pending_cmd = 0;
        battle_cmd_open = 0;
        pmenu.open = 0;
        return;
    }
    cmd = pmenu.list.rows[pmenu.list.cursor].value;
    /* magic commands ask for the spell first (the class spell lists are
     * filled from SpellListTbl) */
    if (cmd == FF4_CMD_WHITE || cmd == FF4_CMD_BLACK || cmd == FF4_CMD_CALL) {
        int kind = cmd == FF4_CMD_WHITE ? 0 : cmd == FF4_CMD_BLACK ? 1 : 2;

        if (pg.magic[battle_slot].count[kind] > 0) {
            battle_pending_cmd = cmd;
            ff4_menu_build_magic(&pdb, &pg, &pmenu.list, battle_slot, kind);
            pmenu.open = 1;
            return;
        }
    }
    ff4_battle_set_command(&pg.battle, battle_slot, (FF4_BattleCommand)cmd,
                           0, 0xFF, 0x01);   /* first monster */
    ff4_battle_execute(&brng, &pdb, &pg, battle_slot);
    battle_cmd_open = 0;
    pmenu.open = 0;
    printf("[battle] slot %d command %d\n", battle_slot, cmd);
}

/* ---- battle drawing ---------------------------------------------- */

static void battle_text(SDL_Renderer *r, int x, int y, const char *t,
                        int ox, int oy, double z)
{
    int px, py;

    for (px = 0; t[px]; ++px) {
        int code;

        if ((unsigned char)t[px] < 0x20 || (unsigned char)t[px] >= 0x7F)
            continue;
        code = ff4_ascii_to_code[(int)t[px] - 0x20];
        if (code == 0xFF)
            continue;
        for (py = 0; py < 8; ++py) {
            int row;

            for (row = 0; row < 8; ++row) {
                /* the glyph is drawn by dlg_tile at 8x8 */
                break;
            }
        }
        dlg_tile(r, code, x + px * 8, y, ox, oy, z);
    }
}

static void battle_bar(SDL_Renderer *r, int x, int y, int w, int h,
                       int frac, uint32_t col, int ox, int oy)
{
    SDL_Rect bg = { ox + (int)(x * zoom), oy + (int)(y * zoom),
                    (int)(w * zoom), (int)(h * zoom) };
    SDL_Rect fg = bg;

    SDL_SetRenderDrawColor(r, 20, 20, 28, 255);
    SDL_RenderFillRect(r, &bg);
    fg.w = (int)(w * zoom * (frac < 0 ? 0 : frac > 100 ? 100 : frac) / 100.0);
    SDL_SetRenderDrawColor(r, (col >> 16) & 0xFF, (col >> 8) & 0xFF,
                           col & 0xFF, 255);
    SDL_RenderFillRect(r, &fg);
}

static void draw_battle(SDL_Renderer *r)
{
    int ox = (win_w - (int)(vw * zoom)) / 2;
    int oy = (win_h - (int)(vh * zoom)) / 2;
    int i;

    /* backdrop: the battle palette's own colours (provisional art; the
     * battle background tilemap decode is the next fidelity step) */
    {
        SDL_Rect full = { ox, oy, (int)(vw * zoom), (int)(vh * zoom) };
        int sky = (int)(vh * 0.55 * zoom);

        SDL_SetRenderDrawColor(r, 8, 10, 24, 255);
        SDL_RenderFillRect(r, &full);
        SDL_SetRenderDrawColor(r, 18, 22, 44, 255);
        SDL_RenderFillRect(r, &(SDL_Rect){ ox, oy, full.w, sky });
        SDL_SetRenderDrawColor(r, 10, 30, 22, 255);
        SDL_RenderFillRect(r, &(SDL_Rect){ ox, oy + sky, full.w,
                                           full.h - sky });
    }

    /* monsters: name + HP bar */
    for (i = 0; i < FF4_MONSTER_SLOTS_MAX; ++i) {
        int slot = FF4_PARTY_MAX + i;
        char line[48];
        const FF4_Monster *m = &pg.battle.monsters[i];

        if (!pg.battle.present[slot])
            continue;
        int mx = 180;
        int my = 22 + i * 22;

        snprintf(line, sizeof line, "%s",
                 pdb.monsters[m->core.id].name[0]
                     ? pdb.monsters[m->core.id].name : "Monster");
        battle_text(r, mx, my, line, ox, oy, zoom);
        battle_bar(r, mx, my + 10, 44, 4,
                   m->core.max_hp ? m->core.hp * 100 / m->core.max_hp : 0,
                   0xFF4040, ox, oy);
    }

    /* the party: name, HP/MP, ATB */
    for (i = 0; i < FF4_PARTY_MAX; ++i) {
        char line[48];
        const FF4_PartyMember *m = &pg.battle.party[i];
        int y = 150 + i * 14;

        if (!pg.battle.present[i])
            continue;
        { const FF4_CharDef *cd = ff4_char(&pdb, m->id);

          snprintf(line, sizeof line, "%s %3d/%3d",
                   cd && cd->name[0] ? cd->name : "?", m->hp, m->max_hp); }
        battle_text(r, 12, y, line, ox, oy, zoom);
        battle_bar(r, 120, y + 1, 60, 4,
                   m->max_hp ? m->hp * 100 / m->max_hp : 0, 0x40C0FF,
                   ox, oy);
        battle_bar(r, 186, y + 1, 40, 4,
                   pg.battle.atb_duration[i]
                       ? 100 - (int)((pg.battle.timers[i].value * 100) /
                                     (pg.battle.atb_duration[i]))
                       : 0,
                   0xFFC040, ox, oy);
    }

    /* the command window + result banner */
    if (battle_cmd_open) {
        draw_menu(r, ox, oy, zoom);
    } else if (battle_msg > 0 && battle_msg_text[0]) {
        battle_text(r, 20, 60, battle_msg_text, ox, oy, zoom);
    }
    battle_text(r, 8, 4, "BATTLE", ox, oy, zoom);
}

/* ---------------------------- main -------------------------------- */

int main(int argc, char **argv)
{
    const char *e;
    int world_env = -1, shot_frame = -1, shot_taken = 0;
    int max_frames = -1;                /* FF4_MAXFRAMES: hard stop */
    double zoom_env = 0.0;   /* 0 = auto-fit the window */
    int whole_map = 0, quit = 0;
    SDL_Window *win = NULL;
    uint32_t *vbuf = NULL;
    SDL_Texture *vtex = NULL;
    FILE *blog = NULL;

    (void)argc; (void)argv;

    if ((e = getenv("FF4_NOCLIP")) && atoi(e))
        noclip = 1;
    if ((e = getenv("FF4_WORLD")))
        world_env = atoi(e);
    if ((e = getenv("FF4_ZOOM")))
        zoom_env = atof(e);
    if ((e = getenv("FF4_MAPX")))
        ax = atoi(e) * 16 + 8;
    if ((e = getenv("FF4_MAPY")))
        ay = atoi(e) * 16 + 8;
    if ((e = getenv("FF4_LAVASTEP")) && *e)
        lava_step_env = atoi(e);
    if ((e = getenv("FF4_TRACE")) && atoi(e))
        trace = 1;
    if ((e = getenv("FF4_ANIMPHASE")) && *e)
        sm_phase_env = atoi(e);
    if ((e = getenv("FF4_NOANIM")) && atoi(e))
        sm_noanim = 1;
    if ((e = getenv("FF4_NPCFREEZE")) && atoi(e))
        npc_frozen = 1;
    { const char *ks = getenv("FF4_KEYS");

      if (ks && *ks)
          keys_script_parse(ks); }
    dlg_load();
    game_init();
    { const char *tx = getenv("FF4_TEXT");

      if (tx && *tx) {      /* text-expansion probe: FF4_TEXT="...\char09..."
                             * prints the paginated box text and exits */
          int pg, ln;

          dlg_set_text(tx);
          for (pg = 0; pg < dlg_npages; ++pg)
              for (ln = 0; ln < FF4_DLG_LINES; ++ln)
                  if (dlg_page[pg][ln][0])
                      printf("[text] %d:%d:%s\n", pg, ln, dlg_page[pg][ln]);
          return 0;
      } }
    if ((e = getenv("FF4_FACING")) && *e)
        facing = atoi(e) & 3;
    { const char *aw = getenv("FF4_AUTOWALK");

      if (aw && *aw) {
          if (!strcmp(aw, "up")) autowalk = 0;
          else if (!strcmp(aw, "right")) autowalk = 1;
          else if (!strcmp(aw, "down")) autowalk = 2;
          else if (!strcmp(aw, "left")) autowalk = 3;
      } }
    if ((e = getenv("FF4_MAXFRAMES")))
        max_frames = atoi(e);
    if ((e = getenv("FF4_SHOT"))) {
        const char *d = getenv("FF4_SHOT_DELAY");

        shot_frame = d ? atoi(d) : 0;
    }

    /* the batch reporter runs headless and exits */
    if (run_report_env())
        return 0;

    /* FF4_DIALOG (the locked message-box guard) opens the box on the
     * nearest NPC's text right after the map loads */
    if ((e = getenv("FF4_DIALOG")) && atoi(e)) {
        dlg_on = 1;
        dlg_load();
    }
    { const char *wt = getenv("FF4_WARPTO");

      if (wt && *wt)
          warp_to_map(atoi(wt));
      else if (!getenv("FF4_WORLD") && !getenv("FF4_SHOT") &&
               !getenv("FF4_TITLE"))
          warp_to_map(0);   /* interactive default: Baron town */ }
    /* the real opening: event 16 (intro scripts) through the event VM */
    if (getenv("FF4_OPENING") && game_ready) {
        event_start(16);
        printf("[opening] event 16 started\n");
    }
    if ((e = getenv("FF4_TEST_SHOP")) && *e) {
        menu_open = 1;
        pmenu.value = atoi(e);
        pmenu.shop_mode = 0;
        ff4_menu_open(&pdb, &pg, &pmenu, FF4_MENU_SHOP);
        printf("[shop] opened %s\n", e);
    }
    if (dlg_on && dlg_text[0]) {
        char copy[sizeof dlg_text];

        snprintf(copy, sizeof copy, "%s", dlg_text);
        dlg_set_text(copy);
    }

    /* startup diagnostics: the most common "failed to load" causes are
     * a display server SDL cannot use, or data/ not resolvable from the
     * working directory */
    { char probe[512];

      if (!ff4_resolve_path("data/world/overworld.ff4world",
                            probe, sizeof probe)) {
          fprintf(stderr,
                  "ff4_world: data/ not found.\n"
                  "  Run from the repository root (the directory that "
                  "contains data/),\n"
                  "  or set FF4_DATA_DIR=/path/to/repo.\n");
          return 1;
      } }
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        fprintf(stderr,
                "  If there is no display, run headless instead:\n"
                "    SDL_VIDEODRIVER=dummy FF4_SHOT=/tmp/world.png "
                "FF4_SHOT_DELAY=25 ./build/ff4_world\n");
        return 1;
    }
    win = SDL_CreateWindow("FINAL FANTASY IV - New Life",
                           SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                           WIN_DEFAULT_W, WIN_DEFAULT_H, SDL_WINDOW_RESIZABLE);
    ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED |
                                        SDL_RENDERER_PRESENTVSYNC) : NULL;
    if (win && !ren)   /* no GL (headless, some drivers): software is fine */
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!win || !ren) {
        fprintf(stderr, "SDL window: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GetWindowSize(win, &win_w, &win_h);

    if (load_world(world_env >= 0 ? world_env : 0) != 0) {
        fprintf(stderr, "[world] load failed\n");
        return 1;
    }
    load_sprite_slots();
    sprite_load(0, 0);      /* Cecil: sheet 0, MapSpritePal entry 0 */
    printf("[world] %s: %dx%d px (%dx%d cells), pack %s\n",
           W->name, W->idx_w, W->idx_h, W->cells, W->cells,
           wp_loaded ? "loaded" : "off");

    ff4_frame_viewport(&vw, &vh);          /* native 256x224 or widescreen */
    /* The SNES view must fill the window: FF4_ZOOM pins a factor, otherwise
     * use the largest integer scale that fits (nearest-neighbour, so the
     * pixels stay crisp).  The old default of 1.0 left a tiny 256x224 box in
     * the middle of the window - the regression this fixes. */
    {
        int fit = win_w / vw < win_h / vh ? win_w / vw : win_h / vh;

        zoom = zoom_env > 0.0 ? zoom_env : (fit > 0 ? (double)fit : 1.0);
    }
    vbuf = (uint32_t *)malloc((size_t)vw * vh * 4);
    if (in_world)
        update_camera();
    else {
        sm_actor_set((int)ax / 16, (int)ay / 16, facing);
        update_camera_sm();
    }

    while (!quit) {
        SDL_Event ev;
        const Uint8 *keys;
        double dx = 0, dy = 0;

        keys_script_pump();
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT)
                quit = 1;
            else if (ev.type == SDL_WINDOWEVENT &&
                     ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                win_w = ev.window.data1;
                win_h = ev.window.data2;
                if (zoom_env <= 0.0) {
                    int fit = win_w / vw < win_h / vh ? win_w / vw : win_h / vh;

                    zoom = fit > 0 ? (double)fit : 1.0;
                }
            } else if (ev.type == SDL_KEYUP && ev.key.keysym.scancode <
                       SDL_NUM_SCANCODES) {
                held[ev.key.keysym.scancode] = 0;
            } else if (ev.type == SDL_KEYDOWN &&
                       ev.key.keysym.scancode < SDL_NUM_SCANCODES) {
                /* ONE handler: the old layout swallowed every keydown in
                 * the held-state branch above, so T/V/B/1-3 and all the
                 * playable actions were dead code. */
                SDL_Keycode k;

                held[ev.key.keysym.scancode] = 1;
                k = ev.key.keysym.sym;
                if (getenv("FF4_TRACE"))
                    printf("[key] scancode %d sym %d\n",
                           (int)ev.key.keysym.scancode, (int)k);
                /* F-keys by scancode (their SDLK values are masked
                 * scancodes; comparing scancodes is unambiguous) */
                if (ev.key.keysym.scancode == SDL_SCANCODE_F10) {
                    /* toggle 4:3 <-> widescreen at runtime */
                    vw = (vw == FF4_FRAME_NATIVE_W) ? FF4_FRAME_WIDE_W
                                                    : FF4_FRAME_NATIVE_W;
                    vh = FF4_FRAME_NATIVE_H;
                    free(vbuf);
                    vbuf = (uint32_t *)malloc((size_t)vw * vh * 4);
                    if (vtex) { SDL_DestroyTexture(vtex); vtex = NULL; }
                    if (zoom_env <= 0.0) {
                        int fit = win_w / vw < win_h / vh ? win_w / vw
                                                          : win_h / vh;

                        zoom = fit > 0 ? (double)fit : 1.0;
                    }
                    if (in_world) update_camera(); else update_camera_sm();
                    printf("[view] %dx%d (zoom %.0f)\n", vw, vh, zoom);
                } else if (ev.key.keysym.scancode == SDL_SCANCODE_F11) {
                    static int fs;

                    fs = !fs;
                    SDL_SetWindowFullscreen(win,
                        fs ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                    SDL_GetWindowSize(win, &win_w, &win_h);
                    if (zoom_env <= 0.0) {
                        int fit = win_w / vw < win_h / vh ? win_w / vw
                                                          : win_h / vh;

                        zoom = fit > 0 ? (double)fit : 1.0;
                    }
                } else if (ev.key.keysym.scancode == SDL_SCANCODE_F2) {
                    if (!battle_active && !menu_open) {
                        const char *bf = getenv("FF4_BATTLE");

                        battle_begin(bf && *bf ? atoi(bf) : 0);
                    }
                } else if (ev.key.keysym.scancode == SDL_SCANCODE_F5) {
                    if (!msgbox_active && !menu_open)
                        game_save();
                } else if (ev.key.keysym.scancode == SDL_SCANCODE_F9) {
                    if (!msgbox_active && !menu_open)
                        game_load();
                }

                if (k == SDLK_ESCAPE || k == SDLK_q) {
                    if (menu_open) {
                        menu_open = 0;
                    } else if (msgbox_active) {
                        msgbox_active = 0;
                        dlg_on = 0;
                        event_dialog_closed();
                    } else {
                        quit = 1;
                    }
                } else if (k == SDLK_z || k == SDLK_SPACE) {
                    if (battle_active) {
                        battle_confirm();
                    } else if (msgbox_active) {
                        if (dlg_curpage + 1 < dlg_npages) {
                            ++dlg_curpage;
                        } else {
                            msgbox_active = 0;
                            dlg_on = 0;
                            event_dialog_closed();
                        }
                    } else if (menu_open) {
                        menu_feed(FF4_MENU_IN_CONFIRM);
                    } else {
                        talk_try();
                    }
                } else if (k == SDLK_x || k == SDLK_BACKSPACE) {
                    if (battle_active && battle_slot >= 0) {
                        ff4_battle_auto_command(&pg.battle, battle_slot);
                        ff4_battle_execute(&brng, &pdb, &pg, battle_slot);
                        battle_cmd_open = 0;
                        pmenu.open = 0;
                    } else if (msgbox_active) {
                        msgbox_active = 0;
                        dlg_on = 0;
                        event_dialog_closed();
                    } else if (menu_open) {
                        menu_feed(FF4_MENU_IN_CANCEL);
                    }
                } else if (k == SDLK_RETURN) {
                    if (!msgbox_active && !menu_open)
                        menu_try_open();
                }
                else if (k == SDLK_t)
                    whole_map = !whole_map;
                else if (k == SDLK_v) {
                    tile_report = !tile_report;
                    if (tile_report) {
                        cur_cx = (int)ax / 16;
                        cur_cy = (int)ay / 16;
                        printf("[wtile] report mode ON, cursor at "
                               "(%d,%d)\n", cur_cx, cur_cy);
                    } else
                        printf("[wtile] report mode OFF\n");
                } else if (k == SDLK_b && W->tiles) {
                    blog = fopen(getenv("FF4_CELLFILE")
                                 ? getenv("FF4_CELLFILE") : "ff4_cell.txt",
                                 "a");
                    report_distinct_cells(blog);
                    if (blog) { fclose(blog); blog = NULL; }
                } else if (k == SDLK_1 || k == SDLK_2 || k == SDLK_3) {
                    if (load_world(k - SDLK_1) == 0) {
                        sprite_load(sm_slot_sheet[0], sm_slot_pal[0]);
                        update_camera();
                    }
                } else if (k == SDLK_r) {
                    ax = 15 * 16 + 8; ay = 16 * 16 + 8;
                    update_camera();
                } else if (k == SDLK_KP_PLUS || k == SDLK_EQUALS) {
                    if (zoom < 8) zoom += zoom >= 1 ? 1 : 0.25;
                } else if (k == SDLK_KP_MINUS || k == SDLK_MINUS) {
                    if (zoom > 0.25) zoom -= zoom >= 1.25 ? 1 : 0.25;
                }
            }
        }

        keys = held;
        keys_script_apply((Uint8 *)keys);
        if (menu_open) {
            /* the menu takes the d-pad (one step per press: the script
             * holds keys for N frames, so latch on the edge) */
            static int pl = 0, pr = 0, pu = 0, pd = 0;
            int nl = keys[SDL_SCANCODE_LEFT], nr = keys[SDL_SCANCODE_RIGHT];
            int nu = keys[SDL_SCANCODE_UP], nd = keys[SDL_SCANCODE_DOWN];

            if (nl && !pl) menu_feed(FF4_MENU_IN_LEFT);
            if (nr && !pr) menu_feed(FF4_MENU_IN_RIGHT);
            if (nu && !pu) menu_feed(FF4_MENU_IN_UP);
            if (nd && !pd) menu_feed(FF4_MENU_IN_DOWN);
            pl = nl; pr = nr; pu = nu; pd = nd;
            ++party_frame;
            if (talk_cooldown > 0)
                --talk_cooldown;
        } else if (battle_active) {
            static int bl = 0, bu = 0, bd = 0;
            int nl = keys[SDL_SCANCODE_LEFT], nu = keys[SDL_SCANCODE_UP];
            int nd = keys[SDL_SCANCODE_DOWN];

            if (battle_cmd_open) {
                if (getenv("FF4_TRACE") && (nl || nu || nd))
                    printf("[battle] d-pad L%d U%d D%d cursor %d\n",
                           nl, nu, nd, pmenu.list.cursor);
                if (nl && !bl) menu_feed(FF4_MENU_IN_LEFT);
                if (nu && !bu) menu_feed(FF4_MENU_IN_UP);
                if (nd && !bd) menu_feed(FF4_MENU_IN_DOWN);

                /* Z confirms (the key event handler calls battle_confirm) */
                if (!pmenu.open && battle_cmd_open)
                    battle_cmd_open = 0;
                bl = nl; bu = nu; bd = nd;
            }
            ++party_frame;
        } else if (msgbox_active || erun_active) {
            /* the message box and event scripts hold the party still */
            ++party_frame;
        } else if (!in_world) {
            /* sub-map movement: 1 px per frame, cell-gated by .walk */
            double dx = 0, dy = 0;

            if (autowalk >= 0) {
                if (autowalk == 0) keys = dummy_keys_up;
                else if (autowalk == 1) keys = dummy_keys_right;
                else if (autowalk == 2) keys = dummy_keys_down;
                else keys = dummy_keys_left;
            }
            if (keys[SDL_SCANCODE_LEFT])  { dx = -1; facing = 3; }
            if (keys[SDL_SCANCODE_RIGHT]) { dx = 1;  facing = 1; }
            if (keys[SDL_SCANCODE_UP])   { dy = -1; facing = 0; }
            if (keys[SDL_SCANCODE_DOWN]) { dy = 1;  facing = 2; }
            moving = (dx || dy) ? 1 : 0;
            if (moving) {
                /* the cell the leading edge would enter */
                int lead_x = (int)ax + (dx > 0 ? 8 : dx < 0 ? -9 : 0);
                int lead_y = (int)ay + (dy > 0 ? 8 : dy < 0 ? -9 : 0);
                int ncx = lead_x / 16, ncy = lead_y / 16;
                int ocx = (int)ax / 16, ocy = (int)ay / 16;

                if (ncx < 0 || ncy < 0 || ncx > 31 || ncy > 31)
                    ncx = ocx, ncy = ocy;
                if (noclip || (sm_walk[ncy * 32 + ncx] &&
                               sm_npc_at(ncx, ncy) < 0)) {
                    ax += dx;
                    ay += dy;
                    ++move_phase;
                    ++walk_anim;        /* $7b: only advances while moving */
                    if ((int)ax / 16 != ocx || (int)ay / 16 != ocy) {
                        int nc2 = (int)ay / 16 * 32 + (int)ax / 16;

                        battle_try_encounter();
                        if (battle_active)
                            break;
                        int k;

                        /* $d2: the standing lane updates every step
                         * except on bridge tiles (byte1 & 0x04) */
                        if (!(sm_props[nc2 * 2] & 0x04))
                            player_z = sm_props[nc2 * 2] & 3;
                        k = sm_trig_find((int)ax / 16, (int)ay / 16);

                        if (k >= 0) {
                            int rm = sm_trig[k].map;

                            if (rm == 0xFF) {
                                /* on-enter script: id in xDest */
                                event_start(sm_trig[k].dx & 0xFF);
                            } else if (rm == 0xFE) {
                                /* a walkable chest cell still opens */
                                chest_open((int)ax / 16, (int)ay / 16,
                                           sm_trig[k].dx, sm_trig[k].dy);
                            } else {
                                trigger_warp(rm, sm_trig[k].dx,
                                             sm_trig[k].dy, sm_trig[k].dir,
                                             sm_trig[k].event);
                            }
                        }
                        else if (sm_props[((int)ay / 16 * 32 +
                                           (int)ax / 16) * 2 + 1] & 0x10)
                            exit_tile_fire((int)ax / 16, (int)ay / 16);
                    }
                }
            }
            update_camera_sm();
            /* NOTE: no ++frame_counter here - the loop's single global
             * increment keeps frame numbers exact for FF4_KEYS (a double
             * increment skipped scripted frames) */
        } else if (autowalk >= 0 && !tile_report) {
            /* headless traversal on the world map too */
            static const Uint8 up[] = { [SDL_SCANCODE_UP] = 1 };
            static const Uint8 right[] = { [SDL_SCANCODE_RIGHT] = 1 };
            static const Uint8 down[] = { [SDL_SCANCODE_DOWN] = 1 };
            static const Uint8 left[] = { [SDL_SCANCODE_LEFT] = 1 };

            keys = autowalk == 0 ? up : autowalk == 1 ? right :
                   autowalk == 2 ? down : left;
            { double dx = 0, dy = 0;

              if (keys[SDL_SCANCODE_LEFT])  { dx = -1; facing = 3; }
              if (keys[SDL_SCANCODE_RIGHT]) { dx = 1;  facing = 1; }
              if (keys[SDL_SCANCODE_UP])    { dy = -1; facing = 0; }
              if (keys[SDL_SCANCODE_DOWN])  { dy = 1;  facing = 2; }
              moving = (dx || dy) ? 1 : 0;
              if (moving &&
                  world_passable(((int)ax + (dx > 0 ? 8 : -9)) / 16,
                                 (int)ay / 16) &&
                  world_passable((int)ax / 16,
                                 ((int)ay + (dy > 0 ? 8 : -9)) / 16)) {
                  ax += dx;
                  ay += dy;
                  ++move_phase;
                  ++walk_anim;   /* the pose clock advances with the steps */
              }
              ++party_frame; }
        } else if (tile_report) {
            /* the cursor takes the arrows */
            if (keys[SDL_SCANCODE_LEFT])  --cur_cx;
            if (keys[SDL_SCANCODE_RIGHT]) ++cur_cx;
            if (keys[SDL_SCANCODE_UP])    --cur_cy;
            if (keys[SDL_SCANCODE_DOWN])  ++cur_cy;
            if (cur_cx < 0) cur_cx = 0;
            if (cur_cy < 0) cur_cy = 0;
            if (cur_cx >= W->cells) cur_cx = W->cells - 1;
            if (cur_cy >= W->cells) cur_cy = W->cells - 1;
        } else {
            if (keys[SDL_SCANCODE_LEFT])  { dx = -1; facing = 3; }
            if (keys[SDL_SCANCODE_RIGHT]) { dx = 1;  facing = 1; }
            if (keys[SDL_SCANCODE_UP])   { dy = -1; facing = 0; }
            if (keys[SDL_SCANCODE_DOWN]) { dy = 1;  facing = 2; }
            moving = (dx || dy) ? 1 : 0;
            if (moving) {
                int nx = (int)(ax + dx), ny = (int)(ay + dy);
                int cellx = (nx + (dx > 0 ? 7 : dx < 0 ? -8 : 0)) / 16;
                int celly = (ny + (dy > 0 ? 7 : dy < 0 ? -8 : 0)) / 16;

                if (world_passable(cellx, (int)ay / 16) &&
                    world_passable((int)ax / 16, celly) &&
                    world_passable(cellx, celly)) {
                    ax += dx; ay += dy;
                    ++move_phase;
                    ++walk_anim;
                    world_try_encounter();
                }
            }
            ++party_frame;            /* $7b free-run */
        }

        if (trace && (frame_counter % 30) == 0)
            printf("[pos] f%u ax %.0f ay %.0f cam %.0f %.0f moving %d face %d\n",
                   (unsigned)frame_counter, ax, ay, cam_x, cam_y, moving, facing);
        if (erun_active)
            ff4_event_tick(&erun, 1);   /* WAIT commands need the clock */
        event_pump();
        if (battle_active)
            battle_tick();
        { const char *dp = getenv("FF4_DUMP_POS");

          if (dp && (int)frame_counter == atoi(dp))
              printf("[pos] %d %d %d\n", (int)ax / 16, (int)ay / 16,
                     in_world ? 1 : 0); }

        /* the warp curtain: apply at the midpoint (16 of 32) */
        if (warp_frames_cur >= 0) {
            curtain_this_frame = 1;
            if (warp_frames_cur == 16)
                warp_apply(tw_pending.map, tw_pending.x, tw_pending.y,
                           tw_pending.dir, tw_pending.event);
            --warp_frames_cur;
            if (warp_frames_cur < 0)
                curtain_this_frame = 0;
        } else {
            curtain_this_frame = 0;
        }

        /* lava cadence: one LavaPalTbl step every 16 frames */
        if (W->lavapal) {
            int step = lava_step_env >= 0
                         ? lava_step_env
                         : (party_frame >> 4) & 7;

            world_patch_palette(W, step);
            lava_sync_pack(W);
        }

        if (in_world)
            update_camera();
        else
            update_camera_sm();
        if (talk_cooldown > 0)
            --talk_cooldown;
        game_sync_position();

        /* ---- draw ---- */
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 0xFF);
        SDL_RenderClear(ren);
        /* keep every scene blit inside the 256x224 SNES view: sprites and
         * overlays used to bleed into the letterbox (visual-corpus finding) */
        SDL_RenderSetClipRect(ren, &(SDL_Rect){
            (win_w - (int)(vw * zoom)) / 2, (win_h - (int)(vh * zoom)) / 2,
            (int)(vw * zoom), (int)(vh * zoom) });

        if (battle_active) {
            draw_battle(ren);
        } else if (!in_world) {
            draw_submap_view(ren);
        } else if (whole_map) {
            draw_whole_map(ren);
        } else {
            if (wp_loaded)
                wp_pass(vbuf, vw, vh);
            else
                compose_view(W, (int)cam_x, (int)cam_y, vbuf, vw, vh);

            if (!vtex)
                vtex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING,
                                         vw, vh);
            SDL_UpdateTexture(vtex, NULL, vbuf, vw * 4);
            {
                int dw = (int)(vw * zoom), dh = (int)(vh * zoom);

                SDL_RenderCopy(ren, vtex, NULL,
                               &(SDL_Rect){ (win_w - dw) / 2,
                                            (win_h - dh) / 2, dw, dh });
            }
            /* the actor, centred on its world position */
            if (!getenv("FF4_NOACTOR")) {
                int sx = (int)(ax - cam_x) - 8;
                int sy = (int)(ay - cam_y) - 8;
                int ox = (win_w - (int)(vw * zoom)) / 2;
                int oy = (win_h - (int)(vh * zoom)) / 2;

                draw_actor(ren, ox + (int)(sx * zoom), oy + (int)(sy * zoom),
                           zoom);
            }
            if (tile_report) {
                /* the yellow report cursor */
                int ox = (win_w - (int)(vw * zoom)) / 2;
                int oy = (win_h - (int)(vh * zoom)) / 2;
                int x = ox + (int)((cur_cx * 16 - cam_x) * zoom);
                int y = oy + (int)((cur_cy * 16 - cam_y) * zoom);
                int s = (int)(16 * zoom);
                SDL_Rect rc = { x, y, s, s };

                SDL_SetRenderDrawColor(ren, 0xFF, 0xE0, 0x00, 0xFF);
                SDL_RenderDrawRect(ren, &rc);
            }
        }
        if (in_world && !whole_map) {
            int mox = (win_w - (int)(vw * zoom)) / 2;
            int moy = (win_h - (int)(vh * zoom)) / 2;

            if (dlg_on)
                draw_dialog(ren, mox, moy, zoom);
            if (menu_open)
                draw_menu(ren, mox, moy, zoom);
        }
        SDL_RenderSetClipRect(ren, NULL);
        SDL_RenderPresent(ren);

        ++frame_counter;
        /* FF4_SHOT_READY=1 makes the shot wait until the requested sub-map
         * is really loaded: a fixed frame number sometimes fired while the
         * engine still showed the world, which made the map sweep flaky.
         * The delay then counts frames AFTER the map is ready. */
        {
            static int ready_at = -1;
            const char *rd = getenv("FF4_SHOT_READY");

            if (rd && *rd && atoi(rd)) {
                int loaded = !in_world && pk_loaded;  /* pk_loaded is the
                    * real "pack is in memory" flag (sm_w/sm_h are unused) */

                if (!loaded) {
                    /* keep pushing the shot out, but never hang: after 400
                     * frames (a map without a pack, a failed warp) shoot
                     * whatever is on screen so the harness stays bounded */
                    shot_frame = (int)frame_counter < 150
                                     ? (int)frame_counter
                                     : (int)frame_counter + 2;
                } else if (ready_at < 0) {
                    ready_at = (int)frame_counter;
                    shot_frame = ready_at + atoi(getenv("FF4_SHOT_DELAY") ?: "25");
                }
            }
        }
        if (shot_frame >= 0 && !shot_taken &&
            (int)frame_counter > shot_frame) {
            save_shot(ren);
            shot_taken = 1;
            quit = 1;              /* the shot harness is bounded */
        }
        if (max_frames > 0 && (int)frame_counter >= max_frames)
            quit = 1;             /* a capture/endurance run must always end */
        if (!getenv("FF4_FAST")) {
            /* Even pacing: hold the logic at the SNES rate (60.0988 Hz) and
             * let the vsynced present carry the display refresh.  A fixed
             * SDL_Delay(16) drifted against a 16.67 ms refresh, which is what
             * made scrolling and animation look jerky. */
            static Uint64 next_tick;
            static int have_tick;
            Uint64 now = SDL_GetPerformanceCounter();
            Uint64 freq = SDL_GetPerformanceFrequency();

            if (!have_tick) {
                next_tick = now;
                have_tick = 1;
            }
            next_tick += (Uint64)((double)freq / 60.0988);
            if (now < next_tick) {
                Uint64 wait = next_tick - now;

                SDL_Delay((Uint32)(wait * 1000 / freq));
            } else if (next_tick + (Uint64)((double)freq / 30.0) < now) {
                next_tick = now;      /* never spiral after a stall */
            }
        }
    }

    free(vbuf);
    if (vtex) SDL_DestroyTexture(vtex);
    free(spr_sheet);
    wp_free();
    SDL_Quit();
    return 0;
}
