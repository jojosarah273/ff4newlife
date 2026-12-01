/**
 * @file ff4_state.c
 * @brief Native game state management (Phase 1 core).
 *
 * Pure C99, no hardware access. All data comes in through the caller;
 * Phase 2 (asset_loader) will populate character start data (CharProp /
 * CharInitEquip) and the level curve (LevelUpProp) from ff4-en-data.json.
 */
#include <stdint.h>
#include <string.h>

#include "ff4/core/ff4_types.h"
#include "ff4/core/ff4_state.h"
#include "ff4/core/ff4_math.h"
#include "ff4/engine/asset_db.h"

/* ------------------------------------------------------------------ */
/*  Internal helpers                                                   */
/* ------------------------------------------------------------------ */

static void member_reset(FF4_PartyMember *m)
{
    memset(m, 0, sizeof *m);
    m->id = FF4_CHAR_NONE;
    m->level = 1;
    m->speed_mod = FF4_ATB_NORMAL;
    /* Provisional neutral defaults; real values come from CharProp JSON. */
    m->max_hp = 1;
    m->hp = 1;
}

static void member_clear(FF4_PartyMember *m)
{
    member_reset(m);
}

/**
 * Provisional level curve: cumulative EXP required before a level-up.
 *
 * exp_to_next(level) ramps linearly from 100 at level 1. This is a
 * stand-in ONLY: Phase 2 wires the per-character LevelUpProp arrays from
 * ff4-en-data.json and Phase 3 recalculates stats on level-up. No game
 * balance code spends time here.
 */
static uint32_t exp_to_next(uint8_t level)
{
    return 100u + 90u * (uint32_t)(level > 0 ? level - 1 : 0);
}

/* ------------------------------------------------------------------ */
/*  Game state lifecycle                                               */
/* ------------------------------------------------------------------ */

void ff4_state_init(FF4_GameState *g)
{
    int i;

    memset(g, 0, sizeof *g);
    for (i = 0; i < FF4_PARTY_MAX; ++i)
        member_reset(&g->party[i]);

    /* Defaults matching a fresh boot of the original (config $16A3+). */
    g->settings.battle_mode = FF4_BATTLE_MODE_WAIT;
    g->settings.row_setting = FF4_ROWSET_3FRONT_2BACK;
    g->settings.text_speed = FF4_TEXT_FASTEST + 1;
    g->settings.battle_speed = 3;
    g->settings.controller_mode = FF4_CTRL_SINGLE;
    g->settings.mono_audio = false;
    g->settings.window_color[0] = 28;
    g->settings.window_color[1] = 28;
    g->settings.window_color[2] = 28;

    ff4_state_reset_world(&g->world);
    ff4_battle_init(&g->battle);
}

void ff4_state_reset_world(FF4_WorldState *w)
{
    memset(w, 0, sizeof *w);
    w->map_type = FF4_MAP_SUB;
    w->world = FF4_WORLD_OVERWORLD;
    w->map_id = 0x00;            /* Town of Baron (new-game start). */
    w->facing = FF4_DIR_DOWN;
    w->battle_enabled = true;
    w->player_control = true;
}

void ff4_party_add(FF4_GameState *g, FF4_CharacterId id, uint8_t slot)
{
    if (slot >= FF4_PARTY_MAX || id == FF4_CHAR_NONE)
        return;
    member_clear(&g->party[slot]);
    g->party[slot].id = id;
    if (slot == 0) {
        /* Party leader drives the field sprite; keep parallel. */
        g->world.showing_character = 0;
    }
}

void ff4_party_remove(FF4_GameState *g, uint8_t slot)
{
    if (slot >= FF4_PARTY_MAX)
        return;
    member_clear(&g->party[slot]);
}

FF4_PartyMember *ff4_party_member(FF4_GameState *g, uint8_t slot)
{
    if (slot >= FF4_PARTY_MAX)
        return NULL;
    return &g->party[slot];
}

/* ------------------------------------------------------------------ */
/*  Status flags                                                       */
/* ------------------------------------------------------------------ */

