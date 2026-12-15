/* SAMPLELIB (L'Cronx): sounds and pictures from citizen-dj.labs.loc.gov, into memory only (nothing is written to any drive).
 *   sounds: the site's phrase files (/audio/samplepacks/<library>/<file>.mp3), the same files its "Play in context" and its
 *           remix tracks play; decoded with minimp3 (CC0) to 44100 Hz stereo
 *   pictures: the site's waveform picture of a phrase (/img/samplepacks/<library>/<file>.png), for TRACK SETTINGS
 * HTTPS through MPC OS's own libcurl (/usr/lib/libcurl.so.4 with its OpenSSL and CA bundle), loaded at run time, the way
 * Evil Tuner XXL does it on the Force. One worker thread; the newest request of the highest priority goes first. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define CURL_DISABLE_TYPECHECK 1
#define CURL_NO_OLDIES 1
#include <curl/curl.h>
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_STDIO
#include "minimp3_ex.h"
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "samplelib.h"

#define NCLIP 12      /* phrases kept in memory (4 tracks, the preview and the ones around them); about 5 MB each at most */
#define NPIC 4
#define MAX_SECONDS 40

typedef struct {
    CURL *(*easy_init)(void);
    CURLcode (*easy_setopt)(CURL *, CURLoption, ...);
    CURLcode (*easy_perform)(CURL *);
    void (*easy_cleanup)(CURL *);
    CURLcode (*easy_getinfo)(CURL *, CURLINFO, ...);
    const char *(*easy_strerror)(CURLcode);
    CURLcode (*global_init)(long);
    int ok;
} curl_api_t;

typedef struct { int kind; int prio; char uid[64], file[650]; double when; } req_t;
#define NREQ 32

typedef struct {
    sl_t *s;
    pthread_t thread;
    int started;
    pthread_mutex_t mx;
    pthread_cond_t cv;
    req_t q[NREQ];
    int nq;
    sl_clip_t clips[NCLIP];
    sl_pic_t pics[NPIC];
    curl_api_t c;
    char busy[160];
    int failures;
} net_t;

static double now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6; }

static void curl_load(net_t *n) {
    void *h = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
    if (!h) h = dlopen("libcurl.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) { sl_log(n->s, "net: libcurl not found (%s)", dlerror()); return; }
    n->c.easy_init = (CURL * (*)(void)) dlsym(h, "curl_easy_init");
    n->c.easy_setopt = (CURLcode(*)(CURL *, CURLoption, ...))dlsym(h, "curl_easy_setopt");
    n->c.easy_perform = (CURLcode(*)(CURL *))dlsym(h, "curl_easy_perform");
    n->c.easy_cleanup = (void (*)(CURL *))dlsym(h, "curl_easy_cleanup");
    n->c.easy_getinfo = (CURLcode(*)(CURL *, CURLINFO, ...))dlsym(h, "curl_easy_getinfo");
    n->c.easy_strerror = (const char *(*)(CURLcode))dlsym(h, "curl_easy_strerror");
    n->c.global_init = (CURLcode(*)(long))dlsym(h, "curl_global_init");
    n->c.ok = n->c.easy_init && n->c.easy_setopt && n->c.easy_perform && n->c.easy_cleanup && n->c.easy_getinfo && n->c.easy_strerror;
    if (n->c.ok && n->c.global_init) n->c.global_init(CURL_GLOBAL_DEFAULT);
    sl_log(n->s, "net: libcurl %s", n->c.ok ? "loaded" : "incomplete");
}

typedef struct { uint8_t *b; size_t n, cap; int too_big; } membuf_t;
static size_t on_data(char *p, size_t sz, size_t nm, void *ud) {
    membuf_t *m = ud;
    size_t k = sz * nm;
    if (m->n + k > 64u << 20) { m->too_big = 1; return 0; }
    if (m->n + k > m->cap) {
        size_t nc = m->cap ? m->cap * 2 : 256 << 10;
        while (nc < m->n + k) nc *= 2;
        uint8_t *nb = realloc(m->b, nc);
        if (!nb) return 0;
        m->b = nb; m->cap = nc;
    }
    memcpy(m->b + m->n, p, k);
    m->n += k;
    return k;
}

/* the path part of a URL: every byte that isn't a plain letter, digit or one of -._~/ written as %XX */
static void url_path(char *out, size_t len, const char *a, const char *b, const char *c) {
    const char *parts[3] = {a, b, c};
    size_t o = 0;
    for (int k = 0; k < 3; k++) {
        if (k && o + 1 < len) out[o++] = '/';
        for (const unsigned char *p = (const unsigned char *)parts[k]; *p && o + 4 < len; p++) {
            if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("-._~/", *p)) out[o++] = (char)*p;
            else o += (size_t)snprintf(out + o, len - o, "%%%02X", *p);
        }
    }
    out[o] = 0;
}

