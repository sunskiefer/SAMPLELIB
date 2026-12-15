/* SAMPLELIB (L'Cronx): the bundled Citizen DJ data (data/libs, made by tools/make_data.py from the site's own JSON files).
 * One text file per library, one record per line, fields split by tabs:
 *   T title | C cols rows | S subject | N note | I title year contributors subjects url | P file start dur |
 *   A item start dur phrase | R item title samples | G item start dur pitch note brightness phrase
 * A streamed library (data/libs/<uid>.txt with a K line) holds only its recording list, or how to fetch it:
 *   T title | K net | Q catalog argument | S subject | I title year contributors subjects page-url audio-url
 * Its pool starts empty: the scanner (sl_scan.c) cuts the recordings into clips on the Force and fills it. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "samplelib.h"

static char *read_file(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (b) { b[n] = 0; if (len) *len = n; }
    return b;
}

int sl_data_names(const char *dir, sl_libname_t **out) {
    char p[800];
    snprintf(p, sizeof p, "%s/libs/collections.txt", dir);
    char *b = read_file(p, NULL);
    *out = NULL;
    if (!b) return 0;
    int cap = 64, n = 0;
    sl_libname_t *l = calloc((size_t)cap, sizeof *l);
    for (char *line = strtok(b, "\n"); line && l; line = strtok(NULL, "\n")) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = 0;
        if (n == cap) break;
        snprintf(l[n].uid, sizeof l[n].uid, "%s", line);
        snprintf(l[n].title, sizeof l[n].title, "%s", tab + 1);
        n++;
    }
    free(b);
    *out = l;
    return n;
}

/* split a line in place at tabs: up to max fields */
static int fields(char *line, char **f, int max) {
    int n = 0;
    f[n++] = line;
    for (char *c = line; *c && n < max; c++)
        if (*c == '\t') { *c = 0; f[n++] = c + 1; }
    return n;
}