bool ff4_status_has(const uint8_t status[4], uint8_t byte, uint8_t mask)
{
    if (byte >= 4)
        return false;
    return (status[byte] & mask) != 0;
}

void ff4_status_set(uint8_t status[4], uint8_t byte, uint8_t mask)
{
    if (byte < 4)
        status[byte] |= mask;
}

void ff4_status_clear(uint8_t status[4], uint8_t byte, uint8_t mask)
{
    if (byte < 4)
        status[byte] &= (uint8_t)~mask;
}

/* ------------------------------------------------------------------ */
/*  Inventory                                                          */
/* ------------------------------------------------------------------ */

int ff4_inventory_find(const FF4_Inventory *inv, FF4_ItemId id)
{
    int i;

    for (i = 0; i < FF4_INVENTORY_SLOTS; ++i)
        if (inv->slots[i].item_id == (uint8_t)id && inv->slots[i].quantity > 0)
            return i;
    return -1;
}

bool ff4_inventory_has_item(const FF4_Inventory *inv, FF4_ItemId id)
{
    return ff4_inventory_find(inv, id) >= 0;
}

uint8_t ff4_inventory_count(const FF4_Inventory *inv)
{
    uint8_t n = 0;
    int i;

    for (i = 0; i < FF4_INVENTORY_SLOTS; ++i)
        if (inv->slots[i].quantity > 0)
            ++n;
    return n;
}

bool ff4_inventory_add(FF4_Inventory *inv, FF4_ItemId id, uint8_t qty)
{
    int slot;
    int i;

    if (id == FF4_ITEM_NONE || qty == 0)
        return true;

    /* Stack onto an existing pile first (cap FF4_ITEM_QTY_MAX). */
    slot = ff4_inventory_find(inv, id);
    if (slot >= 0) {
        inv->slots[slot].quantity =
            (uint8_t)((inv->slots[slot].quantity + qty > FF4_ITEM_QTY_MAX)
                          ? FF4_ITEM_QTY_MAX
                          : inv->slots[slot].quantity + qty);
        return true;
    }

    /* Else find an empty slot. */
    for (i = 0; i < FF4_INVENTORY_SLOTS; ++i) {
        if (inv->slots[i].quantity == 0) {
            inv->slots[i].item_id = (uint8_t)id;
            inv->slots[i].quantity = qty;
            inv->count = ff4_inventory_count(inv);
            return true;
        }
    }
    return false;                /* Bag full ($181D pointer would be $FF.) */
}

bool ff4_inventory_remove(FF4_Inventory *inv, FF4_ItemId id, uint8_t qty)
{
    int slot = ff4_inventory_find(inv, id);

    if (slot < 0)
        return false;
    if (inv->slots[slot].quantity <= qty) {
        inv->slots[slot].item_id = FF4_ITEM_NONE;
        inv->slots[slot].quantity = 0;
    } else {
        inv->slots[slot].quantity -= qty;
    }
    inv->count = ff4_inventory_count(inv);
    return true;
}

/* ------------------------------------------------------------------ */
/*  Battle                                                             */
/* ------------------------------------------------------------------ */

void ff4_battle_init(FF4_BattleState *b)
{
    int i;

    memset(b, 0, sizeof *b);
    b->atb_timer_type = FF4_TIMER_ATB;
    b->can_escape = true;
    for (i = 0; i < FF4_COMBATANT_SLOTS_MAX; ++i)
        b->present[i] = false;
}

/**
 * Advance the ATB clock: every tick adds 1 to each active, alive combatant's
 * action timer. When the timer reaches the combatant's base duration the
 * pending flag is raised and the battle scheduler (Phase 5) will pick the
 * next actor. Mirrors timer semantics of $29EA/$2A04 (m: action enabled,
 * p: timer expired/action pending).
 */
