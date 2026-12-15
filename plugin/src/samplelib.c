/* SAMPLELIB (L'Cronx): the engine the mpc-vst-plugins wrapper drives.
 *   render():   the 4 sample tracks (the REMIX sequencer and the pads) and the clip playing in context (SAMPLES page),
 *               44100 Hz stereo, sample-accurate steps locked to the Force's song position while it plays
 *   midi():     the Force's 64 pads, on the REMIX page only: 4 rows of 16, one row per sample (notes 36..99)
 *   song_pos(): the Force's tempo and play state (the sequencer follows them)
 *   k1..k16:    the Q-Links, per page (relative: kept near 50, each turn a step of the control on screen)
 *   scroll:     the data wheel, on whatever list or pool is on screen
 *   state:      the whole page set-up, saved with the project
 * The Remix rules are Citizen DJ's own (js/lib/collections.js, track.js): 4 consecutive samples of the chosen item, its
 * default patterns, -3 dB, each sample's clip inside its phrase file. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "engine.h"
#include "samplelib.h"

void sl_log(sl_t *s, const char *fmt, ...) {
    if (!s->log_path[0]) return;
    pthread_mutex_lock(&s->log_lock);
    FILE *f = fopen(s->log_path, "a");
    if (f) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        fprintf(f, "[%6ld.%03ld] ", (long)ts.tv_sec, ts.tv_nsec / 1000000);
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fputc('\n', f);
        fclose(f);
    }
    pthread_mutex_unlock(&s->log_lock);
}

void sl_status(sl_t *s, const char *fmt, ...) {
    char t[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&s->ui_lock);
    int same = !strcmp(t, s->status);
    if (!same) snprintf(s->status, sizeof s->status, "%s", t);
    pthread_mutex_unlock(&s->ui_lock);
    if (!same) { sl_redraw(s); sl_log(s, "status: %s", t); }
}

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
/* e^x without libm's powf/expf (their newer symbol versions are past the Force's glibc 2.17 limit) */
static double my_exp(double x) {
    int k = (int)floor(x / 0.6931471805599453 + 0.5);
    double r = x - k * 0.6931471805599453, t = 1, sum = 1;
    for (int i = 1; i < 12; i++) { t *= r / i; sum += t; }
    while (k > 0) { sum *= 2; k--; }
    while (k < 0) { sum *= 0.5; k++; }
    return sum;
}
static float db_gain(float db) { return (float)my_exp(db * 0.11512925464970229); }   /* 10^(db/20) */

/* ================================================================ the model (called with s->lock held) */
static const uint8_t DEF_PAT[NTRK][NSTEP] = {
    {1,0,0,0, 0,0,0,0, 0,0,1,0, 0,0,0,0},
    {0,0,0,0, 1,0,0,0, 0,0,0,0, 0,0,1,0},
    {0,0,1,0, 0,0,0,0, 1,0,0,0, 0,0,0,0},
    {0,0,0,0, 0,0,1,0, 0,0,0,0, 1,0,0,0},
};

static void track_clip(sl_t *s, int t) {
    sl_lib_t *l = s->lib;
    sl_track_t *k = &s->trk[t];
    sl_clip_t *c = NULL;
    if (l && k->phrase >= 0 && k->phrase < l->nphrase) c = sl_net_clip(s, l->uid, l->phrases[k->phrase].file, 2);
    __atomic_store_n(&k->clip, c, __ATOMIC_RELEASE);
}

void sl_set_remix(sl_t *s, int remix_i, int samp_i, int keep_edits) {
    sl_lib_t *l = s->lib;
    if (!l || !l->nremix) return;
    if (remix_i < 0) remix_i = 0;
    if (remix_i >= l->nremix) remix_i = l->nremix - 1;
    sl_remix_t *r = &l->remix[remix_i];
    samp_i = ((samp_i % r->n) + r->n) % r->n;
    s->remix_i = remix_i;
    s->samp_i = samp_i;
    int idx[NTRK], pick[NTRK], np = 0;
    /* four different samples: this item's from samp_i on, then (an item with fewer than 4) the next items' */
    for (int t = 0; t < r->n && np < NTRK; t++) pick[np++] = r->samp[(samp_i + t) % r->n];
    for (int ri = 1; ri < l->nremix && np < NTRK; ri++) {
        sl_remix_t *r2 = &l->remix[(remix_i + ri) % l->nremix];
        for (int t = 0; t < r2->n && np < NTRK; t++) pick[np++] = r2->samp[t];
    }
    if (np == 0) return;   /* nothing to play in this library */
    for (int f = np; f < NTRK; f++) pick[f] = pick[f % np];   /* a library with fewer than 4 samples in all */
    for (int t = 0; t < NTRK; t++) {
        sl_track_t *k = &s->trk[t];
        int si = pick[t];
        idx[t] = si;
        sl_sample_t *sa = &l->samps[si];
        sl_phrase_t *ph = &l->phrases[sa->phrase];
        k->samp = si;
        k->own = 0;
        k->cell = -1;
        k->item = sa->item;
        k->phrase = sa->phrase;
        k->phrase_dur = ph->dur / 1000.0f;
        if (!keep_edits) {
            memcpy(k->pat, DEF_PAT[t], NSTEP);
            k->gain_db = -3.0f;
            k->cs = sa->start > ph->start ? (sa->start - ph->start) / 1000.0f : 0.0f;
            k->cd = sa->dur / 1000.0f;
            k->solo = k->mute = 0;
        }
        if (k->cs > k->phrase_dur) k->cs = k->phrase_dur;
        if (k->cs + k->cd > k->phrase_dur) k->cd = k->phrase_dur - k->cs;
        track_clip(s, t);
    }
    if (!keep_edits) {   /* the site's rule: a sample longer than 3 sixteenths (of its 1 s beat) takes the next row's late hit away */
        for (int t = 0; t < NTRK; t++) {
            int subd = (int)floor(l->samps[idx[t]].dur / 62.5);
            if (subd > 3) {
                if (t == 0) s->trk[2].pat[2] = 0;
                else if (t == 1) s->trk[3].pat[6] = 0;
                else if (t == 2) s->trk[0].pat[10] = 0;
                else s->trk[1].pat[14] = 0;
            }
        }
    }
    sl_redraw(s);
}