sl_lib_t *sl_data_load(const char *dir, const char *uid) {
    char p[800];
    snprintf(p, sizeof p, "%s/libs/%s.txt", dir, uid);
    long len = 0;
    char *b = read_file(p, &len);
    if (!b) return NULL;
    sl_lib_t *l = calloc(1, sizeof *l);
    if (!l) { free(b); return NULL; }
    l->blob = b;
    snprintf(l->uid, sizeof l->uid, "%s", uid);
    /* count the records first */
    int cnt[128] = {0};
    for (char *c = b; c < b + len; ) {
        cnt[(unsigned char)*c & 127]++;
        char *e = strchr(c, '\n');
        if (!e) break;
        c = e + 1;
    }
    l->subj = calloc((size_t)cnt['S'] + 1, sizeof(char *));
    l->items = calloc((size_t)cnt['I'] + 1, sizeof(sl_item_t));
    l->phrases = calloc((size_t)cnt['P'] + 1, sizeof(sl_phrase_t));
    l->samps = calloc((size_t)cnt['A'] + 1, sizeof(sl_sample_t));
    l->remix = calloc((size_t)cnt['R'] + 1, sizeof(sl_remix_t));
    l->cells = calloc((size_t)cnt['G'] + 1, sizeof(sl_cell_t));
    if (!l->subj || !l->items || !l->phrases || !l->samps || !l->remix || !l->cells) { sl_data_free(l); return NULL; }
    if (cnt['K']) {   /* a streamed library: room for a full pool, filled later */
        l->net = 1;
        l->cap_item = cnt['I'] > 0 ? cnt['I'] : 8000;
        l->cap_remix = l->cap_item;
        free(l->items); free(l->phrases); free(l->samps); free(l->remix); free(l->cells);
        l->items = calloc((size_t)l->cap_item + 1, sizeof(sl_item_t));
        l->phrases = calloc(4096 + 1, sizeof(sl_phrase_t));
        l->samps = calloc(4096 + 1, sizeof(sl_sample_t));
        l->remix = calloc((size_t)l->cap_remix + 1, sizeof(sl_remix_t));
        l->cells = calloc(4096 + 1, sizeof(sl_cell_t));
        if (!l->items || !l->phrases || !l->samps || !l->remix || !l->cells) { sl_data_free(l); return NULL; }
    }
    l->pmin = 1e9f; l->pmax = -1e9f;
    char *f[9];
    for (char *line = b; line && *line; ) {
        char *e = strchr(line, '\n');
        if (e) *e = 0;
        int nf = fields(line, f, 9);
        switch (line[0]) {
        case 'T': if (nf >= 2) snprintf(l->title, sizeof l->title, "%s", f[1]); break;
        case 'C': if (nf >= 3) { l->cols = atoi(f[1]); l->rows = atoi(f[2]); } break;
        case 'Q': if (nf >= 3) { snprintf(l->catalog, sizeof l->catalog, "%s", f[1]); snprintf(l->catarg, sizeof l->catarg, "%s", f[2]); } break;
        case 'S': if (nf >= 2) l->subj[l->nsubj++] = f[1]; break;
        case 'N': if (nf >= 2 && l->nnote < 12) snprintf(l->notes[l->nnote++], 4, "%s", f[1]); break;
        case 'I':
            if (nf >= 6) {
                sl_item_t *it = &l->items[l->nitem++];
                it->title = f[1]; it->year = f[2]; it->contrib = f[3]; it->url = f[5];
                it->audio = nf >= 7 ? f[6] : NULL;
                int ns = 0;
                for (char *c = f[4]; *c; c++) if (*c == ',') ns++;
                if (f[4][0]) ns++;
                it->subs = calloc((size_t)ns + 1, sizeof(short));
                char *c = f[4];
                while (it->subs && *c && it->nsub < ns) { it->subs[it->nsub++] = (short)strtol(c, &c, 10); if (*c == ',') c++; }
            }
            break;
        case 'P':
            if (nf >= 4) { sl_phrase_t *ph = &l->phrases[l->nphrase++]; ph->file = f[1]; ph->start = atoi(f[2]); ph->dur = atoi(f[3]); }
            break;
        case 'A':
            if (nf >= 5) { sl_sample_t *sa = &l->samps[l->nsamp++]; sa->item = atoi(f[1]); sa->start = atoi(f[2]); sa->dur = atoi(f[3]); sa->phrase = atoi(f[4]); }
            break;
        case 'R':
            if (nf >= 4) {
                sl_remix_t *r = &l->remix[l->nremix];
                r->item = atoi(f[1]); r->title = f[2];
                int ns = 1;
                for (char *c = f[3]; *c; c++) if (*c == ',') ns++;
                r->samp = calloc((size_t)ns, sizeof(int));
                char *c = f[3];
                while (r->samp && *c && r->n < ns) { r->samp[r->n++] = (int)strtol(c, &c, 10); if (*c == ',') c++; }
                if (r->n > 1) l->nremix++;
                else { free(r->samp); r->samp = NULL; r->n = 0; }
            }
            break;
        case 'G':
            if (nf >= 8) {
                sl_cell_t *ce = &l->cells[l->ncell++];
                ce->item = atoi(f[1]); ce->start = atoi(f[2]); ce->dur = atoi(f[3]); ce->pitch = (float)atof(f[4]);
                ce->note = (uint8_t)atoi(f[5]); ce->bright = (uint8_t)atoi(f[6]); ce->phrase = atoi(f[7]);
                if (ce->pitch < l->pmin) l->pmin = ce->pitch;
                if (ce->pitch > l->pmax) l->pmax = ce->pitch;
            }
            break;
        }
        line = e ? e + 1 : NULL;
    }
    if (l->net) {
        l->cols = l->rows = 64;
        l->ncell = 4096;   /* the grid; cells 0..nfill-1 hold clips, the rest are empty until the scanner fills them */
        for (int i = 0; i < 4096; i++) { l->cells[i].item = -1; l->cells[i].phrase = -1; }
        static const char *NN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        l->nnote = 12;
        for (int i = 0; i < 12; i++) snprintf(l->notes[i], 4, "%s", NN[i]);
        l->pmin = 50; l->pmax = 2000;
        l->cat_state = l->catalog[0] ? 0 : 1;
        return l;
    }
    if (l->cols <= 0 || l->rows <= 0 || l->ncell < l->cols * l->rows) { sl_data_free(l); return NULL; }
    if (l->pmin > l->pmax) { l->pmin = 0; l->pmax = 100; }
    return l;
}

void sl_data_free(sl_lib_t *l) {
    if (!l) return;
    for (int i = 0; l->items && i < l->nitem; i++) free(l->items[i].subs);
    for (int i = 0; l->remix && i < l->nremix + 1; i++) free(l->remix[i].samp);
    for (int i = 0; l->own && i < l->nown; i++) free(l->own[i]);
    free(l->own); free(l->order);
    free(l->subj); free(l->items); free(l->phrases); free(l->samps); free(l->remix); free(l->cells); free(l->blob);
    free(l);
}