void ff4_battle_tick(FF4_BattleState *b, uint16_t frames)
{
    int i;
    uint16_t dur;

    if (!b->active)
        return;

    for (i = 0; i < FF4_COMBATANT_SLOTS_MAX; ++i) {
        if (!b->present[i])
            continue;

        if (i < FF4_PARTY_MAX) {
            const FF4_PartyMember *m = &b->party[i];
            if (m->status[0] & FF4_ST1_DEAD)
                continue;        /* Dead combatants never fill the gauge. */
            dur = m->base_timer > 0 ? m->base_timer : m->speed_mod;
        } else {
            const FF4_Monster *mo = &b->monsters[i - FF4_PARTY_MAX];
            if (mo->core.status[0] & FF4_ST1_DEAD)
                continue;
            dur = mo->base_timer_dur > 0 ? mo->base_timer_dur
                                         : mo->core.speed_mod;
        }

        b->timers[i].value += frames;
        if (b->timers[i].value >= dur) {
            b->timers[i].value = dur;
            b->timers[i].flags |= 0x01; /* p: expired / action pending */
            b->timer_enabled &= (uint16_t)~(1u << i);
        }
    }
}

void ff4_battle_queue_action(FF4_BattleState *b, const FF4_PendingAction *a)
{
    if (b->queue_size >= 5)
        return;                  /* Scheduler (Phase 5) drains per round. */
    b->queue[b->queue_size++] = *a;
}

/* ------------------------------------------------------------------ */
/*  Experience                                                         */
/* ------------------------------------------------------------------ */

/* LevelUpPropPtrs (battle_data.asm @b500): char id -> (row, base level).
 * The table is 20 words; each is LevelUpProp_<row> shifted so that the
 * character's own level 1 maps to its initial level row.  The rows are
 * the 13 unique tables the rip exposes as LevelUpPropLow/High.  This
 * mapping is verified against the ROM by tools/verify_levelup.py. */
typedef struct LevelUpMap { uint8_t row, base; } LevelUpMap;
static const LevelUpMap levelup_map[20] = {
    { 0, 10 },  /* 01 Cecil (dark knight) */
    { 1, 10 },  /* 02 Kain */
    { 2,  1 },  /* 03 Rydia (child) */
    { 3, 20 },  /* 04 Tellah */
    { 4,  5 },  /* 05 Edward */
    { 5, 10 },  /* 06 Rosa */
    { 6, 10 },  /* 07 Yang */
    { 7, 10 },  /* 08 Palom */
    { 8, 10 },  /* 09 Porom */
    { 3, 20 },  /* 0A Tellah (2nd) */
    { 9,  1 },  /* 0B Cecil (paladin) */
    { 3, 20 },  /* 0C Tellah (3rd) */
    { 6, 10 },  /* 0D Yang (2nd) */
    { 10, 20 }, /* 0E Cid */
    { 1, 10 },  /* 0F Kain (2nd) */
    { 5, 10 },  /* 10 Rosa (2nd) */
    { 2,  1 },  /* 11 Rydia (adult) */
    { 11, 25 }, /* 12 Edge */
    { 12, 50 }, /* 13 FuSoYa */
    { 1, 10 },  /* 14 Kain (3rd) */
};

/* the char id -> LevelUpProp row/base mapping (for callers that walk the
 * table, e.g. the guards) */
uint8_t ff4_levelup_row(uint8_t char_id, uint8_t *base)
{
    if (char_id == 0 || char_id > 20)
        return 0xFF;
    if (base)
        *base = levelup_map[char_id - 1].base;
    return levelup_map[char_id - 1].row;
}

/* EXP delta of the character's next level (0 when the tables end) */
uint32_t ff4_exp_delta(const FF4_AssetDB *db, const FF4_PartyMember *m)
{
    const FF4_LevelUpEntry *e;
    uint8_t base = 0, row;

    if (!db || !m || m->id == 0 || m->id > 20)
        return 0;
    row = ff4_levelup_row(m->id, &base);
    if (m->level < base || m->level >= 70)
        return 0;
    e = ff4_level_entry(db, row, (uint8_t)(m->level - base + 1));
    return ff4_level_exp(e);
}

/* LevelUp @f02e + LevelUpHPMP @f0cd:
 *   flags = (entry.stats << 3) | (entry.stat_mod & 7); amount = stat_mod
 *   each set stat bit adds `amount`, EXCEPT amount 7 which LOWERS it by 1
 *   (min 1); cap 99.  HP += hp + RandXA(0, hp>>3), cap 9999;
 *   MP += (mp&0x1f) + RandXA(0, (mp&0x1f)>>3), cap 999. */
