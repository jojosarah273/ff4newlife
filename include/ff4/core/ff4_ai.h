/* Monster A.I. tables and condition evaluator.
 *
 * Decoded from battle/ai_cond.asm:
 *   - $289d bit7 = "invert" (test the opposite of the comparison)
 *   - $289d bits 0-6 = target selector
 *   - condition $01: HP test against AICondHP[byte2]
 *       threshold == 0xFFFF  -> true when hp == hp_max
 *       otherwise            -> true when hp <= threshold   (cmp: threshold >= hp)
 *   - condition $02: battle variable: vars[byte2] == byte3
 * Tables come from data/battle/ai.json (tools/ff4_ai.py).
 */
#ifndef FF4_AI_H
#define FF4_AI_H

#include <stdint.h>
#include <stddef.h>

#define FF4_AI_MAX_CONDS 80
#define FF4_AI_MAX_SCRIPT 64

typedef struct {
    uint8_t type, target, p1, p2;
} ff4_ai_cond;

typedef struct {
    uint16_t condhp[32];
    int n_condhp;
    ff4_ai_cond conds[FF4_AI_MAX_CONDS];
    int n_conds;
    uint8_t condscripts[128][FF4_AI_MAX_SCRIPT]; /* condition indices, 0xFF terminated */
    int condscript_len[128];
    int n_condscripts;
} ff4_ai_db;

int  ff4_ai_load(ff4_ai_db *db, const char *path);

/* $01: HP threshold test (invert from target bit7). */
int  ff4_ai_cond_hp(uint16_t threshold, uint16_t hp, uint16_t hp_max, int invert);
/* $02: battle-variable equality (no invert in the ROM). */
int  ff4_ai_cond_var(uint8_t have, uint8_t want);

/* Evaluate one condition record against the target's HP and the vars. */
int  ff4_ai_eval(const ff4_ai_db *db, int cond_index,
                 uint16_t hp, uint16_t hp_max, const uint8_t *vars, int nvars);

/* All conditions of a condscript must pass.  Returns the first script that
 * passes (index), or -1.  Invert is handled inside the condition. */
int  ff4_ai_script_true(const ff4_ai_db *db, int script_index,
                        uint16_t hp, uint16_t hp_max, const uint8_t *vars, int nvars);

#endif