void sl_select_lib(sl_t *s, int i) {
    if (i < 0 || i >= s->nlib) return;
    sl_lib_t *nl = sl_data_load(s->data_dir, s->libs[i].uid);
    if (!nl) { sl_log(s, "library %s: data not readable", s->libs[i].uid); sl_status(s, "LIBRARY DATA MISSING"); return; }
    sl_lib_t *old = s->lib;
    /* nothing may keep pointing into the old library: the preview and the tracks let go first */
    s->preview_stop = 1;
    __atomic_store_n(&s->preview_clip, NULL, __ATOMIC_RELEASE);
    for (int t = 0; t < NTRK; t++) __atomic_store_n(&s->trk[t].clip, NULL, __ATOMIC_RELEASE);
    __atomic_store_n(&s->lib, nl, __ATOMIC_RELEASE);
    s->lib_gen++;
    s->lib_i = i;
    s->sel_cell = -1;
    s->pick_row = -1;
    for (int t = 0; t < NTRK; t++) {   /* the lanes' clips belonged to the old library: let go (steps, levels, envelopes stay) */
        s->pend[t].valid = 0;
        s->trk[t].phrase = s->trk[t].samp = s->trk[t].item = -1;
        s->trk[t].own = 0;
        s->trk[t].cell = -1;
        s->trk[t].phrase_dur = 0;
    }
    s->pool_x = s->pool_y = 0;
    s->f_subject = s->f_note = -1;
    s->f_pmin = nl->pmin;
    s->f_pmax = nl->pmax;
    s->preview_phrase = -1;
    if (old) { usleep(20000); sl_data_free(old); }   /* the audio thread reads only clips, never the library itself */
    sl_set_remix(s, 0, 0, 0);
    sl_log(s, "library %s: %d items, %d remix items, %d cells", nl->uid, nl->nitem, nl->nremix, nl->ncell);
    sl_redraw(s);
}

int sl_cell_active(sl_t *s, int cell) {
    sl_lib_t *l = s->lib;
    if (!l || cell < 0 || cell >= l->ncell) return 0;
    sl_cell_t *c = &l->cells[cell];
    if (c->item < 0) return 0;
    if (s->f_note >= 0 && c->note != s->f_note) return 0;
    if (c->pitch < s->f_pmin - 0.05f || c->pitch > s->f_pmax + 0.05f) return 0;
    if (s->f_subject >= 0) {
        sl_item_t *it = &l->items[c->item];
        int found = 0;
        for (int k = 0; k < it->nsub; k++) if (it->subs[k] == s->f_subject) found = 1;
        if (!found) return 0;
    }
    return 1;
}

/* a pool clip into a REMIX row: that clip, from any item; the row keeps its steps, level and envelope */
void sl_track_set_cell(sl_t *s, int t, int cell) {
    sl_lib_t *l = s->lib;
    if (!l || t < 0 || t >= NTRK || cell < 0 || cell >= l->ncell) return;
    sl_cell_t *c = &l->cells[cell];
    if (c->phrase < 0 || c->phrase >= l->nphrase) return;
    sl_track_t *k = &s->trk[t];
    sl_phrase_t *ph = &l->phrases[c->phrase];
    k->own = 1;
    k->cell = cell;
    k->samp = -1;
    k->item = c->item;
    s->pend[t].valid = 0;
    k->phrase = c->phrase;
    k->phrase_dur = ph->dur / 1000.0f;
    k->cs = c->start > ph->start ? (c->start - ph->start) / 1000.0f : 0.0f;
    k->cd = c->dur / 1000.0f;
    if (k->cs > k->phrase_dur) k->cs = k->phrase_dur;
    if (k->cs + k->cd > k->phrase_dur) k->cd = k->phrase_dur - k->cs;
    track_clip(s, t);
    sl_redraw(s);
}

/* lane clips by recording and time: each becomes the lane's clip once its recording is listed */
void sl_pend_apply(sl_t *s) {
    sl_lib_t *l = s->lib;
    if (!l || !l->net || l->nitem <= 0) return;
    for (int t = 0; t < NTRK; t++) {
        if (!s->pend[t].valid || s->pend[t].abs < 0) continue;
        int it = s->pend[t].item % l->nitem;
        if (it < 0 || !l->items[it].audio || !l->items[it].audio[0]) { s->pend[t].valid = 0; continue; }
        int st = (int)s->pend[t].abs > 100 ? (int)s->pend[t].abs - 100 : 0;
        int ph = sl_lib_phrase(l, l->items[it].audio, st);
        if (ph < 0) continue;
        sl_track_t *k = &s->trk[t];
        k->own = 1; k->cell = -1; k->samp = -1; k->item = it; k->phrase = ph;
        k->phrase_dur = l->phrases[ph].dur / 1000.0f;
        k->cs = (s->pend[t].abs - l->phrases[ph].start) / 1000.0f;
        if (k->cs < 0) k->cs = 0;
        k->cd = s->pend[t].dur > 0 ? s->pend[t].dur / 1000.0f : 0.5f;
        if (k->cs + k->cd > k->phrase_dur) k->cd = k->phrase_dur - k->cs;
        s->pend[t].valid = 0;
        track_clip(s, t);
    }
    sl_redraw(s);
}

/* a clip plays in context (its phrase, from where the clip sits in it): while a finger or a pad holds it, or for secs */
void sl_play_cell(sl_t *s, int cell) { sl_play_cell_len(s, cell, 0); }
void sl_preview_stop(sl_t *s) { s->preview_stop = 1; }
void sl_play_cell_len(sl_t *s, int cell, float secs) {
    sl_lib_t *l = s->lib;
    if (!l || cell < 0 || cell >= l->ncell) return;
    sl_cell_t *c = &l->cells[cell];
    s->sel_cell = cell;
    if (c->phrase < 0 || c->phrase >= l->nphrase) { sl_redraw(s); return; }
    sl_phrase_t *ph = &l->phrases[c->phrase];
    s->preview_phrase = c->phrase;
    s->preview_from = c->start > ph->start ? (c->start - ph->start) / 1000.0f : 0.0f;
    s->preview_len = secs;
    sl_clip_t *k = sl_net_clip(s, l->uid, ph->file, 3);
    __atomic_store_n(&s->preview_clip, k, __ATOMIC_RELEASE);
    __atomic_add_fetch(&s->preview_req, 1, __ATOMIC_RELEASE);
    sl_redraw(s);
}

/* ---- the Q-Links: what each one is on each page */
enum { QK_NONE, QK_LIB, QK_ROWS, QK_COLS, QK_SUBJ, QK_NOTE, QK_PMIN, QK_PMAX, QK_VOL, QK_CS, QK_CD, QK_ITEM, QK_PATTERN,
       QK_ATT, QK_DEC, QK_SUS, QK_REL };
static int q_role(sl_t *s, int k, int *trk) {
    *trk = 0;
    if (s->pop == POP_TRACK) {
        static const int R[QN] = {QK_VOL, QK_CS, QK_CD, QK_ATT, QK_DEC, QK_SUS, QK_REL};
        *trk = s->pop_trk;
        return R[k];
    }
    if (s->page == PG_SAMPLES) {
        static const int R[QN] = {QK_LIB, QK_ROWS, QK_COLS, QK_SUBJ, QK_NOTE, QK_PMIN, QK_PMAX};
        return R[k];
    }
    if (k < 4) { *trk = k; return QK_VOL; }
    if (k < 8) { *trk = k - 4; return QK_CS; }
    if (k < 12) { *trk = k - 8; return QK_CD; }
    if (k == 12) return QK_ITEM;
    if (k == 13) return QK_PATTERN;
    return QK_NONE;
}