static int fetch_t(net_t *n, const char *url, membuf_t *m, long timeout_s);
static int fetch(net_t *n, const char *url, membuf_t *m) { return fetch_t(n, url, m, 40); }
static int fetch_t(net_t *n, const char *url, membuf_t *m, long timeout_s) {
    if (!n->c.ok) return -1;
    CURL *c = n->c.easy_init();
    if (!c) return -1;
    n->c.easy_setopt(c, CURLOPT_URL, url);
    n->c.easy_setopt(c, CURLOPT_USERAGENT, "SAMPLELIB/" SL_VERSION " (L'Cronx MPC OS plugin)");
    n->c.easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    n->c.easy_setopt(c, CURLOPT_MAXREDIRS, 8L);
    n->c.easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    n->c.easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    n->c.easy_setopt(c, CURLOPT_TIMEOUT, timeout_s);
    n->c.easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
    n->c.easy_setopt(c, CURLOPT_WRITEDATA, m);
    struct stat st;
    if (stat("/etc/ssl/certs/ca-certificates.crt", &st) == 0) n->c.easy_setopt(c, CURLOPT_CAINFO, "/etc/ssl/certs/ca-certificates.crt");
    CURLcode rc = n->c.easy_perform(c);
    long code = 0;
    n->c.easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    n->c.easy_cleanup(c);
    if (rc != CURLE_OK) { sl_log(n->s, "net: %s: %s", url, n->c.easy_strerror(rc)); return -1; }
    if (code != 200) { sl_log(n->s, "net: %s: HTTP %ld", url, code); return -2; }
    return 0;
}

