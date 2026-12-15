/* SAMPLELIB (L'Cronx): the streamed libraries' scanner.
 * A streamed library has no Citizen DJ data: only a list of recordings (bundled, or read from the archive that holds them).
 * This thread reads that list, then streams one recording at a time from its archive, cuts it into clips the way Citizen
 * DJ's own tools do it (onsets in the sound's strength, each clip up to the next onset), measures each clip's pitch and
 * strength, and adds the clips to the pool, a remix item and its phrases. Nothing is written to any drive: the recording
 * is dropped once it is cut, and a clip that is played streams its stretch of the recording again (sl_net.c).
 *
 * Lists read on the Force:
 *   jukebox <subject>   the Library of Congress National Jukebox data package (data.labs.loc.gov/jukebox: recordings
 *                       1900-1922, public domain since 2022): manifest.json (cols/rows: item_id, object_key) and
 *                       metadata.json (Id, Title, Date, Subjects, Contributors)
 *   iowa <pages>        the University of Iowa Musical Instrument Samples pages (theremin.music.uiowa.edu): their
 *                       .aif/.aiff links (scales played note by note)
 *   nasa <page>         NASA's historical sounds page (www.nasa.gov/historical-sounds/): its .mp3 links */
#define _GNU_SOURCE
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "samplelib.h"

#define RATE 11025          /* the analysis rate */
#define HOP 110             /* 10 ms */
#define MAX_REC_S 360.0     /* the first 6 minutes of a recording are cut */
#define CLIPS_PER_REC 40

typedef struct { sl_t *s; pthread_t th; int started; } scan_t;

static void msleep(int ms) { struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L}; nanosleep(&ts, NULL); }

/* a string the library keeps (freed with it); s->lock held */
static char *own(sl_lib_t *l, const char *str) {
    if (l->nown == l->capown) {
        int nc = l->capown ? l->capown * 2 : 1024;
        char **no = realloc(l->own, (size_t)nc * sizeof(char *));
        if (!no) return NULL;
        l->own = no; l->capown = nc;
    }
    char *d = strdup(str ? str : "");
    if (d) l->own[l->nown++] = d;
    return d;
}