void sl_q_names(sl_t *s, int k, char *name, int nn, char *val, int nv) {
    int t, role = q_role(s, k, &t);
    sl_lib_t *l = s->lib;
    snprintf(name, (size_t)nn, "-");
    snprintf(val, (size_t)nv, "-");
    if (!l) return;
    sl_track_t *tk = &s->trk[t];
    switch (role) {
    case QK_LIB: snprintf(name, (size_t)nn, "LIBRARY"); snprintf(val, (size_t)nv, "%d/%d", s->lib_i + 1, s->nlib); break;
    case QK_ROWS: snprintf(name, (size_t)nn, "POOL ROW"); snprintf(val, (size_t)nv, "%d", (int)(s->pool_y / 48) + 1); break;
    case QK_COLS: snprintf(name, (size_t)nn, "POOL COL"); snprintf(val, (size_t)nv, "%d", (int)(s->pool_x / 48) + 1); break;
    case QK_SUBJ: snprintf(name, (size_t)nn, "SUBJECT"); snprintf(val, (size_t)nv, "%s", s->f_subject < 0 ? "ALL" : l->subj[s->f_subject]); break;
    case QK_NOTE: snprintf(name, (size_t)nn, "NOTE"); snprintf(val, (size_t)nv, "%s", s->f_note < 0 ? "ALL" : l->notes[s->f_note]); break;
    case QK_PMIN: snprintf(name, (size_t)nn, "MIN PITCH"); snprintf(val, (size_t)nv, "%.1f", s->f_pmin); break;
    case QK_PMAX: snprintf(name, (size_t)nn, "MAX PITCH"); snprintf(val, (size_t)nv, "%.1f", s->f_pmax); break;
    case QK_VOL: snprintf(name, (size_t)nn, "VOLUME %d", t + 1); snprintf(val, (size_t)nv, "%.1f dB", tk->gain_db); break;
    case QK_CS: snprintf(name, (size_t)nn, "START %d", t + 1); snprintf(val, (size_t)nv, "%.3f", tk->cs); break;
    case QK_CD: snprintf(name, (size_t)nn, "DUR %d", t + 1); snprintf(val, (size_t)nv, "%.3f", tk->cd); break;
    case QK_ITEM: snprintf(name, (size_t)nn, "ITEM"); snprintf(val, (size_t)nv, "%d/%d", s->remix_i + 1, l->nremix); break;
    case QK_PATTERN: snprintf(name, (size_t)nn, "PATTERN"); snprintf(val, (size_t)nv, "%d", s->pat_i + 1); break;
    case QK_ATT: snprintf(name, (size_t)nn, "ATTACK %d", t + 1); snprintf(val, (size_t)nv, "%.0f ms", tk->att); break;
    case QK_DEC: snprintf(name, (size_t)nn, "DECAY %d", t + 1); snprintf(val, (size_t)nv, "%.0f ms", tk->dec); break;
    case QK_SUS: snprintf(name, (size_t)nn, "SUSTAIN %d", t + 1); snprintf(val, (size_t)nv, "%.0f %%", tk->sus * 100); break;
    case QK_REL: snprintf(name, (size_t)nn, "RELEASE %d", t + 1); snprintf(val, (size_t)nv, "%.0f ms", tk->rel); break;
    }
}

void sl_q_turn(sl_t *s, int k, int steps) {
    int t, role = q_role(s, k, &t);
    sl_lib_t *l = s->lib;
    if (!l || !steps) return;
    sl_track_t *tk = &s->trk[t];
    switch (role) {
    case QK_LIB: sl_select_lib(s, ((s->lib_i + steps) % s->nlib + s->nlib) % s->nlib); break;
    case QK_ROWS: s->pool_y += steps * 12.0f; break;
    case QK_COLS: s->pool_x += steps * 12.0f; break;
    case QK_SUBJ: if (l->nsubj) { int v = s->f_subject + steps; s->f_subject = v < -1 ? -1 : v >= l->nsubj ? l->nsubj - 1 : v; } break;
    case QK_NOTE: { int v = s->f_note + steps; s->f_note = v < -1 ? -1 : v >= l->nnote ? l->nnote - 1 : v; } break;
    case QK_PMIN: s->f_pmin = clampf(s->f_pmin + steps * (l->pmax - l->pmin) / 100.0f, l->pmin, s->f_pmax); break;
    case QK_PMAX: s->f_pmax = clampf(s->f_pmax + steps * (l->pmax - l->pmin) / 100.0f, s->f_pmin, l->pmax); break;
    case QK_VOL: tk->gain_db = clampf(tk->gain_db + steps * 0.2f, -16.0f, 10.0f); break;
    case QK_CS: tk->cs = clampf(tk->cs + steps * 0.005f, 0.0f, tk->phrase_dur); if (tk->cs + tk->cd > tk->phrase_dur) tk->cd = tk->phrase_dur - tk->cs; break;
    case QK_CD: tk->cd = clampf(tk->cd + steps * 0.005f, 0.0f, tk->phrase_dur - tk->cs); break;
    case QK_ITEM: sl_set_remix(s, ((s->remix_i + steps) % l->nremix + l->nremix) % l->nremix, 0, 0); break;
    case QK_PATTERN: sl_pat_step(s, steps); break;
    case QK_ATT: tk->att = clampf(tk->att + steps * (tk->att < 100 ? 2.0f : 20.0f), 0.0f, 2000.0f); break;
    case QK_DEC: tk->dec = clampf(tk->dec + steps * (tk->dec < 100 ? 2.0f : 20.0f), 0.0f, 2000.0f); break;
    case QK_SUS: tk->sus = clampf(tk->sus + steps * 0.01f, 0.0f, 1.0f); break;
    case QK_REL: tk->rel = clampf(tk->rel + steps * (tk->rel < 100 ? 2.0f : 40.0f), 0.0f, 4000.0f); break;
    }
    sl_redraw(s);
}

/* ================================================================ state: "SL1;key=value;..." */
int sl_state_save(sl_t *s, char *buf, int len) {
    sl_lib_t *l = s->lib;
    if (!l) return 0;
    int n = snprintf(buf, (size_t)len, "SL1;pads=%d;lib=%s;page=%d;item=%d;si=%d;sub=%d;note=%d;pmin=%.2f;pmax=%.2f;cell=%d;px=%.0f;py=%.0f",
                     s->pad_trk, l->uid, s->page, l->nremix ? l->remix[s->remix_i].item : -1, s->samp_i, s->f_subject, s->f_note,
                     s->f_pmin, s->f_pmax, s->sel_cell, s->pool_x, s->pool_y);
    for (int t = 0; t < NTRK && n < len - 80; t++) {
        sl_track_t *k = &s->trk[t];
        char pat[NSTEP + 1];
        for (int i = 0; i < NSTEP; i++) pat[i] = k->pat[i] ? '1' : '0';
        pat[NSTEP] = 0;
        n += snprintf(buf + n, (size_t)(len - n), ";t%d=%s:%.2f:%.4f:%.4f:%d:%d:%d:%.0f:%.0f:%.3f:%.0f", t, pat, k->gain_db, k->cs, k->cd,
                      k->solo, k->mute, k->own && !l->net ? k->phrase : -1, k->att, k->dec, k->sus, k->rel);
        /* a streamed library: the lane's clip by recording and time (its pool is cut afresh each time) */
        if (l->net && n < len - 40) {
            if (s->pend[t].valid) n += snprintf(buf + n, (size_t)(len - n), ";r%d=%d:%.0f:%.0f", t, s->pend[t].item, s->pend[t].abs, s->pend[t].dur);
            else if (k->item >= 0 && k->phrase >= 0 && k->phrase < l->nphrase)
                n += snprintf(buf + n, (size_t)(len - n), ";r%d=%d:%.0f:%.0f", t, k->item, l->phrases[k->phrase].start + k->cs * 1000.0f, k->cd * 1000.0f);
        }
    }
    return n;
}