/* mp3 bytes -> 44100 Hz stereo int16 */
static int decode_mp3(net_t *n, const uint8_t *b, size_t len, int16_t **out, int *frames) {
    mp3dec_t dec;
    mp3dec_file_info_t info;
    memset(&info, 0, sizeof info);
    if (mp3dec_load_buf(&dec, b, len, &info, NULL, NULL) || !info.buffer || info.samples == 0 || info.channels < 1 || info.hz <= 0) {
        free(info.buffer);
        sl_log(n->s, "net: not a playable mp3 (%zu bytes)", len);
        return -1;
    }
    int ch = info.channels;
    long in_frames = (long)(info.samples / (size_t)ch);
    if (in_frames > (long)info.hz * MAX_SECONDS) in_frames = (long)info.hz * MAX_SECONDS;
    double ratio = (double)info.hz / 44100.0;
    long of = (long)floor((double)(in_frames - 1) / ratio);
    if (of < 1) { free(info.buffer); return -1; }
    int16_t *o = malloc((size_t)of * 2 * sizeof(int16_t));
    if (!o) { free(info.buffer); return -1; }
    const mp3d_sample_t *src = info.buffer;
    for (long i = 0; i < of; i++) {
        double p = i * ratio;
        long i0 = (long)p;
        double t = p - (double)i0;
        long i1 = i0 + 1 < in_frames ? i0 + 1 : i0;
        for (int c = 0; c < 2; c++) {
            int sc = c < ch ? c : 0;
            double a = src[i0 * ch + sc], bb = src[i1 * ch + sc];
            double v = a + (bb - a) * t;
            o[i * 2 + c] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
    free(info.buffer);
    *out = o;
    *frames = (int)of;
    return 0;
}

/* ---- any mp3 or AIFF, decoded frame by frame (a long recording never sits in memory whole) */
typedef void (*pcm_cb)(void *ud, const int16_t *pcm, int frames, int ch, int hz);
static double ext80(const uint8_t *p) {   /* AIFF's 80-bit float sample rate */
    int e = ((p[0] & 0x7f) << 8 | p[1]) - 16383 - 63;
    uint64_t m = 0;
    for (int i = 0; i < 8; i++) m = m << 8 | p[2 + i];
    double v = (double)m;
    while (e > 0) { v *= 2; e--; }
    while (e < 0) { v /= 2; e++; }
    return v;
}
static int walk_aiff(const uint8_t *b, size_t len, pcm_cb cb, void *ud) {
    if (len < 12 || memcmp(b, "FORM", 4) || (memcmp(b + 8, "AIFF", 4) && memcmp(b + 8, "AIFC", 4))) return -1;
    int aifc = !memcmp(b + 8, "AIFC", 4), ch = 0, bits = 0, little = 0;
    double hz = 0;
    const uint8_t *data = NULL;
    size_t dlen = 0;
    for (size_t o = 12; o + 8 <= len; ) {
        uint32_t sz = (uint32_t)b[o + 4] << 24 | (uint32_t)b[o + 5] << 16 | (uint32_t)b[o + 6] << 8 | b[o + 7];
        const uint8_t *c = b + o + 8;
        if (o + 8 + sz > len) sz = (uint32_t)(len - o - 8);
        if (!memcmp(b + o, "COMM", 4) && sz >= 18) {
            ch = c[0] << 8 | c[1]; bits = c[6] << 8 | c[7]; hz = ext80(c + 8);
            if (aifc && sz >= 22) { if (!memcmp(c + 18, "sowt", 4)) little = 1; else if (memcmp(c + 18, "NONE", 4)) return -1; }
        } else if (!memcmp(b + o, "SSND", 4) && sz >= 8) {
            uint32_t off = (uint32_t)c[0] << 24 | (uint32_t)c[1] << 16 | (uint32_t)c[2] << 8 | c[3];
            if (8 + off <= sz) { data = c + 8 + off; dlen = sz - 8 - off; }
        }
        o += 8 + sz + (sz & 1);
    }
    if (!data || ch < 1 || ch > 8 || (bits != 8 && bits != 16 && bits != 24 && bits != 32) || hz < 4000) return -1;
    int bps = bits / 8;
    long frames = (long)(dlen / (size_t)(bps * ch));
    int16_t tmp[1152 * 2];
    for (long f0 = 0; f0 < frames; f0 += 1152) {
        int nf = frames - f0 < 1152 ? (int)(frames - f0) : 1152;
        int oc = ch > 2 ? 2 : ch;
        for (int i = 0; i < nf; i++)
            for (int k = 0; k < oc; k++) {
                const uint8_t *q = data + ((size_t)(f0 + i) * ch + k) * bps;
                int v;
                if (bps == 1) v = (int)(int8_t)q[0] << 8;
                else if (little) v = (int16_t)(q[bps - 1] << 8 | q[bps - 2]);
                else v = (int16_t)(q[0] << 8 | q[1]);
                tmp[i * oc + k] = (int16_t)v;
            }
        cb(ud, tmp, nf, oc, (int)(hz + 0.5));
    }
    return 0;
}
static int walk_mp3(const uint8_t *b, size_t len, pcm_cb cb, void *ud) {
    mp3dec_t dec;
    mp3dec_init(&dec);
    mp3dec_frame_info_t fi;
    static __thread mp3d_sample_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    size_t o = 0;
    int got = 0;
    if (len > 10 && !memcmp(b, "ID3", 3)) o = 10 + ((size_t)(b[6] & 127) << 21 | (size_t)(b[7] & 127) << 14 | (size_t)(b[8] & 127) << 7 | (b[9] & 127));
    while (o < len) {
        int ns = mp3dec_decode_frame(&dec, b + o, (int)(len - o > 1 << 20 ? 1 << 20 : len - o), pcm, &fi);
        if (fi.frame_bytes <= 0) break;
        o += (size_t)fi.frame_bytes;
        if (ns > 0 && fi.channels > 0 && fi.hz > 0) { cb(ud, pcm, ns, fi.channels, fi.hz); got = 1; }
    }
    return got ? 0 : -1;
}
static int walk_audio(const uint8_t *b, size_t len, pcm_cb cb, void *ud) {
    if (len >= 12 && !memcmp(b, "FORM", 4)) return walk_aiff(b, len, cb, ud);
    return walk_mp3(b, len, cb, ud);
}

/* mono at a lower rate, for the scanner */
typedef struct { int rate; long max, n, cap; int16_t *o; double acc, cnt, pos; } mono_t;
static void mono_cb(void *ud, const int16_t *p, int frames, int ch, int hz) {
    mono_t *m = ud;
    double step = (double)hz / m->rate;
    for (int i = 0; i < frames && m->n < m->max; i++) {
        int v = 0;
        for (int k = 0; k < ch; k++) v += p[i * ch + k];
        m->acc += (double)v / ch; m->cnt += 1; m->pos += 1;
        if (m->pos >= step) {
            m->pos -= step;
            if (m->n == m->cap) {
                long nc = m->cap ? m->cap * 2 : 1 << 18;
                int16_t *no = realloc(m->o, (size_t)nc * 2);
                if (!no) return;
                m->o = no; m->cap = nc;
            }
            m->o[m->n++] = (int16_t)(m->acc / m->cnt);
            m->acc = m->cnt = 0;
        }
    }
}
int sl_decode_mono(const uint8_t *b, size_t len, int rate, double max_s, int16_t **out, long *n) {
    mono_t m = {0};
    m.rate = rate; m.max = (long)(rate * max_s);
    if (walk_audio(b, len, mono_cb, &m) || m.n < rate / 10) { free(m.o); return -1; }
    *out = m.o; *n = m.n;
    return 0;
}

/* a window at the source rate, then to 44100 stereo */
typedef struct { double start, dur; long seen; int hz; long n, cap; int16_t *o; } win_t;
static void win_cb(void *ud, const int16_t *p, int frames, int ch, int hz) {
    win_t *w = ud;
    if (!w->hz) w->hz = hz;
    long a = (long)(w->start / 1000.0 * hz), z = a + (long)(w->dur / 1000.0 * hz);
    for (int i = 0; i < frames; i++, w->seen++) {
        if (w->seen < a || w->seen >= z) continue;
        if (w->n == w->cap) {
            long nc = w->cap ? w->cap * 2 : 1 << 17;
            int16_t *no = realloc(w->o, (size_t)nc * 4);
            if (!no) return;
            w->o = no; w->cap = nc;
        }
        w->o[w->n * 2] = p[i * ch];
        w->o[w->n * 2 + 1] = p[i * ch + (ch > 1 ? 1 : 0)];
        w->n++;
    }
}
int sl_decode_window(const uint8_t *b, size_t len, double start_ms, double dur_ms, int16_t **out, int *frames) {
    win_t w = {0};
    w.start = start_ms < 0 ? 0 : start_ms; w.dur = dur_ms;
    if (walk_audio(b, len, win_cb, &w) || w.n < 2 || w.hz <= 0) { free(w.o); return -1; }
    double ratio = (double)w.hz / 44100.0;
    long of = (long)floor((double)(w.n - 1) / ratio);
    int16_t *o = of > 0 ? malloc((size_t)of * 4) : NULL;
    if (!o) { free(w.o); return -1; }
    for (long i = 0; i < of; i++) {
        double p = i * ratio;
        long i0 = (long)p, i1 = i0 + 1 < w.n ? i0 + 1 : i0;
        double t = p - (double)i0;
        for (int c = 0; c < 2; c++) o[i * 2 + c] = (int16_t)(w.o[i0 * 2 + c] + (w.o[i1 * 2 + c] - w.o[i0 * 2 + c]) * t);
    }
    free(w.o);
    *out = o; *frames = (int)of;
    return 0;
}

void sl_url_fix(char *out, size_t len, const char *url) {
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)url; *p && o + 4 < len; p++) {
        if (*p > ' ' && *p < 127 && *p != '"' && *p != '<' && *p != '>' && *p != '\\' && *p != '^' && *p != '`' && *p != '{' && *p != '|' && *p != '}') out[o++] = (char)*p;
        else o += (size_t)snprintf(out + o, len - o, "%%%02X", *p);
    }
    out[o] = 0;
}

