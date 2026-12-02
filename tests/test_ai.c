/* Monster A.I. condition decoder: semantics pinned to battle/ai_cond.asm.
 *
 *   $01  HP:  threshold == $FFFF ? hp == hp_max : hp <= threshold
 *             invert bit = $289d bit7
 *   $02  vars[p1] == p2   (no invert in the ROM)
 *
 * Optional argv[2] writes a dump for tools/verify_ai.py (independent model).
 */
#include "ff4/core/ff4_ai.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
static void check(int cond, const char *what)
{
    if (!cond) { printf("FAIL %s\n", what); fails++; }
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: test_ai ai.json [dump.txt]\n"); return 2; }
    ff4_ai_db db;
    if (ff4_ai_load(&db, argv[1]) != 0) { printf("FAIL load %s\n", argv[1]); return 2; }

    /* table sizes must equal the disassembly's .define lengths */
    check(db.n_condhp == 17, "AICondHP count 17");
    check(db.n_conds == 80, "AICond count 80");
    check(db.n_condscripts == 98, "AICondScript count 98");

    /* HP semantics, hand-derived from @bd59..@bd93 */
    check(ff4_ai_cond_hp(db.condhp[0], 1, 9999, 0) == 1, "thr 10000 hp 1");
    check(ff4_ai_cond_hp(db.condhp[1], 999, 9999, 0) == 1, "thr 1000 hp 999");
    check(ff4_ai_cond_hp(db.condhp[1], 1001, 9999, 0) == 0, "thr 1000 hp 1001");
    check(ff4_ai_cond_hp(0xFFFF, 500, 500, 0) == 1, "thr ffff full hp");
    check(ff4_ai_cond_hp(0xFFFF, 499, 500, 0) == 0, "thr ffff damaged");
    check(ff4_ai_cond_hp(db.condhp[1], 10, 9999, 1) == 0, "invert flips true");
    check(ff4_ai_cond_hp(db.condhp[1], 2000, 9999, 1) == 1, "invert flips false");

    /* variable equality */
    check(ff4_ai_cond_var(3, 3) == 1, "var eq");
    check(ff4_ai_cond_var(3, 4) == 0, "var neq");

    /* script = AND of its conditions; pick a one-condition script */
    int one = -1;
    for (int i = 0; i < db.n_condscripts; i++)
        if (db.condscript_len[i] >= 2 &&
            db.condscripts[i][1] == 0xFF) { one = i; break; }
    if (one >= 0) {
        uint8_t ci = db.condscripts[one][0];
        int t = db.conds[ci].type;
        if (t == 0x01) {
            int thr = db.condhp[db.conds[ci].p1 < db.n_condhp ? db.conds[ci].p1 : 0];
            int inv = (db.conds[ci].target & 0x80) != 0;
            check(ff4_ai_script_true(&db, one, (uint16_t)(thr == 0xFFFF ? 7 : 1), 7, NULL, 0) ==
                  ff4_ai_cond_hp((uint16_t)thr, (uint16_t)(thr == 0xFFFF ? 7 : 1), 7, inv),
                  "single-cond script");
        }
    }

    /* boundary semantics for every threshold in the table */
    for (int i = 0; i < db.n_condhp; i++) {
        uint16_t thr = db.condhp[i];
        if (thr == 0xFFFF) continue;
        check(ff4_ai_cond_hp(thr, thr, 9999, 0) == 1, "hp == threshold is true");
        if (thr < 9999)
            check(ff4_ai_cond_hp(thr, (uint16_t)(thr + 1), 9999, 0) == 0,
                  "hp == threshold+1 is false");
        check(ff4_ai_cond_hp(thr, (uint16_t)(thr ? thr - 1 : 0), 9999, 0) == 1,
              "hp == threshold-1 is true");
    }

    /* dump every HP threshold at its boundary + every $02 condition */
    if (argc >= 3) {
        FILE *f = fopen(argv[2], "w");
        if (f) {
            for (int i = 0; i < db.n_condhp; i++) {
                uint16_t thr = db.condhp[i];
                uint16_t hps[4] = { (uint16_t)(thr ? thr - 1 : 0), thr,
                                    (uint16_t)(thr < 9999 ? thr + 1 : 9999), 9999 };
                for (int k = 0; k < 4; k++)
                    fprintf(f, "T,%d,%d,%d,%d\n", i, thr, hps[k],
                            ff4_ai_cond_hp(thr, hps[k], 9999, 0));
            }
            uint8_t vars[16] = {0,1,2,3,4,5,6,7,8,9,10,255,16,32,64,128};
            for (int i = 0; i < db.n_conds; i++) {
                const ff4_ai_cond *c = &db.conds[i];
                if (c->type != 0x02) continue;
                for (int v = 0; v < 16; v++)
                    fprintf(f, "V,%d,%d,%d,%d\n", i, c->p1, c->p2, vars[v]);
            }
            for (int i = 0; i < db.n_conds; i++) {
                const ff4_ai_cond *c = &db.conds[i];
                if (c->type != 0x01) continue;
                int inv = (c->target & 0x80) != 0;
                int thr = (c->p1 < db.n_condhp) ? db.condhp[c->p1] : 0;
                uint16_t hps[6] = {1, 100, 999, 1000, 5000, 9999};
                for (int k = 0; k < 6; k++) {
                    int r = ff4_ai_eval(&db, i, hps[k], 9999, NULL, 0);
                    fprintf(f, "C,%d,%d,%d,%d,%d\n", i, c->p1, thr, hps[k], r);
                }
            }
            fclose(f);
        }
    }

    if (fails == 0) printf("AI TESTS PASSED (%d conditions, %d scripts)\n",
                           db.n_conds, db.n_condscripts);
    return fails ? 1 : 0;
}