static const char *kv(const char *str, const char *key, char *out, int len) {
    char pat[32];
    snprintf(pat, sizeof pat, ";%s=", key);
    const char *p = strstr(str, pat);
    if (!p) return NULL;
    p += strlen(pat);
    int i = 0;
    while (*p && *p != ';' && i < len - 1) out[i++] = *p++;
    out[i] = 0;
    return out;
}

void sl_state_load(sl_t *s, const char *str) {
    if (strncmp(str, "SL1;", 4)) return;
    char v[200];
    if (kv(str, "lib", v, sizeof v)) {
        for (int i = 0; i < s->nlib; i++) if (!strcmp(s->libs[i].uid, v) && (!s->lib || i != s->lib_i || strcmp(s->lib->uid, v))) sl_select_lib(s, i);
    }
    sl_lib_t *l = s->lib;
    if (!l) return;
    if (kv(str, "pads", v, sizeof v)) { int x = atoi(v); s->pad_trk = x >= 0 && x < NTRK ? x : 0; }
    if (kv(str, "page", v, sizeof v)) s->page = atoi(v) == PG_REMIX ? PG_REMIX : PG_SAMPLES;
    int item = kv(str, "item", v, sizeof v) ? atoi(v) : -1, si = kv(str, "si", v, sizeof v) ? atoi(v) : 0;
    int ri = 0;
    for (int i = 0; i < l->nremix; i++) if (l->remix[i].item == item) ri = i;
    sl_set_remix(s, ri, si, 0);
    if (kv(str, "sub", v, sizeof v)) { int x = atoi(v); s->f_subject = x >= -1 && x < l->nsubj ? x : -1; }
    if (kv(str, "note", v, sizeof v)) { int x = atoi(v); s->f_note = x >= -1 && x < l->nnote ? x : -1; }
    if (kv(str, "pmin", v, sizeof v)) s->f_pmin = clampf((float)atof(v), l->pmin, l->pmax);
    if (kv(str, "pmax", v, sizeof v)) s->f_pmax = clampf((float)atof(v), s->f_pmin, l->pmax);
    if (kv(str, "cell", v, sizeof v)) { int x = atoi(v); s->sel_cell = x >= -1 && x < l->ncell ? x : -1; }
    if (kv(str, "px", v, sizeof v)) s->pool_x = (float)atof(v);
    if (kv(str, "py", v, sizeof v)) s->pool_y = (float)atof(v);
    for (int t = 0; t < NTRK; t++) {
        char key[8];
        snprintf(key, sizeof key, "t%d", t);
        if (!kv(str, key, v, sizeof v)) continue;
        sl_track_t *k = &s->trk[t];
        char pat[NSTEP + 2] = {0};
        float g, cs, cd, ea = 2, ed = 0, es = 1, er = 10;
        int so, mu, ph = -1;
        int nf = sscanf(v, "%17[01]:%f:%f:%f:%d:%d:%d:%f:%f:%f:%f", pat, &g, &cs, &cd, &so, &mu, &ph, &ea, &ed, &es, &er);
        if (nf >= 6 && strlen(pat) == NSTEP) {
            if (nf < 11) { ea = 2; ed = 0; es = 1; er = 10; }
            if (nf >= 7 && ph >= 0 && ph < l->nphrase) {   /* a clip picked from the pool for this row */
                k->own = 1; k->cell = -1; k->samp = -1; k->phrase = ph;
                k->phrase_dur = l->phrases[ph].dur / 1000.0f;
                track_clip(s, t);
            }
            k->att = clampf(ea, 0, 2000); k->dec = clampf(ed, 0, 2000); k->sus = clampf(es, 0, 1); k->rel = clampf(er, 0, 4000);
            for (int i = 0; i < NSTEP; i++) k->pat[i] = pat[i] == '1';
            k->gain_db = clampf(g, -16, 10);
            k->cs = clampf(cs, 0, k->phrase_dur);
            k->cd = clampf(cd, 0, k->phrase_dur - k->cs);
            k->solo = so != 0; k->mute = mu != 0;
        }
        snprintf(key, sizeof key, "r%d", t);
        int ri2;
        float ra, rd;
        if (l->net && kv(str, key, v, sizeof v) && sscanf(v, "%d:%f:%f", &ri2, &ra, &rd) == 3 && ri2 >= 0) {
            s->pend[t].valid = 1; s->pend[t].item = ri2; s->pend[t].abs = ra; s->pend[t].dur = rd;
        }
    }
    sl_pend_apply(s);
    sl_redraw(s);
}

/* ================================================================ patterns: factory (data/factory.txt "name<TAB>state") and the user's
 * (data/user/patterns/NNNNN.slp: a name line and a state line; data/user is kept when SAMPLELIB is updated) */
typedef struct { char name[96]; char path[700]; char state[2048]; } pat_t;
static pat_t *g_fac; static int g_nfac = -1;
static char **g_user; static int g_nuser;