static void set_busy(net_t *n, const char *msg) {
    pthread_mutex_lock(&n->mx);
    snprintf(n->busy, sizeof n->busy, "%s", msg);
    pthread_mutex_unlock(&n->mx);
    sl_redraw(n->s);
}

static void free_dead(net_t *n) {   /* clips put out of use, once nothing plays them */
    for (int i = 0; i < NCLIP; i++) {
        sl_clip_t *c = &n->clips[i];
        if (c->dead && __atomic_load_n(&c->refs, __ATOMIC_ACQUIRE) == 0 && c->pcm && now_ms() - c->used > 1000) {   /* a second after: no player can still be about to take it */
            pthread_mutex_lock(&n->mx);
            int16_t *p = c->pcm;
            c->pcm = NULL; c->frames = 0; c->state = CL_NONE; c->key[0] = 0; c->dead = 0;
            pthread_mutex_unlock(&n->mx);
            free(p);
        }
    }
}

static void *net_thread(void *p) {
    net_t *n = p;
    sl_t *s = n->s;
    curl_load(n);
    while (!s->stop) {
        pthread_mutex_lock(&n->mx);
        while (!s->stop && n->nq == 0) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += 1;
            pthread_cond_timedwait(&n->cv, &n->mx, &ts);
            if (!n->nq) break;
        }
        req_t r;
        int have = 0;
        if (n->nq) {   /* the highest priority, newest first */
            int best = 0;
            for (int i = 1; i < n->nq; i++)
                if (n->q[i].prio > n->q[best].prio || (n->q[i].prio == n->q[best].prio && n->q[i].when > n->q[best].when)) best = i;
            r = n->q[best];
            n->q[best] = n->q[--n->nq];
            have = 1;
        }
        pthread_mutex_unlock(&n->mx);
        free_dead(n);
        if (!have) continue;
        char url[1200], path[1000];
        membuf_t m = {0};
        if (r.kind == 0) {
            char key[720];
            snprintf(key, sizeof key, "%s/%s", r.uid, r.file);
            sl_clip_t *c = NULL;
            for (int i = 0; i < NCLIP; i++) if (!strcmp(n->clips[i].key, key)) c = &n->clips[i];
            if (!c || c->state != CL_LOADING) continue;
            int streamed = !strncmp(r.file, "http", 4);   /* a streamed library: "<url>#<start ms>#<ms>" */
            double w0 = 0, wd = 0;
            if (streamed) {
                char u[650];
                snprintf(u, sizeof u, "%s", r.file);
                char *h1 = strchr(u, '#');
                if (h1) { *h1 = 0; w0 = atof(h1 + 1); char *h2 = strchr(h1 + 1, '#'); if (h2) wd = atof(h2 + 1); }
                sl_url_fix(url, sizeof url, u);
            } else {
                url_path(path, sizeof path, "audio/samplepacks", r.uid, r.file);
                snprintf(url, sizeof url, SITE "/%s", path);
            }
            set_busy(n, "LOADING SOUND");
            double t0 = now_ms();
            int rc = fetch_t(n, url, &m, streamed ? 120 : 40);
            int16_t *pcm = NULL;
            int frames = 0;
            int ok = !rc && !m.too_big && (streamed ? !sl_decode_window(m.b, m.n, w0, wd > 0 ? wd : 30000, &pcm, &frames)
                                                    : !decode_mp3(n, m.b, m.n, &pcm, &frames));
            pthread_mutex_lock(&n->mx);
            int same = !strcmp(c->key, key) && c->state == CL_LOADING;
            pthread_mutex_unlock(&n->mx);
            if (!same) { free(pcm); free(m.b); continue; }
            if (ok) {
                c->frames = frames;
                __atomic_store_n(&c->pcm, pcm, __ATOMIC_RELEASE);
                __atomic_store_n(&c->state, CL_READY, __ATOMIC_RELEASE);
                n->failures = 0;
                sl_log(s, "net: %.200s ready: %.1f s of sound in %.0f ms", r.file, frames / 44100.0, now_ms() - t0);
                set_busy(n, "");
            } else {
                c->state = CL_FAILED;
                n->failures++;
                set_busy(n, rc == -2 ? "SOUND NOT ON THE SITE" : n->c.ok ? "NO INTERNET?" : "NO NETWORK LIBRARY");
            }
        } else {
            char key[720];
            snprintf(key, sizeof key, "%s/%s", r.uid, r.file);
            sl_pic_t *pc = NULL;
            for (int i = 0; i < NPIC; i++) if (!strcmp(n->pics[i].key, key)) pc = &n->pics[i];
            if (!pc || pc->state != CL_LOADING) continue;
            char png[220];
            snprintf(png, sizeof png, "%s", r.file);
            char *dot = strrchr(png, '.');
            if (dot) snprintf(dot, sizeof png - (size_t)(dot - png), ".png");
            url_path(path, sizeof path, "img/samplepacks", r.uid, png);
            snprintf(url, sizeof url, SITE "/%s", path);
            int rc = fetch(n, url, &m), w = 0, h = 0, comp = 0;
            uint8_t *img = (!rc && !m.too_big) ? stbi_load_from_memory(m.b, (int)m.n, &w, &h, &comp, 4) : NULL;
            if (img && w > 0 && h > 0) {
                uint32_t *px = malloc((size_t)w * h * 4);
                if (px) for (long i = 0; i < (long)w * h; i++) px[i] = (uint32_t)img[i * 4 + 3] << 24 | (uint32_t)img[i * 4] << 16 | (uint32_t)img[i * 4 + 1] << 8 | img[i * 4 + 2];
                stbi_image_free(img);
                pthread_mutex_lock(&n->mx);
                free(pc->px);
                pc->px = px; pc->w = w; pc->h = h;
                pc->state = px ? CL_READY : CL_FAILED;
                pthread_mutex_unlock(&n->mx);
            } else {
                if (img) stbi_image_free(img);
                pc->state = CL_FAILED;
            }
            sl_redraw(s);
        }
        free(m.b);
    }
    return NULL;
}