static __thread unsigned g_gen;   /* the library generation this pass works for */
static int still(sl_t *s, sl_lib_t *l) { return s->lib == l && s->lib_gen == g_gen; }
static void set_msg(sl_t *s, sl_lib_t *l, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void set_msg(sl_t *s, sl_lib_t *l, const char *fmt, ...) {
    char t[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&s->lock);
    if (still(s, l)) snprintf(l->scan_msg, sizeof l->scan_msg, "%s", t);
    pthread_mutex_unlock(&s->lock);
    sl_redraw(s);
}

int sl_lib_phrase(sl_lib_t *l, const char *audio, int start_ms) {
    if (!l || !l->net || l->nphrase >= 4096 || strlen(audio) > 600) return -1;
    char f[700];
    snprintf(f, sizeof f, "%s#%d#%d", audio, start_ms, 30000);
    for (int i = 0; i < l->nphrase; i++) if (l->phrases[i].file && !strcmp(l->phrases[i].file, f)) return i;
    int ph = l->nphrase;
    l->phrases[ph].file = own(l, f);
    if (!l->phrases[ph].file) return -1;
    l->phrases[ph].start = start_ms;
    l->phrases[ph].dur = 30000;
    l->nphrase++;
    return ph;
}

/* ================================================================ a list read on the Force */
typedef struct { char *title, *year, *contrib, *page, *audio, *subj; } rec_t;
typedef struct { rec_t *r; int n, cap; } recs_t;
static void recs_add(recs_t *v, const char *title, const char *year, const char *contrib, const char *page, const char *audio, const char *subj) {
    if (v->n == v->cap) {
        int nc = v->cap ? v->cap * 2 : 256;
        rec_t *nr = realloc(v->r, (size_t)nc * sizeof *nr);
        if (!nr) return;
        v->r = nr; v->cap = nc;
    }
    rec_t *r = &v->r[v->n++];
    r->title = strdup(title ? title : ""); r->year = strdup(year ? year : ""); r->contrib = strdup(contrib ? contrib : "");
    r->page = strdup(page ? page : ""); r->audio = strdup(audio ? audio : ""); r->subj = strdup(subj ? subj : "");
}
static void recs_free(recs_t *v) {
    for (int i = 0; i < v->n; i++) { free(v->r[i].title); free(v->r[i].year); free(v->r[i].contrib); free(v->r[i].page); free(v->r[i].audio); free(v->r[i].subj); }
    free(v->r);
}

/* ---- a small JSON reader (the jukebox package's files): nodes in one array, strings unescaped in place */
enum { J_NULL, J_STR, J_NUM, J_OBJ, J_ARR, J_BOOL };
typedef struct { int type, first, next; char *s; } jn_t;
typedef struct { jn_t *n; int nn, cap; char *p, *end; int bad; } jp_t;
static int jnew(jp_t *j, int type) {
    if (j->nn == j->cap) {
        int nc = j->cap ? j->cap * 2 : 1 << 16;
        jn_t *no = realloc(j->n, (size_t)nc * sizeof *no);
        if (!no) { j->bad = 1; return -1; }
        j->n = no; j->cap = nc;
    }
    jn_t *x = &j->n[j->nn];
    x->type = type; x->first = x->next = -1; x->s = NULL;
    return j->nn++;
}
static void jws(jp_t *j) { while (j->p < j->end && (*j->p == ' ' || *j->p == '\n' || *j->p == '\r' || *j->p == '\t')) j->p++; }
static char *jstr(jp_t *j) {   /* at the opening quote; unescapes into the same bytes */
    char *o = ++j->p, *start = o;
    while (j->p < j->end && *j->p != '"') {
        if (*j->p == '\\' && j->p + 1 < j->end) {
            j->p++;
            char c = *j->p++;
            if (c == 'n') *o++ = ' ';
            else if (c == 't') *o++ = ' ';
            else if (c == 'u' && j->p + 4 <= j->end) {
                unsigned v = (unsigned)strtoul((char[5]){j->p[0], j->p[1], j->p[2], j->p[3], 0}, NULL, 16);
                j->p += 4;
                if (v < 0x80) *o++ = (char)v;
                else if (v < 0x800) { *o++ = (char)(0xC0 | v >> 6); *o++ = (char)(0x80 | (v & 63)); }
                else { *o++ = (char)(0xE0 | v >> 12); *o++ = (char)(0x80 | (v >> 6 & 63)); *o++ = (char)(0x80 | (v & 63)); }
            } else *o++ = c;
        } else *o++ = *j->p++;
    }
    if (j->p < j->end) j->p++;
    *o = 0;   /* o <= the closing quote's place: safe */
    return start;
}
static int jval(jp_t *j, int depth) {
    jws(j);
    if (j->p >= j->end || depth > 40) { j->bad = 1; return -1; }
    char c = *j->p;
    if (c == '{' || c == '[') {
        int me = jnew(j, c == '{' ? J_OBJ : J_ARR), last = -1;
        if (me < 0) return -1;
        j->p++;
        for (;;) {
            jws(j);
            if (j->p >= j->end) { j->bad = 1; return me; }
            if (*j->p == '}' || *j->p == ']') { j->p++; return me; }
            if (*j->p == ',') { j->p++; continue; }
            char *key = NULL;
            if (c == '{') {
                if (*j->p != '"') { j->bad = 1; return me; }
                key = jstr(j);
                jws(j);
                if (j->p < j->end && *j->p == ':') j->p++;
            }
            int ch = jval(j, depth + 1);
            if (ch < 0 || j->bad) return me;
            if (key) {   /* an object member: a J_STR key node whose first child is the value */
                int k = jnew(j, J_STR);
                if (k < 0) return me;
                j->n[k].s = key; j->n[k].first = ch;
                ch = k;
            }
            if (last < 0) j->n[me].first = ch; else j->n[last].next = ch;
            last = ch;
        }
    }
    if (c == '"') { int me = jnew(j, J_STR); if (me >= 0) j->n[me].s = jstr(j); return me; }
    int me = jnew(j, (c == 't' || c == 'f') ? J_BOOL : (c == 'n') ? J_NULL : J_NUM);
    char *st = j->p;
    while (j->p < j->end && *j->p != ',' && *j->p != '}' && *j->p != ']' && *j->p != ' ' && *j->p != '\n' && *j->p != '\r') j->p++;
    if (me >= 0) { j->n[me].s = st; }
    return me;
}
static int jget(jp_t *j, int obj, const char *key) {   /* an object's member value, by key (case-insensitive) */
    if (obj < 0 || j->n[obj].type != J_OBJ) return -1;
    for (int k = j->n[obj].first; k >= 0; k = j->n[k].next) if (j->n[k].s && !strcasecmp(j->n[k].s, key)) return j->n[k].first;
    return -1;
}
/* a value as text: a string, a number (copied up to its end), or a list's strings joined with ", " */
static void jtext(jp_t *j, int v, char *out, size_t len) {
    out[0] = 0;
    if (v < 0) return;
    if (j->n[v].type == J_STR) { snprintf(out, len, "%s", j->n[v].s); return; }
    if (j->n[v].type == J_NUM) { size_t i = 0; const char *p = j->n[v].s; while (p[i] && strchr("0123456789.-+eE", p[i]) && i + 1 < len) { out[i] = p[i]; i++; } out[i] = 0; return; }
    if (j->n[v].type == J_ARR) {
        size_t o = 0;
        for (int k = j->n[v].first; k >= 0 && o + 4 < len; k = j->n[k].next) {
            if (j->n[k].type != J_STR) continue;
            o += (size_t)snprintf(out + o, len - o, "%s%s", o ? ", " : "", j->n[k].s);
        }
    }
}
static int jhas(jp_t *j, int v, const char *want) {   /* a string or a list of strings holds `want` */
    if (v < 0) return 0;
    if (j->n[v].type == J_STR) return !strcasecmp(j->n[v].s, want);
    if (j->n[v].type == J_ARR) for (int k = j->n[v].first; k >= 0; k = j->n[k].next) if (j->n[k].type == J_STR && !strcasecmp(j->n[k].s, want)) return 1;
    return 0;
}
static void item_key(const char *id, char *out, size_t len) {   /* "http://www.loc.gov/item/jukebox-24249/" -> "jukebox-24249" */
    const char *p = strstr(id, "/item/");
    p = p ? p + 6 : id;
    size_t i = 0;
    while (p[i] && p[i] != '/' && i + 1 < len) { out[i] = p[i]; i++; }
    out[i] = 0;
}

static int cat_jukebox(sl_t *s, sl_lib_t *l, const char *subject, recs_t *out) {
    uint8_t *mb = NULL, *db = NULL;
    size_t ml = 0, dl = 0;
    set_msg(s, l, "READING THE LIBRARY OF CONGRESS FILE LIST");
    if (sl_net_get(s, "https://data.labs.loc.gov/jukebox/manifest.json", &mb, &ml, 180)) return -1;
    set_msg(s, l, "READING THE LIBRARY OF CONGRESS RECORDING LIST");
    if (sl_net_get(s, "https://data.labs.loc.gov/jukebox/metadata.json", &db, &dl, 300)) { free(mb); return -1; }
    jp_t jm = {0}, jd = {0};
    jm.p = (char *)mb; jm.end = (char *)mb + ml;
    jd.p = (char *)db; jd.end = (char *)db + dl;
    int rm = jval(&jm, 0), rd = jval(&jd, 0);
    int found = 0;
    if (rm >= 0 && rd >= 0 && !jm.bad) {
        int cols = jget(&jm, rm, "cols"), rows = jget(&jm, rm, "rows");
        int ci = -1, ck = -1, k = 0;
        for (int c = cols >= 0 ? jm.n[cols].first : -1; c >= 0; c = jm.n[c].next, k++) {
            if (jm.n[c].type != J_STR) continue;
            if (!strcasecmp(jm.n[c].s, "item_id")) ci = k;
            if (!strcasecmp(jm.n[c].s, "object_key")) ck = k;
        }
        int nrow = 0;
        for (int r = rows >= 0 ? jm.n[rows].first : -1; r >= 0; r = jm.n[r].next) nrow++;
        char (*keys)[64] = calloc((size_t)nrow + 1, 64);
        char **urls = calloc((size_t)nrow + 1, sizeof(char *));
        int nr = 0;
        for (int r = rows >= 0 ? jm.n[rows].first : -1; r >= 0 && keys && urls && ci >= 0 && ck >= 0; r = jm.n[r].next) {
            int kk = 0, vi = -1, vk = -1;
            for (int c = jm.n[r].first; c >= 0; c = jm.n[c].next, kk++) { if (kk == ci) vi = c; if (kk == ck) vk = c; }
            if (vi < 0 || vk < 0 || jm.n[vi].type != J_STR || jm.n[vk].type != J_STR) continue;
            if (!strstr(jm.n[vk].s, ".mp3")) continue;
            item_key(jm.n[vi].s, keys[nr], 64);
            urls[nr] = jm.n[vk].s;
            nr++;
        }
        /* the recordings with the subject, joined to their files */
        int arr = jd.n[rd].type == J_ARR ? rd : -1;
        for (int o = arr >= 0 ? jd.n[arr].first : -1; o >= 0 && keys; o = jd.n[o].next) {
            if (!jhas(&jd, jget(&jd, o, "Subjects"), subject)) continue;
            char id[300], key[64], title[300], date[40], contrib[300], page[300];
            jtext(&jd, jget(&jd, o, "Id"), id, sizeof id);
            item_key(id, key, sizeof key);
            int hit = -1;
            for (int i = 0; i < nr && hit < 0; i++) if (!strcmp(keys[i], key)) hit = i;
            if (hit < 0) continue;
            jtext(&jd, jget(&jd, o, "Title"), title, sizeof title);
            jtext(&jd, jget(&jd, o, "Date"), date, sizeof date);
            jtext(&jd, jget(&jd, o, "Contributors"), contrib, sizeof contrib);
            snprintf(page, sizeof page, "%s", id);
            char url[700];
            snprintf(url, sizeof url, "%s%s", strncmp(urls[hit], "http", 4) ? "https://" : "", urls[hit]);
            date[4] = 0;
            recs_add(out, title, date, contrib, page, url, subject);
            found++;
        }
        free(keys); free(urls);
    }
    sl_log(s, "scan: jukebox \"%s\": %d recordings (manifest %zu bytes, metadata %zu bytes)", subject, found, ml, dl);
    free(jm.n); free(jd.n); free(mb); free(db);
    return found ? 0 : -1;
}

/* every href="..." ending in one of the extensions, resolved against the page */
static void links(const char *html, const char *page, const char *const *ext, int next, void (*fn)(void *, const char *), void *ud) {
    const char *p = html;
    char host[300];
    const char *h3 = strchr(page + 8, '/');
    snprintf(host, sizeof host, "%.*s", h3 ? (int)(h3 - page) : (int)strlen(page), page);
    char dir[600];
    snprintf(dir, sizeof dir, "%s", page);
    char *slash = strrchr(dir, '/');
    if (slash && slash > dir + 8) slash[1] = 0;
    while ((p = strcasestr(p, "href")) != NULL) {
        p += 4;
        while (*p == ' ') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ') p++;
        char q = *p;
        if (q != '"' && q != '\'') continue;
        const char *e = strchr(p + 1, q);
        if (!e || e - p > 600) continue;
        char raw[640];
        snprintf(raw, sizeof raw, "%.*s", (int)(e - p - 1), p + 1);
        p = e;
        char *amp;
        while ((amp = strstr(raw, "&amp;")) != NULL) memmove(amp + 1, amp + 5, strlen(amp + 5) + 1);
        size_t rl = strlen(raw);
        int ok = 0;
        for (int i = 0; i < next; i++) { size_t el = strlen(ext[i]); if (rl > el && !strcasecmp(raw + rl - el, ext[i])) ok = 1; }
        if (!ok) continue;
        char abs_[1000];
        if (!strncmp(raw, "http", 4)) snprintf(abs_, sizeof abs_, "%s", raw);
        else if (raw[0] == '/') snprintf(abs_, sizeof abs_, "%s%s", host, raw);
        else snprintf(abs_, sizeof abs_, "%s%s", dir, raw);
        fn(ud, abs_);
    }
}
static void base_name(const char *url, char *out, size_t len) {
    const char *b = strrchr(url, '/');
    b = b ? b + 1 : url;
    snprintf(out, len, "%s", b);
    char *dot = strrchr(out, '.');
    if (dot) *dot = 0;
    for (char *c = out; *c; c++) if (*c == '_') *c = ' ';
    char *pc;   /* %20 -> space */
    while ((pc = strstr(out, "%20")) != NULL) { *pc = ' '; memmove(pc + 1, pc + 3, strlen(pc + 3) + 1); }
}

typedef struct { recs_t *out; const char *page, *subj, *contrib; char **seen; int nseen; } lk_t;
static int seen_add(lk_t *k, const char *u) {
    for (int i = 0; i < k->nseen; i++) if (!strcmp(k->seen[i], u)) return 0;
    char **ns = realloc(k->seen, (size_t)(k->nseen + 1) * sizeof(char *));
    if (!ns) return 0;
    k->seen = ns;
    k->seen[k->nseen++] = strdup(u);
    return 1;
}
static void iowa_link(void *ud, const char *u) {
    lk_t *k = ud;
    if (!seen_add(k, u)) return;
    char t[200];
    base_name(u, t, sizeof t);
    recs_add(k->out, t, "", k->contrib, k->page, u, k->subj);
}
static int cat_iowa(sl_t *s, sl_lib_t *l, const char *pages, recs_t *out) {
    char list[600];
    snprintf(list, sizeof list, "%s", pages);
    lk_t k = {0};
    k.out = out;
    k.contrib = "University of Iowa Electronic Music Studios (Lawrence Fritts)";
    int npage = 0;
    for (char *pg = strtok(list, " "); pg; pg = strtok(NULL, " ")) {
        char url[300], subj[80];
        snprintf(url, sizeof url, "https://theremin.music.uiowa.edu/%s", pg);
        snprintf(subj, sizeof subj, "%s", pg);
        char *dot = strrchr(subj, '.');
        if (dot) *dot = 0;
        if (!strncasecmp(subj, "MIS", 3)) memmove(subj, subj + 3, strlen(subj + 3) + 1);
        for (char *c = subj; *c; c++) *c = (char)toupper((unsigned char)*c);
        set_msg(s, l, "READING THE IOWA PAGE %s", subj);
        uint8_t *b = NULL;
        size_t n = 0;
        if (sl_net_get(s, url, &b, &n, 60)) continue;
        char *html = realloc(b, n + 1);
        if (!html) { free(b); continue; }
        html[n] = 0;
        k.page = url; k.subj = subj;
        static const char *const EXT[] = {".aif", ".aiff"};
        links(html, url, EXT, 2, iowa_link, &k);
        free(html);
        npage++;
        msleep(1000);   /* one page a second */
    }
    for (int i = 0; i < k.nseen; i++) free(k.seen[i]);
    free(k.seen);
    sl_log(s, "scan: iowa: %d pages, %d recordings", npage, out->n);
    return out->n ? 0 : -1;
}

static void nasa_link(void *ud, const char *u) {
    lk_t *k = ud;
    if (!seen_add(k, u)) return;
    char t[200], c[200];
    base_name(u, t, sizeof t);
    const char *m = strstr(t, "main ");   /* "640148main APU20Shutdown" -> "APU Shutdown" */
    snprintf(c, sizeof c, "%s", m ? m + 5 : t);
    size_t o = 0;
    for (size_t i = 0; c[i] && o + 1 < sizeof t; i++) {
        if (c[i] == '2' && c[i + 1] == '0' && i > 0 && isalpha((unsigned char)c[i - 1])) { t[o++] = ' '; i++; continue; }
        t[o++] = c[i];
    }
    t[o] = 0;
    recs_add(k->out, t, "", "NASA", k->page, u, "NASA");
}
static int cat_nasa(sl_t *s, sl_lib_t *l, const char *page, recs_t *out) {
    set_msg(s, l, "READING NASA'S SOUND PAGE");
    uint8_t *b = NULL;
    size_t n = 0;
    if (sl_net_get(s, page, &b, &n, 60)) return -1;
    char *html = realloc(b, n + 1);
    if (!html) { free(b); return -1; }
    html[n] = 0;
    lk_t k = {0};
    k.out = out; k.page = page;
    static const char *const EXT[] = {".mp3"};
    links(html, page, EXT, 1, nasa_link, &k);
    for (int i = 0; i < k.nseen; i++) free(k.seen[i]);
    free(k.seen);
    free(html);
    sl_log(s, "scan: nasa: %d recordings", out->n);
    return out->n ? 0 : -1;
}

/* the list into the library (s->lock held, s->lib == l) */
static void cat_publish(sl_lib_t *l, recs_t *v) {
    int ns = 0;
    char **sj = calloc((size_t)v->n + 1, sizeof(char *));
    int n = v->n < l->cap_item ? v->n : l->cap_item;
    for (int i = 0; i < n && sj; i++) {
        rec_t *r = &v->r[i];
        int si = -1;
        for (int k = 0; k < ns && si < 0; k++) if (!strcmp(sj[k], r->subj)) si = k;
        if (si < 0 && r->subj[0]) { si = ns; sj[ns++] = own(l, r->subj); }
        sl_item_t *it = &l->items[i];
        it->title = own(l, r->title); it->year = own(l, r->year); it->contrib = own(l, r->contrib);
        it->url = own(l, r->page); it->audio = own(l, r->audio);
        it->subs = si >= 0 ? calloc(1, sizeof(short)) : NULL;
        if (it->subs) { it->subs[0] = (short)si; it->nsub = 1; }
    }
    if (sj) { free(l->subj); l->subj = sj; l->nsubj = ns; }
    l->nitem = n;
}

/* ================================================================ cutting one recording */
typedef struct { int start, dur; float pitch, strength; int bright; } clip_t;
static float clip_pitch(const int16_t *x, long n, long at) {   /* autocorrelation over 1024 samples */
    const int W = 1024;
    if (at < 0 || at + W + 230 > n) return 0;
    const int16_t *p = x + at;
    double e0 = 0;
    for (int i = 0; i < W; i++) e0 += (double)p[i] * p[i];
    if (e0 < 1e6) return 0;
    double r[221];
    double rmax = 0;
    for (int lag = 6; lag <= 220; lag++) {
        double c = 0, e1 = 0;
        for (int i = 0; i < W; i++) { c += (double)p[i] * p[i + lag]; e1 += (double)p[i + lag] * p[i + lag]; }
        r[lag] = c / sqrt(e0 * e1 + 1);
        if (r[lag] > rmax) rmax = r[lag];
    }
    if (rmax < 0.55) return 0;
    /* the shortest period that is nearly as strong as the best (longer ones are its multiples) */
    for (int lag = 7; lag < 220; lag++)
        if (r[lag] >= 0.9 * rmax && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1]) {
            double a0 = r[lag - 1], a1 = r[lag], a2 = r[lag + 1], d = a0 - 2 * a1 + a2;
            double fl = lag + (d < 0 ? 0.5 * (a0 - a2) / d : 0);   /* between samples */
            return (float)(RATE / fl);
        }
    return 0;
}
static int cmp_strength(const void *a, const void *b) { float d = ((const clip_t *)b)->strength - ((const clip_t *)a)->strength; return d > 0 ? 1 : d < 0 ? -1 : 0; }
static int cmp_start(const void *a, const void *b) { return ((const clip_t *)a)->start - ((const clip_t *)b)->start; }