static void fac_load(sl_t *s) {
    if (g_nfac >= 0) return;
    g_nfac = 0;
    char p[800];
    snprintf(p, sizeof p, "%s/factory.txt", s->data_dir);
    FILE *f = fopen(p, "r");
    if (!f) return;
    int cap = 256;
    g_fac = calloc((size_t)cap, sizeof *g_fac);
    char line[2300];
    while (g_fac && fgets(line, sizeof line, f) && g_nfac < cap) {
        char *tab = strchr(line, '\t');
        if (!tab || line[0] == '#') continue;
        *tab = 0;
        char *e = strchr(tab + 1, '\n');
        if (e) *e = 0;
        snprintf(g_fac[g_nfac].name, sizeof g_fac[g_nfac].name, "%s", line);
        snprintf(g_fac[g_nfac].state, sizeof g_fac[g_nfac].state, "%s", tab + 1);
        g_nfac++;
    }
    fclose(f);
}
static int name_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void user_scan(sl_t *s) {
    for (int i = 0; i < g_nuser; i++) free(g_user[i]);
    free(g_user);
    g_user = NULL; g_nuser = 0;
    char dir[800];
    snprintf(dir, sizeof dir, "%s/user/patterns", s->data_dir);
    DIR *d = opendir(dir);
    if (!d) return;
    int cap = 64;
    g_user = calloc((size_t)cap, sizeof(char *));
    struct dirent *de;
    while (g_user && (de = readdir(d))) {
        size_t n = strlen(de->d_name);
        if (n < 5 || strcmp(de->d_name + n - 4, ".slp")) continue;
        if (g_nuser == cap) { cap *= 2; char **nu = realloc(g_user, (size_t)cap * sizeof(char *)); if (!nu) break; g_user = nu; }
        g_user[g_nuser++] = strdup(de->d_name);
    }
    closedir(d);
    if (g_user) qsort(g_user, (size_t)g_nuser, sizeof(char *), name_cmp);
}
int sl_pat_count(sl_t *s, int *nfactory) {
    fac_load(s);
    user_scan(s);
    if (nfactory) *nfactory = g_nfac;
    return g_nfac + g_nuser;
}
static int user_read(sl_t *s, int u, char *name, int nn, char *state, int ns) {
    char p[1000];
    snprintf(p, sizeof p, "%s/user/patterns/%s", s->data_dir, g_user[u]);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    char line[2300];
    name[0] = state[0] = 0;
    if (fgets(line, sizeof line, f)) { char *e = strchr(line, '\n'); if (e) *e = 0; snprintf(name, (size_t)nn, "%s", line); }
    if (fgets(line, sizeof line, f)) { char *e = strchr(line, '\n'); if (e) *e = 0; snprintf(state, (size_t)ns, "%s", line); }
    fclose(f);
    return 0;
}
void sl_pat_name(sl_t *s, int i, char *buf, int len) {
    if (i < g_nfac) { snprintf(buf, (size_t)len, "%s", g_fac[i].name); return; }
    i -= g_nfac;
    char st[16];
    if (i < g_nuser && !user_read(s, i, buf, len, st, sizeof st)) return;
    snprintf(buf, (size_t)len, "?");
}
void sl_pat_step(sl_t *s, int dir) {
    int nf, n = sl_pat_count(s, &nf);
    if (n <= 0 || !dir) return;
    int i = s->pat_i < 0 ? (dir > 0 ? dir - 1 : n + dir) : s->pat_i + dir;
    i = ((i % n) + n) % n;
    sl_pat_load(s, i);
    char nm[100];
    sl_pat_name(s, i, nm, sizeof nm);
    sl_status(s, "PATTERN %d/%d  %.70s", i + 1, n, nm);
}
void sl_pat_load(sl_t *s, int i) {
    s->pat_i = i;
    char name[96], st[2300];
    if (i < g_nfac) { sl_state_load(s, g_fac[i].state); sl_log(s, "factory pattern %d: %s", i + 1, g_fac[i].name); return; }
    i -= g_nfac;
    if (i < g_nuser && !user_read(s, i, name, sizeof name, st, sizeof st)) { sl_state_load(s, st); sl_log(s, "your pattern: %s", name); }
}
int sl_pat_save_new(sl_t *s) {
    char dir[800];
    snprintf(dir, sizeof dir, "%s/user", s->data_dir);
    mkdir(dir, 0755);
    snprintf(dir, sizeof dir, "%s/user/patterns", s->data_dir);
    mkdir(dir, 0755);
    int num = 1;
    for (int i = 0; i < g_nuser; i++) { int x = atoi(g_user[i]); if (x >= num) num = x + 1; }
    char p[1000], st[2300], name[96];
    snprintf(p, sizeof p, "%s/%05d.slp", dir, num);
    sl_state_save(s, st, sizeof st);
    sl_lib_t *l = s->lib;
    const char *title = l && l->nremix ? l->remix[s->remix_i].title : "PATTERN";
    snprintf(name, sizeof name, "%03d  %.70s  #%d", num, title, s->samp_i + 1);
    FILE *f = fopen(p, "w");
    if (!f) { sl_log(s, "save %s: %s", p, strerror(errno)); return -1; }
    fprintf(f, "%s\n%s\n", name, st);
    fclose(f);
    sl_log(s, "saved %s", p);
    user_scan(s);
    return 0;
}
void sl_pat_delete(sl_t *s, int i) {
    i -= g_nfac;
    if (i < 0 || i >= g_nuser) return;
    char p[1000];
    snprintf(p, sizeof p, "%s/user/patterns/%s", s->data_dir, g_user[i]);
    if (remove(p)) sl_log(s, "delete %s: %s", p, strerror(errno));
    user_scan(s);
}

/* ================================================================ the engine */
static pthread_mutex_t g_one = PTHREAD_MUTEX_INITIALIZER;
static sl_t *g_active;

static void *sl_create(const char *data_dir) {
    sl_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    pthread_mutex_init(&s->log_lock, NULL);
    pthread_mutex_init(&s->lock, NULL);
    pthread_mutex_init(&s->ui_lock, NULL);
    s->scroll_last = s->scroll_val = 50.0f;
    for (int i = 0; i < QN; i++) s->q_last[i] = 50.0f;
    s->sel_cell = -1;
    s->preview_phrase = -1;
    s->step = -1;
    for (int t = 0; t < NTRK; t++) {
        sl_track_t *k = &s->trk[t];
        k->samp = k->phrase = k->item = k->cell = -1; k->gain_db = -3.0f;
        k->att = 2.0f; k->dec = 0.0f; k->sus = 1.0f; k->rel = 10.0f;   /* as before: plays its clip, short fades */
    }
    s->pick_row = -1;
    s->pat_i = -1;
    s->last_note = s->last_note_row = -1;
    if (data_dir && data_dir[0]) {
        snprintf(s->data_dir, sizeof s->data_dir, "%s", data_dir);
        snprintf(s->log_path, sizeof s->log_path, "%s/samplelib.log", data_dir);
    }
    pthread_mutex_lock(&g_one);
    int first = !g_active;
    if (first) g_active = s;
    pthread_mutex_unlock(&g_one);
    s->nlib = sl_data_names(s->data_dir, &s->libs);
    if (!first) { s->log_path[0] = 0; snprintf(s->status, sizeof s->status, "SAMPLELIB IS OPEN ON ANOTHER TRACK"); }
    else {
        FILE *f = s->log_path[0] ? fopen(s->log_path, "w") : NULL;
        if (f) fclose(f); else s->log_path[0] = 0;
        sl_log(s, "SAMPLELIB " SL_VERSION " (L'Cronx) starting; data folder %s; %d libraries", data_dir ? data_dir : "(none)", s->nlib);
        sl_net_start(s);
        sl_scan_start(s);
    }
    pthread_mutex_lock(&s->lock);
    if (s->nlib) sl_select_lib(s, 0);
    pthread_mutex_unlock(&s->lock);
    if (first) sl_screen_start(s);
    return s;
}