static void levelup_apply(const FF4_AssetDB *db, FF4_PartyMember *m,
                          const FF4_LevelUpEntry *e, FF4_Rng *rng)
{
    uint8_t flags = (uint8_t)((e->stats << 3) | (e->stat_mod & 7));
    int amount = e->stat_mod & 7;
    int s, hp, mp;
    uint8_t *bases[5];
    int i;

    bases[0] = &m->base_str;
    bases[1] = &m->base_agi;
    bases[2] = &m->base_sta;
    bases[3] = &m->base_int;
    bases[4] = &m->base_spr;
    for (s = 0; s < 5; ++s) {
        if (!(flags & (0x80 >> s)))
            continue;
        if (amount == 7) {
            if (*bases[s] > 1)
                --*bases[s];
        } else {
            i = *bases[s] + amount;
            *bases[s] = (uint8_t)(i > 99 ? 99 : i);
        }
    }

    hp = e->hp + ff4_rng_range(rng, 0, e->hp >> 3);
    i = m->max_hp + hp;
    m->max_hp = (uint16_t)(i > 9999 ? 9999 : i);
    m->hp = m->max_hp;                 /* the game restores on level-up */

    mp = (e->mp & 0x1F) + ff4_rng_range(rng, 0, (e->mp & 0x1F) >> 3);
    i = m->max_mp + mp;
    m->max_mp = (uint16_t)(i > 999 ? 999 : i);
    m->mp = m->max_mp;

    /* growth is on the BASE stats: recompute the derived block */
    ff4_calc_stats(db, m);
}

uint8_t ff4_exp_apply_db(const FF4_AssetDB *db, FF4_PartyMember *m,
                         uint32_t exp_gain, FF4_Rng *rng)
{
    uint8_t levels = 0;
    const LevelUpMap *map;

    if (!m)
        return 0;
    m->exp += exp_gain;
    if (!db || !rng)
        return 0;
    if (m->id == 0 || m->id > 20)
        return 0;
    map = &levelup_map[m->id - 1];

    /* EXP is cumulative; the table's exp field is the DELTA for the next
     * level (win.asm accumulates $103D-$103F).  exp_last_level holds the
     * cumulative threshold. */
    while (m->level < FF4_LEVEL_MAX) {
        const FF4_LevelUpEntry *e;
        uint32_t need;

        if (m->level >= 70 || m->level < map->base)
            break;                     /* the tables stop at 69 */
        e = ff4_level_entry(db, map->row,
                            (uint8_t)(m->level - map->base + 1));
        if (!e)
            break;
        need = m->exp_last_level + ff4_level_exp(e);
        if (m->exp < need)
            break;
        m->exp_last_level = need;
        ++m->level;
        ++levels;
        levelup_apply(db, m, e, rng);
    }
    return levels;
}

/* SpellListTbl (battle_data.asm @fddd): class -> up to 3 LevelUpProp-style
 * spell-list rows (0xFF = none).  Rows are the 13 SpellListInitial/Learned
 * tables, verified byte-identically against the ROM by verify_spells.py. */
static const uint8_t spell_list_tbl[16][3] = {
    { 0xFF, 0xFF, 0xFF },   /* 00 Dark Knight */
    { 0xFF, 0xFF, 0xFF },   /* 01 Dragoon */
    { 0x02, 0x03, 0x04 },   /* 02 Caller (child) */
    { 0x05, 0x06, 0xFF },   /* 03 Sage */
    { 0xFF, 0xFF, 0xFF },   /* 04 Bard */
    { 0x07, 0xFF, 0xFF },   /* 05 White Mage */
    { 0xFF, 0xFF, 0xFF },   /* 06 Monk */
    { 0xFF, 0x08, 0xFF },   /* 07 Black Mage */
    { 0x09, 0xFF, 0xFF },   /* 08 White Mage (Porom) */
    { 0x00, 0xFF, 0xFF },   /* 09 Paladin */
    { 0xFF, 0xFF, 0xFF },   /* 0A Engineer */
    { 0xFF, 0x03, 0x04 },   /* 0B Caller (adult) */
    { 0xFF, 0x0C, 0xFF },   /* 0C Ninja */
    { 0x0A, 0x0B, 0xFF },   /* 0D Lunarian */
    { 0x0A, 0x0B, 0xFF },   /* 0E Pig */
    { 0xFF, 0xFF, 0xFF },   /* 0F Golbez */
};