static void push(net_t *n, int kind, int prio, const char *uid, const char *file) {
    if (n->nq == NREQ) {   /* full: drop the oldest lowest one */
        int worst = 0;
        for (int i = 1; i < n->nq; i++) if (n->q[i].prio < n->q[worst].prio || (n->q[i].prio == n->q[worst].prio && n->q[i].when < n->q[worst].when)) worst = i;
        n->q[worst] = n->q[--n->nq];
    }
    req_t *r = &n->q[n->nq++];
    r->kind = kind; r->prio = prio; r->when = now_ms();
    snprintf(r->uid, sizeof r->uid, "%s", uid);
    snprintf(r->file, sizeof r->file, "%s", file);
    pthread_cond_signal(&n->cv);
}

sl_clip_t *sl_net_clip(sl_t *s, const char *uid, const char *file, int prio) {
    net_t *n = s->net;
    if (!n || !uid || !file) return NULL;
    char key[720];
    snprintf(key, sizeof key, "%s/%s", uid, file);
    pthread_mutex_lock(&n->mx);
    sl_clip_t *c = NULL;
    for (int i = 0; i < NCLIP; i++) if (!n->clips[i].dead && !strcmp(n->clips[i].key, key)) c = &n->clips[i];
    if (c && c->state == CL_FAILED) { c->state = CL_LOADING; push(n, 0, prio, uid, file); }   /* ask again */
    if (!c) {
        /* a free slot, else the one used longest ago that nothing points at */
        for (int i = 0; i < NCLIP && !c; i++) if (!n->clips[i].key[0] && !n->clips[i].pcm) c = &n->clips[i];
        if (!c) {
            double oldest = 1e300;
            for (int i = 0; i < NCLIP; i++) {
                sl_clip_t *k = &n->clips[i];
                if (k->dead || k->state == CL_LOADING || __atomic_load_n(&k->refs, __ATOMIC_ACQUIRE)) continue;
                int held = k == s->preview_clip;
                for (int t = 0; t < NTRK; t++) if (s->trk[t].clip == k) held = 1;
                if (!held && k->used < oldest) { oldest = k->used; c = k; }
            }
            if (c && c->pcm) {   /* free it on the worker thread, in a fresh slot below if there is one */
                c->used = now_ms();
                c->dead = 1;
                sl_clip_t *spare = NULL;
                for (int i = 0; i < NCLIP && !spare; i++) if (!n->clips[i].key[0] && !n->clips[i].pcm && !n->clips[i].dead) spare = &n->clips[i];
                c = spare;
            }
        }
        if (c) {
            memset(c, 0, sizeof *c);
            snprintf(c->key, sizeof c->key, "%s", key);
            c->state = CL_LOADING;
            push(n, 0, prio, uid, file);
        }
    }
    if (c && !c->dead) c->used = now_ms();
    pthread_mutex_unlock(&n->mx);
    return c;
}