static void sl_destroy(void *p) {
    sl_t *s = p;
    if (!s) return;
    pthread_mutex_lock(&g_one);
    int mine = g_active == s;
    pthread_mutex_unlock(&g_one);
    s->stop = 1;
    if (mine) {
        sl_log(s, "closing");
        sl_screen_stop(s);
        for (int i = 0; i < NTRK + 1 + NPADV; i++) if (s->v[i].clip) { sl_clip_unref(s->v[i].clip); s->v[i].clip = NULL; }
        sl_scan_stop(s);
        sl_net_stop(s);
        pthread_mutex_lock(&g_one);
        g_active = NULL;
        pthread_mutex_unlock(&g_one);
    }
    sl_data_free(s->lib);
    free(s->libs);
    free(s);
}

/* ---- sound: start a track's clip (sequencer step, ▶ or pad) with its envelope.
 * The clip (start .. start + duration) is the gate: attack, decay, sustain inside it, then the release plays on past it
 * into the rest of the phrase. A held pad keeps the gate open until its note-off (never shorter than the clip). */
static void voice_start(sl_t *s, int vi, sl_clip_t *c, double from, double gate, float gain, const sl_track_t *k, int held) {
    sl_voice_t *v = &s->v[vi];
    if (!c || __atomic_load_n(&c->state, __ATOMIC_ACQUIRE) != CL_READY || c->dead) {
        if (v->clip && !v->fade) v->fade = 88;   /* nothing to play yet: let the old sound go quietly */
        return;
    }
    if (v->clip) sl_clip_unref(v->clip);
    sl_clip_ref(c);
    v->clip = c;
    v->pos = from < 0 ? 0 : from;
    v->end = c->frames;
    v->gain = gain;
    v->fade = 0;
    v->held = held;
    v->rate = 1.0;
    v->note = -1;
    v->gate_min = gate;
    v->gate_end = held ? 1e18 : gate;
    if (k) {
        v->stage = 0;
        v->env = 0;
        v->a_inc = k->att > 0.05f ? 1.0f / (k->att * 44.1f) : 1.0f;
        v->sus = k->sus;
        v->d_dec = k->dec > 0.05f ? (1.0f - k->sus) / (k->dec * 44.1f) : 1.0f;
        float rf = k->rel * 44.1f;
        v->r_dec = rf > 132 ? rf : 132;   /* frames; a release never shorter than 3 ms (no click) */
    } else {
        v->stage = 2; v->env = 1; v->sus = 1; v->r_dec = 441;   /* the preview: no envelope, a 10 ms release when let go */
    }
}
static void trigger_track(sl_t *s, int t, float vel, int held) {
    sl_track_t *k = &s->trk[t];
    sl_clip_t *c = __atomic_load_n(&k->clip, __ATOMIC_ACQUIRE);
    float g = db_gain(k->gain_db) * vel;
    double from = k->cs * 44100.0, gate = (k->cs + (k->cd > 0 ? k->cd : 0.125f)) * 44100.0;
    voice_start(s, t, c, from, gate, g, k, held);
}

/* the pads (REMIX page): the selected sample across all 64 pads, chromatically, the middle pad at its own pitch */
static void sl_midi(void *p, const uint8_t *msg, int len) {
    sl_t *s = p;
    if (!s || len < 3) return;
    int st = msg[0] & 0xF0;
    if (st != 0x90 && st != 0x80) return;
    int on = st == 0x90 && msg[2] > 0;
    if (on) { s->last_note = msg[1]; s->last_note_row = msg[1] >= 36 && msg[1] <= 99 ? s->pad_trk : -1; }
    if (s->page == PG_SAMPLES && msg[1] >= 36 && msg[1] <= 99) {   /* SAMPLES page: any pad holds the selected clip, at its pitch */
        if (on) { __atomic_add_fetch(&s->prev_pad_down, 1, __ATOMIC_RELEASE); __atomic_add_fetch(&s->prev_pad_on, 1, __ATOMIC_RELEASE); }
        else if (__atomic_load_n(&s->prev_pad_down, __ATOMIC_ACQUIRE) > 0) __atomic_sub_fetch(&s->prev_pad_down, 1, __ATOMIC_RELEASE);
        sl_redraw(s);
        return;
    }
    if (!on && __atomic_load_n(&s->prev_pad_down, __ATOMIC_ACQUIRE) > 0) __atomic_sub_fetch(&s->prev_pad_down, 1, __ATOMIC_RELEASE);
    if (on && (s->page != PG_REMIX || msg[1] < 36 || msg[1] > 99)) { sl_redraw(s); return; }
    uint32_t w = s->pad_w;
    if (w - __atomic_load_n(&s->pad_r, __ATOMIC_ACQUIRE) >= 64) return;
    s->pad_ev[w & 63].note = msg[1]; s->pad_ev[w & 63].vel = msg[2]; s->pad_ev[w & 63].on = (uint8_t)on;
    __atomic_store_n(&s->pad_w, w + 1, __ATOMIC_RELEASE);
    if (on) __atomic_add_fetch(&s->pad_hits[s->pad_trk], 1, __ATOMIC_RELEASE);
    sl_redraw(s);
}

static void pad_events(sl_t *s) {
    uint32_t r = s->pad_r, w = __atomic_load_n(&s->pad_w, __ATOMIC_ACQUIRE);
    for (; r != w; r++) {
        int note = s->pad_ev[r & 63].note, vel = s->pad_ev[r & 63].vel, on = s->pad_ev[r & 63].on;
        if (!on) {   /* note-off: that pad's sound goes into its release */
            for (int i = 0; i < NPADV; i++) {
                sl_voice_t *v = &s->v[NTRK + 1 + i];
                if (v->clip && v->note == note && v->held) { v->held = 0; v->gate_end = v->pos > v->gate_min ? v->pos : v->gate_min; }
            }
            continue;
        }
        int t = s->pad_trk;
        if (t < 0 || t >= NTRK) continue;
        sl_track_t *k = &s->trk[t];
        sl_clip_t *c = __atomic_load_n(&k->clip, __ATOMIC_ACQUIRE);
        /* a free pad voice, else the same note's, else the oldest */
        int pick = -1;
        for (int i = 0; i < NPADV && pick < 0; i++) if (!s->v[NTRK + 1 + i].clip) pick = i;
        for (int i = 0; i < NPADV && pick < 0; i++) if (s->v[NTRK + 1 + i].note == note) pick = i;
        if (pick < 0) { static int rr; pick = rr++ % NPADV; }
        int vi = NTRK + 1 + pick;
        double from = k->cs * 44100.0, gate = (k->cs + (k->cd > 0 ? k->cd : 0.125f)) * 44100.0;
        voice_start(s, vi, c, from, gate, db_gain(k->gain_db) * vel / 127.0f, k, 1);
        s->v[vi].note = note;
        s->v[vi].rate = my_exp((note - PAD_ROOT) * 0.057762265046662105);   /* 2^(semitones/12) */
    }
    __atomic_store_n(&s->pad_r, r, __ATOMIC_RELEASE);
}

static void sl_song_pos(void *p, double ppq, double bpm, int playing, int frames) {
    sl_t *s = p;
    (void)frames;
    if (!s) return;
    if (bpm > 0) s->host_bpm = bpm;
    s->host_playing = playing && ppq >= 0;
    s->host_ppq = ppq;
}

