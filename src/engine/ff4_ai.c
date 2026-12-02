#include "ff4/core/ff4_ai.h"
#include <stdio.h>
#include <string.h>
#include "cJSON.h"

int ff4_ai_cond_hp(uint16_t threshold, uint16_t hp, uint16_t hp_max, int invert)
{
    int r;
    if (threshold == 0xFFFF)
        r = (hp == hp_max);
    else
        r = (hp <= threshold);      /* cmp: threshold >= hp -> carry set */
    return invert ? !r : r;
}

int ff4_ai_cond_var(uint8_t have, uint8_t want)
{
    return have == want;
}

int ff4_ai_eval(const ff4_ai_db *db, int cond_index,
                uint16_t hp, uint16_t hp_max, const uint8_t *vars, int nvars)
{
    if (cond_index < 0 || cond_index >= db->n_conds) return 0;
    const ff4_ai_cond *c = &db->conds[cond_index];
    int invert = (c->target & 0x80) != 0;
    switch (c->type) {
    case 0x01:
        if (c->p1 >= (uint8_t)db->n_condhp && c->p1 * 2u >= 0) {
            /* AICondHP index is a byte; the table has 17 words. */
        }
        {
            int idx = c->p1;
            if (idx < db->n_condhp)
                return ff4_ai_cond_hp(db->condhp[idx], hp, hp_max, invert);
        }
        return 0;
    case 0x02:
        if (vars && c->p1 < nvars)
            return ff4_ai_cond_var(vars[c->p1], c->p2);
        return 0;
    default:
        return 0;   /* status/target/retaliation conditions: not yet modelled */
    }
}

int ff4_ai_script_true(const ff4_ai_db *db, int script_index,
                       uint16_t hp, uint16_t hp_max, const uint8_t *vars, int nvars)
{
    if (script_index < 0 || script_index >= db->n_condscripts) return 0;
    int n = db->condscript_len[script_index];
    for (int i = 0; i < n; i++) {
        uint8_t ci = db->condscripts[script_index][i];
        if (ci == 0xFF) break;
        if (!ff4_ai_eval(db, ci, hp, hp_max, vars, nvars)) return 0;
    }
    return 1;
}

static int numarray(const cJSON *a, int *out, int max)
{
    int n = 0;
    const cJSON *e;
    cJSON_ArrayForEach(e, a) {
        if (n >= max) break;
        out[n++] = e->valueint;
    }
    return n;
}

int ff4_ai_load(ff4_ai_db *db, const char *path)
{
    memset(db, 0, sizeof(*db));
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *txt = malloc((size_t)sz + 1);
    if (!txt) { fclose(f); return -1; }
    if (fread(txt, 1, (size_t)sz, f) != (size_t)sz) { free(txt); fclose(f); return -1; }
    txt[sz] = 0;
    fclose(f);
    cJSON *root = cJSON_Parse(txt);
    free(txt);
    if (!root) return -1;

    const cJSON *hp = cJSON_GetObjectItem(root, "condhp");
    int tmp[64];
    db->n_condhp = numarray(hp, tmp, 64);
    for (int i = 0; i < db->n_condhp; i++) db->condhp[i] = (uint16_t)tmp[i];

    const cJSON *cs = cJSON_GetObjectItem(root, "conds");
    db->n_conds = 0;
    const cJSON *e;
    cJSON_ArrayForEach(e, cs) {
        if (db->n_conds >= FF4_AI_MAX_CONDS) break;
        ff4_ai_cond *c = &db->conds[db->n_conds++];
        c->type = (uint8_t)cJSON_GetArrayItem(e, 0)->valueint;
        c->target = (uint8_t)cJSON_GetArrayItem(e, 1)->valueint;
        c->p1 = (uint8_t)cJSON_GetArrayItem(e, 2)->valueint;
        c->p2 = (uint8_t)cJSON_GetArrayItem(e, 3)->valueint;
    }

    const cJSON *scripts = cJSON_GetObjectItem(root, "condscripts");
    db->n_condscripts = 0;
    cJSON_ArrayForEach(e, scripts) {
        if (db->n_condscripts >= 128) break;
        int n = numarray(e, tmp, FF4_AI_MAX_SCRIPT);
        for (int i = 0; i < n; i++) db->condscripts[db->n_condscripts][i] = (uint8_t)tmp[i];
        db->condscript_len[db->n_condscripts] = n;
        db->n_condscripts++;
    }
    cJSON_Delete(root);
    return 0;
}