/* spell id ranges: white $00-$1B, summon $35-$3F, black the rest */
static int spell_list_kind(uint8_t sp)
{
    if (sp <= 0x1B)
        return 0;
    if (sp >= 0x35 && sp <= 0x3F)
        return 2;
    return 1;
}

static void magic_add(FF4_MagicLists *ml, uint8_t sp)
{
    int kind = spell_list_kind(sp);
    FF4_SpellSlot *list = kind == 0 ? ml->white : kind == 1 ? ml->black
                                                            : ml->summon;
    int i;

    if (sp == 0 || sp == 0xFF)
        return;
    for (i = 0; i < ml->count[kind]; ++i)
        if ((uint8_t)list[i].id == sp)
            return;
    if (ml->count[kind] >= FF4_SPELLS_PER_LIST)
        return;
    list[ml->count[kind]].id = (FF4_SpellId)sp;
    ml->count[kind]++;
}

/* fill a character's three magic lists from the class table: the initial
 * spells plus every learned spell at or below the current level */
void ff4_magic_init_char(const struct FF4_AssetDB *db, FF4_GameState *g,
                         int party_index)
{
    const FF4_PartyMember *m;
    const FF4_CharDef *c;
    uint8_t row;
    int i, r;

    if (!db || !g || party_index < 0 || party_index >= FF4_PARTY_MAX)
        return;
    m = &g->party[party_index];
    if (m->id == FF4_CHAR_NONE)
        return;
    c = ff4_char(db, m->id);
    if (!c)
        return;
    memset(&g->magic[party_index], 0, sizeof g->magic[party_index]);
    for (r = 0; r < 3; ++r) {
        row = spell_list_tbl[c->job & 0x0F][r];
        if (row == 0xFF || row >= FF4_DB_LEVEL_CHARS)
            continue;
        for (i = 0; i < db->spell_initial_count[row]; ++i)
            magic_add(&g->magic[party_index], db->spell_initial[row][i]);
        for (i = 0; i < db->spell_learned_count[row]; ++i)
            if (db->spell_learned[row][i].level <= m->level)
                magic_add(&g->magic[party_index],
                          db->spell_learned[row][i].spell);
    }
}

/* learn the spells whose level was just reached */
void ff4_magic_learn_level(const struct FF4_AssetDB *db, FF4_GameState *g,
                           int party_index, uint8_t level)
{
    const FF4_PartyMember *m;
    const FF4_CharDef *c;
    int r, i;

    if (!db || !g || party_index < 0 || party_index >= FF4_PARTY_MAX)
        return;
    m = &g->party[party_index];
    if (m->id == FF4_CHAR_NONE)
        return;
    c = ff4_char(db, m->id);
    if (!c)
        return;
    for (r = 0; r < 3; ++r) {
        uint8_t row = spell_list_tbl[c->job & 0x0F][r];

        if (row == 0xFF || row >= FF4_DB_LEVEL_CHARS)
            continue;
        for (i = 0; i < db->spell_learned_count[row]; ++i)
            if (db->spell_learned[row][i].level == level)
                magic_add(&g->magic[party_index],
                          db->spell_learned[row][i].spell);
    }
}

uint8_t ff4_exp_apply(FF4_PartyMember *m, uint32_t exp_gain)
{
    /* compatibility wrapper: no table/db, so only the EXP accounting */
    uint8_t levels = 0;
    uint32_t need;

    m->exp += exp_gain;
    while (m->level < FF4_LEVEL_MAX) {
        need = exp_to_next(m->level);
        if (m->exp < need)
            break;
        m->exp -= need;
        ++m->level;
        ++levels;
    }
    return levels;
}