static long g_last_abs = -1;
static void sl_render(void *p, int16_t *out, int frames) {
    sl_t *s = p;
    memset(out, 0, (size_t)frames * 2 * sizeof(int16_t));
    if (!s || s != g_active) return;
    /* the preview (SAMPLES page): start it once its sound is in */
    static int seen_req;
    static int pending;
    int req = __atomic_load_n(&s->preview_req, __ATOMIC_ACQUIRE);
    if (s->preview_stop) {   /* the finger or pad let go: a 10 ms release, no click (before a new press, so a quick re-press plays) */
        s->preview_stop = 0; pending = 0;
        sl_voice_t *pv = &s->v[NTRK];
        if (pv->clip && pv->stage < 3 && !pv->fade) { pv->r_dec = 441; pv->gate_end = pv->pos; }
    }
    if (req != seen_req) { seen_req = req; pending = 1; if (s->v[NTRK].clip) s->v[NTRK].fade = 88; }
    if (pending) {
        sl_clip_t *c = __atomic_load_n(&s->preview_clip, __ATOMIC_ACQUIRE);
        if (c && __atomic_load_n(&c->state, __ATOMIC_ACQUIRE) == CL_READY) {
            if (s->v[NTRK].clip) { sl_clip_unref(s->v[NTRK].clip); s->v[NTRK].clip = NULL; }
            double pf = s->preview_from * 44100.0;
            voice_start(s, NTRK, c, pf, s->preview_len > 0 ? pf + s->preview_len * 44100.0 : 1e18, 0.8f, NULL, 0);
            s->v[NTRK].r_dec = 441;
            pending = 0;
        } else if (c && c->state == CL_FAILED) pending = 0;
    }
    /* pads and the rows' play buttons */
    static uint32_t trig_seen[NTRK];
    for (int t = 0; t < NTRK; t++) {
        uint32_t r = __atomic_load_n(&s->trig_req[t], __ATOMIC_ACQUIRE);
        if (r != trig_seen[t]) { trig_seen[t] = r; int h = s->trig_held[t]; s->trig_held[t] = 0; trigger_track(s, t, s->trig_vel[t], h); }
    }
    pad_events(s);
    double bpm = s->host_bpm > 0 ? s->host_bpm : 90.0;
    double step_frames = 44100.0 * 60.0 / bpm / 4.0;
    /* the Force's transport: Play starts the sequencer from its first step in time with the song, Stop stops it.
     * The plugin's own PLAY runs it only while the Force is stopped. */
    int host = s->host_playing;
    if (host && !s->host_was_playing) { g_last_abs = -1000000; s->seq_phase = 0; }
    if (!host && s->host_was_playing) s->seq_on = 0;
    s->host_was_playing = host;
    int seq = host || s->seq_on;
    int any_solo = 0;
    for (int t = 0; t < NTRK; t++) any_solo |= s->trk[t].solo;
    double ppq0 = s->host_ppq;
    for (int i = 0; i < frames; i++) {
        if (seq) {
            long abs_step;
            if (host) abs_step = (long)floor((ppq0 + i * bpm / 60.0 / 44100.0) * 4.0 + 1e-9);
            else { abs_step = (long)floor(s->seq_phase + 1e-9); s->seq_phase += 1.0 / step_frames; }
            if (abs_step != g_last_abs) {
                g_last_abs = abs_step;
                int st = (int)(((abs_step % NSTEP) + NSTEP) % NSTEP);
                s->step = st;
                for (int t = 0; t < NTRK; t++) {
                    sl_track_t *k = &s->trk[t];
                    if (!k->pat[st] || k->mute || (any_solo && !k->solo)) continue;
                    trigger_track(s, t, 1.0f, 0);
                }
                sl_redraw(s);
            }
        }
        float l = 0, r = 0;
        for (int vi = 0; vi < NTRK + 1 + NPADV; vi++) {
            sl_voice_t *v = &s->v[vi];
            if (!v->clip) continue;
            if (vi < NTRK && (s->trk[vi].mute || (any_solo && !s->trk[vi].solo))) { v->fade = v->fade ? v->fade : 88; }
            if (v->rate <= 0) v->rate = 1.0;
            long ip = (long)v->pos;
            if (ip >= (long)v->end || ip >= v->clip->frames) { sl_clip_unref(v->clip); v->clip = NULL; continue; }
            const int16_t *pc = v->clip->pcm;
            float g = v->gain;
            if (v->fade) { g *= v->fade / 88.0f; if (--v->fade == 0) { sl_clip_unref(v->clip); v->clip = NULL; continue; } }
            /* the envelope */
            if (v->stage < 3 && v->pos >= v->gate_end) { v->stage = 3; v->r_dec = v->env / v->r_dec; }   /* r_dec: frames -> per frame */
            switch (v->stage) {
            case 0: v->env += v->a_inc; if (v->env >= 1) { v->env = 1; v->stage = 1; } break;
            case 1: v->env -= v->d_dec; if (v->env <= v->sus) { v->env = v->sus; v->stage = 2; } break;
            case 2: break;
            default: v->env -= v->r_dec; break;
            }
            if (v->env <= 0 && v->stage >= 1 && (v->stage == 3 || v->sus <= 0)) { sl_clip_unref(v->clip); v->clip = NULL; continue; }
            g *= v->env;
            /* a 3 ms fade at the phrase's end, no click */
            double left = v->end - v->pos;
            if (left < 132) g *= (float)(left / 132.0);
            if (v->rate == 1.0) { l += pc[ip * 2] * g; r += pc[ip * 2 + 1] * g; }
            else {   /* pitched (pads): linear interpolation between frames */
                float fr = (float)(v->pos - ip);
                long ip2 = ip + 1 < v->clip->frames ? ip + 1 : ip;
                l += (pc[ip * 2] + (pc[ip2 * 2] - pc[ip * 2]) * fr) * g;
                r += (pc[ip * 2 + 1] + (pc[ip2 * 2 + 1] - pc[ip * 2 + 1]) * fr) * g;
            }
            v->pos += v->rate;
        }
        out[i * 2] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
        out[i * 2 + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
    }
    if (!seq) { s->step = -1; g_last_abs = -1; s->seq_phase = 0; }
}

/* ---- parameters: scroll (the data wheel) and k1..k16 (Q-Links), relative */
static int q_index(const char *key, const char **rest) {
    if (key[0] != 'k' || key[1] < '1' || key[1] > '9') return -1;
    char *e;
    long n = strtol(key + 1, &e, 10);
    if (n < 1 || n > QN) return -1;
    if (rest) *rest = e;
    return (int)n - 1;
}

/* ---- the track settings as plain, automatable parameters: vol1..4 (dB), start1..4 / dur1..4 (% of the phrase),
 * att1..4 / dec1..4 / rel1..4 (ms), sus1..4 (%). MPC writes them back while automation plays; a change made on SAMPLELIB's
 * own screen or with its Q-Links is reported (mpc_engine_changed), so MPC can record it. */
static const char *AK[7] = {"vol", "start", "dur", "att", "dec", "sus", "rel"};
#define NAUTO (7 * NTRK)
static float g_rep[NAUTO];     /* the value last told to / heard from MPC */
static int g_rep_ok;
static int auto_index(const char *key, const char **rest) {
    for (int a = 0; a < 7; a++) {
        size_t n = strlen(AK[a]);
        if (!strncmp(key, AK[a], n) && key[n] >= '1' && key[n] <= '0' + NTRK) { if (rest) *rest = key + n + 1; return a * NTRK + (key[n] - '1'); }
    }
    return -1;
}
static float auto_get(sl_t *s, int i) {
    sl_track_t *k = &s->trk[i % NTRK];
    float pd = k->phrase_dur > 0 ? k->phrase_dur : 1;
    switch (i / NTRK) {
    case 0: return k->gain_db;
    case 1: return k->cs / pd * 100;
    case 2: return k->cd / pd * 100;
    case 3: return k->att;
    case 4: return k->dec;
    case 5: return k->sus * 100;
    default: return k->rel;
    }
}
static void auto_set(sl_t *s, int i, float v) {
    sl_track_t *k = &s->trk[i % NTRK];
    float pd = k->phrase_dur;
    switch (i / NTRK) {
    case 0: k->gain_db = clampf(v, -16, 10); break;
    case 1: if (pd > 0) { k->cs = clampf(v, 0, 100) / 100 * pd; if (k->cs + k->cd > pd) k->cd = pd - k->cs; } break;
    case 2: if (pd > 0) k->cd = clampf(clampf(v, 0, 100) / 100 * pd, 0, pd - k->cs); break;
    case 3: k->att = clampf(v, 0, 2000); break;
    case 4: k->dec = clampf(v, 0, 2000); break;
    case 5: k->sus = clampf(v, 0, 100) / 100; break;
    default: k->rel = clampf(v, 0, 4000); break;
    }
}

static void sl_set_param(void *p, const char *key, const char *val) {
    sl_t *s = p;
    if (!s) return;
    if (!strcmp(key, "state")) { pthread_mutex_lock(&s->lock); sl_state_load(s, val); pthread_mutex_unlock(&s->lock); return; }
    const char *rest;
    float v = (float)atof(val);
    int ai = auto_index(key, &rest);
    if (ai >= 0 && !*rest) {
        pthread_mutex_lock(&s->lock);
        auto_set(s, ai, v);
        g_rep[ai] = auto_get(s, ai);
        pthread_mutex_unlock(&s->lock);
        sl_redraw(s);
        return;
    }
    int qi = q_index(key, &rest);
    if (qi >= 0 && !*rest) {
        float d = v - s->q_last[qi];
        s->q_last[qi] = v;
        if (fabsf(d) > 0.0001f && fabsf(d) < 60.0f) s->q_acc[qi] += d;
        if (v < 15.0f || v > 85.0f) { s->q_last[qi] = 50.0f; __atomic_or_fetch(&s->changed, 1u << (qi + 1), __ATOMIC_RELEASE); }
        return;
    }
    if (strcmp(key, "scroll")) return;
    float d = v - s->scroll_last;
    s->scroll_last = v;
    s->scroll_val = v;
    if (fabsf(d) > 0.0001f && fabsf(d) < 60.0f) s->scroll_acc += d;
    if (v < 15.0f || v > 85.0f) { s->scroll_val = s->scroll_last = 50.0f; __atomic_or_fetch(&s->changed, 1u, __ATOMIC_RELEASE); }
}

static int sl_get_param(void *p, const char *key, char *buf, int len) {
    sl_t *s = p;
    if (!s) return 0;
    if (!strcmp(key, "state")) {
        pthread_mutex_lock(&s->lock);
        int n = sl_state_save(s, buf, len);
        pthread_mutex_unlock(&s->lock);
        return n;
    }
    if (!strcmp(key, "scroll")) return snprintf(buf, (size_t)len, "%g", (double)s->scroll_val);
    if (!strcmp(key, "scroll_display")) return snprintf(buf, (size_t)len, "%s", s->pop ? "LIST" : s->page == PG_SAMPLES ? "CLIPS" : "PATTERN");
    if (!strcmp(key, "qmap")) return snprintf(buf, (size_t)len, "%d", s->qmap_val);
    const char *rest;
    int ai = auto_index(key, &rest);
    if (ai >= 0) {
        float v = auto_get(s, ai);
        if (!*rest) return snprintf(buf, (size_t)len, "%g", (double)v);
        if (!strcmp(rest, "_display")) {
            sl_track_t *k = &s->trk[ai % NTRK];
            switch (ai / NTRK) {
            case 0: return snprintf(buf, (size_t)len, "%.1f dB", (double)v);
            case 1: return snprintf(buf, (size_t)len, "%.3f s", (double)k->cs);
            case 2: return snprintf(buf, (size_t)len, "%.3f s", (double)k->cd);
            case 5: return snprintf(buf, (size_t)len, "%.0f %%", (double)v);
            default: return snprintf(buf, (size_t)len, "%.0f ms", (double)v);
            }
        }
        return 0;
    }
    int qi = q_index(key, &rest);
    if (qi < 0) return 0;
    if (!*rest) return snprintf(buf, (size_t)len, "%g", (double)s->q_last[qi]);
    char nm[48], vl[48];
    pthread_mutex_lock(&s->lock);
    sl_q_names(s, qi, nm, sizeof nm, vl, sizeof vl);
    pthread_mutex_unlock(&s->lock);
    if (!strcmp(rest, "_name")) return snprintf(buf, (size_t)len, "%s", nm);
    if (!strcmp(rest, "_display")) return snprintf(buf, (size_t)len, "%s", vl);
    return 0;
}

int mpc_engine_changed(void *p, char *key, int len) {
    sl_t *s = p;
    if (!s) return 0;
    /* the track settings: report what changed on SAMPLELIB's side since MPC last heard */
    if (!g_rep_ok) { for (int i = 0; i < NAUTO; i++) g_rep[i] = auto_get(s, i); g_rep_ok = 1; }
    for (int i = 0; i < NAUTO; i++) {
        float v = auto_get(s, i);
        if (fabsf(v - g_rep[i]) > 0.0005f) { g_rep[i] = v; snprintf(key, (size_t)len, "%s%d", AK[i / NTRK], i % NTRK + 1); return 1; }
    }
    unsigned c = __atomic_load_n(&s->changed, __ATOMIC_ACQUIRE);
    if (!c) return 0;
    int b = __builtin_ctz(c);
    __atomic_and_fetch(&s->changed, ~(1u << b), __ATOMIC_ACQ_REL);
    if (b == 0) snprintf(key, (size_t)len, "scroll");
    else if (b <= QN) snprintf(key, (size_t)len, "k%d", b);
    else snprintf(key, (size_t)len, "qmap");
    return 1;
}

static const mpc_engine_t ENGINE = {sl_create, sl_destroy, sl_midi, sl_set_param, sl_get_param, sl_render, NULL, sl_song_pos};
const mpc_engine_t *mpc_engine(void) { return &ENGINE; }