static int cut(const int16_t *x, long n, clip_t *out, int maxc) {
    long nh = n / HOP;
    if (nh < 20) return 0;
    float *env = malloc((size_t)nh * sizeof(float));
    if (!env) return 0;
    float peak = 0;
    for (long h = 0; h < nh; h++) {
        double a = 0;
        for (int i = 0; i < HOP; i++) a += abs(x[h * HOP + i]);
        env[h] = (float)(a / HOP);
        if (env[h] > peak) peak = env[h];
    }
    int nc = 0, cap = 4096;
    clip_t *all = malloc((size_t)cap * sizeof *all);
    long last = -100;
    for (long h = 8; h < nh && all; h++) {
        float avg = 0;
        for (int k = 1; k <= 6; k++) avg += env[h - k];
        avg /= 6;
        if (env[h] < 0.05f * peak || env[h] < 1.5f * avg + 0.01f * peak || h - last < 10) continue;
        last = h;
        /* its end: the next onset, or where it falls to a quarter of its own peak */
        float lp = env[h];
        long e = h + 1;
        for (; e < nh && e - h < 120; e++) {
            if (env[e] > lp) lp = env[e];
            if (e - h > 3 && env[e] < 0.25f * lp) break;
        }
        int dur = (int)((e - h) * 10);
        if (dur < 100) dur = 100;
        if (dur > 1200) dur = 1200;
        if (nc == cap) break;
        clip_t *c = &all[nc++];
        c->start = (int)(h * 10);
        c->dur = dur;
        c->strength = env[h] - avg;
        double rms = 0;
        long a0 = h * HOP, a1 = a0 + (long)dur * RATE / 1000;
        if (a1 > n) a1 = n;
        for (long i = a0; i < a1; i++) rms += (double)x[i] * x[i];
        rms = a1 > a0 ? sqrt(rms / (double)(a1 - a0)) : 0;
        c->bright = (int)(rms / (peak + 1) * 100);
        if (c->bright > 100) c->bright = 100;
        c->pitch = clip_pitch(x, n, a0 + RATE / 50);
    }
    /* the strongest ones, back in time order; neighbours' durations end at the next kept onset */
    if (all && nc > maxc) { qsort(all, (size_t)nc, sizeof *all, cmp_strength); nc = maxc; }
    if (all) qsort(all, (size_t)nc, sizeof *all, cmp_start);
    for (int i = 0; all && i + 1 < nc; i++) if (all[i].start + all[i].dur > all[i + 1].start) all[i].dur = all[i + 1].start - all[i].start < 100 ? 100 : all[i + 1].start - all[i].start;
    if (all) memcpy(out, all, (size_t)nc * sizeof *out);
    free(all);
    free(env);
    return nc;
}