sl_pic_t *sl_net_pic(sl_t *s, const char *uid, const char *file) {
    net_t *n = s->net;
    if (!n) return NULL;
    char key[720];
    snprintf(key, sizeof key, "%s/%s", uid, file);
    pthread_mutex_lock(&n->mx);
    sl_pic_t *pc = NULL;
    for (int i = 0; i < NPIC; i++) if (!strcmp(n->pics[i].key, key)) pc = &n->pics[i];
    if (!pc) {
        static int rr;
        pc = &n->pics[rr++ % NPIC];
        free(pc->px);
        memset(pc, 0, sizeof *pc);
        snprintf(pc->key, sizeof pc->key, "%s", key);
        pc->state = CL_LOADING;
        push(n, 1, 0, uid, file);
    }
    pthread_mutex_unlock(&n->mx);
    return pc;
}

int sl_net_get(sl_t *s, const char *url, uint8_t **buf, size_t *len, long timeout_s) {
    net_t *n = s->net;
    if (!n || !n->c.ok) return -1;
    char u[1200];
    sl_url_fix(u, sizeof u, url);
    membuf_t m = {0};
    int rc = fetch_t(n, u, &m, timeout_s);   /* libcurl easy handles are per call: safe from the scanner thread too */
    if (rc || m.too_big) { free(m.b); return rc ? rc : -3; }
    *buf = m.b; *len = m.n;
    return 0;
}

int sl_net_busy(sl_t *s, char *msg, int len) {
    net_t *n = s->net;
    if (!n) return 0;
    pthread_mutex_lock(&n->mx);
    int r = snprintf(msg, (size_t)len, "%s", n->busy);
    pthread_mutex_unlock(&n->mx);
    return r > 0;
}

void sl_net_start(sl_t *s) {
    net_t *n = calloc(1, sizeof *n);
    if (!n) return;
    n->s = s;
    pthread_mutex_init(&n->mx, NULL);
    pthread_cond_init(&n->cv, NULL);
    s->net = n;
    if (pthread_create(&n->thread, NULL, net_thread, n) == 0) n->started = 1;
    else sl_log(s, "net: no worker thread");
}

void sl_net_stop(sl_t *s) {
    net_t *n = s->net;
    if (!n) return;
    pthread_mutex_lock(&n->mx);
    pthread_cond_broadcast(&n->cv);
    pthread_mutex_unlock(&n->mx);
    if (n->started) pthread_join(n->thread, NULL);
    for (int i = 0; i < NCLIP; i++) free(n->clips[i].pcm);
    for (int i = 0; i < NPIC; i++) free(n->pics[i].px);
    free(n);
    s->net = NULL;
}