static int note_of(float hz) {
    if (hz <= 0) return 255;
    double m = 69 + 12 * log2(hz / 440.0);
    int k = (int)floor(m + 0.5) % 12;
    return k < 0 ? k + 12 : k;
}

/* the clips into the library (s->lock held, s->lib == l) */
static void publish(sl_t *s, sl_lib_t *l, int item, const char *audio, clip_t *c, int nc) {
    int room = 4096 - l->nfill;
    if (nc > room) nc = room;
    if (nc <= 0) return;
    int *samp = calloc((size_t)nc, sizeof(int));
    int ph = -1;
    double ph_start = 0, ph_end = 0;
    for (int i = 0; i < nc; i++) {
        clip_t *k = &c[i];
        if (ph < 0 || k->start + k->dur > ph_start + 20000) {   /* a new phrase: up to 20 s of the recording, plus a tail for releases */
            if (ph >= 0) l->phrases[ph].dur = (int)(ph_end - ph_start + 4000);
            if (l->nphrase >= 4096) break;
            ph = l->nphrase;
            ph_start = k->start > 100 ? k->start - 100 : 0;
            char f[700];
            snprintf(f, sizeof f, "%s#%.0f#%d", audio, ph_start, 30000);
            l->phrases[ph].file = own(l, f);
            l->phrases[ph].start = (int)ph_start;
            l->phrases[ph].dur = 30000;
            l->nphrase++;
        }
        ph_end = k->start + k->dur;
        int ci = l->nfill;
        sl_cell_t *ce = &l->cells[ci];
        ce->item = item; ce->start = k->start; ce->dur = k->dur; ce->phrase = ph;
        ce->pitch = k->pitch > 0 ? k->pitch : l->pmin;
        ce->note = (uint8_t)note_of(k->pitch);
        ce->bright = (uint8_t)k->bright;
        sl_sample_t *sa = &l->samps[ci];
        sa->item = item; sa->start = k->start; sa->dur = k->dur; sa->phrase = ph;
        if (ci >= l->nsamp) l->nsamp = ci + 1;
        if (samp) samp[i] = ci;
        __atomic_store_n(&l->nfill, ci + 1, __ATOMIC_RELEASE);
    }
    if (ph >= 0) l->phrases[ph].dur = (int)(ph_end - ph_start + 4000);
    if (samp && nc > 1 && l->nremix < l->cap_remix) {
        sl_remix_t *r = &l->remix[l->nremix];
        r->item = item; r->title = l->items[item].title; r->samp = samp; r->n = nc;
        l->nremix++;
        int pending = 0;
        for (int t = 0; t < NTRK; t++) pending |= s->pend[t].valid;
        if (s->trk[0].phrase < 0 && !pending) sl_set_remix(s, 0, 0, 0);   /* the first remix item: the rows get their samples */
    } else free(samp);
    sl_redraw(s);
}

static void *scan_thread(void *p) {
    scan_t *sc = p;
    sl_t *s = sc->s;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);   /* below the sound and the screen */
    srand((unsigned)time(NULL));
    int16_t *mono = NULL;
    while (!s->stop) {
        pthread_mutex_lock(&s->lock);
        sl_lib_t *l = s->lib;
        g_gen = s->lib_gen;
        int need_cat = l && l->net && l->cat_state == 0;
        char cat[64] = "", catarg[600] = "";
        if (need_cat) { snprintf(cat, sizeof cat, "%s", l->catalog); snprintf(catarg, sizeof catarg, "%s", l->catarg); }
        int idx = -1;
        char audio[650] = "", title[120] = "";
        if (l && l->net && l->cat_state == 1) {
            if (!l->order && l->nitem > 0) {   /* a shuffled order, so the pool shows the whole library early */
                l->order = malloc((size_t)l->nitem * sizeof(int));
                if (l->order) {
                    for (int i = 0; i < l->nitem; i++) l->order[i] = i;
                    for (int i = l->nitem - 1; i > 0; i--) { int j = rand() % (i + 1), t = l->order[i]; l->order[i] = l->order[j]; l->order[j] = t; }
                }
            }
            while (l->order && l->scan_pos < l->nitem && l->nfill < 4096 && idx < 0) {
                int i = l->order[l->scan_pos++];
                if (l->items[i].audio && l->items[i].audio[0] && strlen(l->items[i].audio) < 600) {
                    idx = i;
                    snprintf(audio, sizeof audio, "%s", l->items[i].audio);
                    snprintf(title, sizeof title, "%s", l->items[i].title);
                }
            }
            if (idx < 0 && l->order) snprintf(l->scan_msg, sizeof l->scan_msg, "%s", l->nfill >= 4096 ? "POOL FULL" : "ALL RECORDINGS CUT");
        }
        int pos = l ? l->scan_pos : 0, tot = l ? l->nitem : 0;
        /* a pattern's lane that names a recording but not a clip: its strongest clip is cut first */
        int pj = -1, pitem = -1;
        char paudio[650] = "";
        if (l && l->net && l->cat_state == 1 && l->nitem > 0)
            for (int t = 0; t < NTRK && pj < 0; t++)
                if (s->pend[t].valid && s->pend[t].abs < 0) {
                    int it = s->pend[t].item % l->nitem;
                    if (l->items[it].audio && l->items[it].audio[0] && strlen(l->items[it].audio) < 600) {
                        pj = t; pitem = it; snprintf(paudio, sizeof paudio, "%s", l->items[it].audio);
                    } else s->pend[t].valid = 0;
                }
        pthread_mutex_unlock(&s->lock);
        if (pj >= 0) {
            set_msg(s, l, "CUTTING SAMPLE %d's RECORDING", pj + 1);
            uint8_t *b = NULL;
            size_t n = 0;
            long nm = 0;
            clip_t cl[CLIPS_PER_REC];
            int nc = 0;
            if (!sl_net_get(s, paudio, &b, &n, 180)) {
                if (!sl_decode_mono(b, n, RATE, MAX_REC_S, &mono, &nm)) { nc = cut(mono, nm, cl, CLIPS_PER_REC); free(mono); mono = NULL; }
            }
            free(b);
            int best = -1;
            for (int i = 0; i < nc; i++) if (best < 0 || cl[i].strength > cl[best].strength) best = i;
            pthread_mutex_lock(&s->lock);
            if (still(s, l) && s->pend[pj].valid && s->pend[pj].abs < 0) {
                if (best >= 0) { s->pend[pj].item = pitem; s->pend[pj].abs = (float)cl[best].start; s->pend[pj].dur = (float)cl[best].dur; sl_pend_apply(s); }
                else s->pend[pj].valid = 0;   /* not playable: the lane keeps what it had */
            }
            pthread_mutex_unlock(&s->lock);
            continue;
        }

        if (need_cat) {
            recs_t v = {0};
            int rc = -1;
            if (!strcmp(cat, "jukebox")) rc = cat_jukebox(s, l, catarg, &v);
            else if (!strcmp(cat, "iowa")) rc = cat_iowa(s, l, catarg, &v);
            else if (!strcmp(cat, "nasa")) rc = cat_nasa(s, l, catarg, &v);
            pthread_mutex_lock(&s->lock);
            if (still(s, l)) {
                if (!rc) { cat_publish(l, &v); l->cat_state = 1; snprintf(l->scan_msg, sizeof l->scan_msg, "%d RECORDINGS LISTED", l->nitem); sl_pend_apply(s); }
                else { l->cat_state = -1; snprintf(l->scan_msg, sizeof l->scan_msg, "%s", "COULD NOT READ THE RECORDING LIST: NO INTERNET?"); }
            }
            pthread_mutex_unlock(&s->lock);
            recs_free(&v);
            sl_redraw(s);
            continue;
        }
        if (idx < 0) { msleep(500); continue; }

        set_msg(s, l, "CUTTING %d/%d  %s", pos, tot, title);
        uint8_t *b = NULL;
        size_t n = 0;
        int rc = sl_net_get(s, audio, &b, &n, 180);
        long nm = 0;
        clip_t *clips = NULL;
        int nc = 0;
        if (!rc) {
            if (!sl_decode_mono(b, n, RATE, MAX_REC_S, &mono, &nm)) {
                clips = malloc(CLIPS_PER_REC * sizeof *clips);
                if (clips) nc = cut(mono, nm, clips, CLIPS_PER_REC);
                free(mono); mono = NULL;
            } else sl_log(s, "scan: %.200s: not playable", audio);
        } else sl_log(s, "scan: %.200s: not fetched (%d)", audio, rc);
        free(b);
        pthread_mutex_lock(&s->lock);
        if (still(s, l) && nc > 0) publish(s, l, idx, audio, clips, nc);
        pthread_mutex_unlock(&s->lock);
        free(clips);
        if (rc) msleep(2000);   /* no internet, or the archive said no: slower */
        msleep(300);
    }
    return NULL;
}

void sl_scan_start(sl_t *s) {
    scan_t *sc = calloc(1, sizeof *sc);
    if (!sc) return;
    sc->s = s;
    s->scan = sc;
    if (pthread_create(&sc->th, NULL, scan_thread, sc) == 0) sc->started = 1;
    else sl_log(s, "scan: no thread");
}

void sl_scan_stop(sl_t *s) {
    scan_t *sc = s->scan;
    if (!sc) return;
    if (sc->started) pthread_join(sc->th, NULL);
    free(sc);
    s->scan = NULL;
}
