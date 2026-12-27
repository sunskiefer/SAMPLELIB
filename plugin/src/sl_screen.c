/* SAMPLELIB (L'Cronx): SAMPLELIB's own screen on the Force, and the touchscreen.
 * While SAMPLELIB's plugin page is up (found by its marker pixels, XYZ 0.0.2 / WEBSHRUB's method, which works on the Force's
 * turned display) a spare hardware plane covers the whole Force screen, 1280 x 800, with SAMPLELIB's pages drawn on it:
 *   SAMPLES: the library picker, FILTERS, REMIX, the sample pool (tap a clip: it plays in context; drag: move around)
 *   REMIX:   the item picker, PATTERNS, ITEM DETAILS, PLAY, BPM, SHUFFLE ITEM, PREV / NEXT PATTERN, the 4 sample rows
 *   pop-ups: LIBRARY, FILTERS (SUBJECT, MUSICAL NOTE lists), ITEM, TRACK SETTINGS, ITEM DETAILS, PATTERNS
 * Every tile's place comes from data/layout.txt (the user's own places; tools/layout-editor.html writes it).
 * Look: MORI's colours (sunskiefer/MORI web/editor.html, skinart/bt_on.png), dark, a soft gold light, see-through panels.
 * Text sizes: Meta4MPCXXL 0.1.2's (26 px at the very least). Everything it does goes to data/samplelib.log. */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <drm/drm_fourcc.h>
#include <linux/input.h>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
#include "samplelib.h"
#include "frame_hook.h"

/* 0.2.7: the Gen2 MPCs (aarch64) draw inside MPC's plugin page only (rows OV_TOP .. OV_TOP + PAGE_H of SAMPLELIB's screen):
 * MPC's own bars stay above it there, so nothing of ours may sit under them. The page has its own places (data/layout-gen2.txt)
 * and is painted into MPC's picture from the start. The Force and the Gen1 MPCs (armv7) are as before: the whole screen. */
#if defined(__aarch64__)
#define PAGE_ONLY 1
#else
#define PAGE_ONLY 0
#endif
#define LAYOUT_FILE (PAGE_ONLY ? "layout-gen2.txt" : "layout.txt")

typedef struct { uint32_t handle, pitch, fb_id; uint64_t size; uint8_t *map; } ovl_buf_t;
typedef struct {
    sl_t *w;
    int fd, crtc_index;
    uint32_t crtc_id, plane_id, format, disp_w, disp_h;
    uint64_t zpos_max;
    int has_zpos;
    ovl_buf_t buf[2];
    int bufd, pw, ph;
    int fb_err_logged, fb_logged, fmt_unknown, no_vblank;
    int have_page, rot, lw, lh, box_x, box_y, pl_x, pl_y, on_screen;
    int ov_x, ov_y, ov_w, ov_h;   /* SAMPLELIB's screen on MPC's (landscape) screen: the page plus MPC's bars, clipped */
    unsigned fb_w, fb_h, geom;
    uint32_t primary;
    int frame_mode;
    uint32_t *fpx;
    pthread_t thread;
    int started;
} overlay_t;

static void logf_(overlay_t *o, const char *fmt, ...) {
    char t[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    sl_log(o->w, "screen: %s", t);
}

#include "wsb_drm.inc"

/* ================================================================ where the page is */
static inline void ui_to_fb(int rot, int lw, int lh, int u, int v, int *x, int *y) {
    switch (rot) {
    case 0: *x = u; *y = v; break;
    case 1: *x = lh - 1 - v; *y = u; break;
    case 2: *x = lw - 1 - u; *y = lh - 1 - v; break;
    default: *x = v; *y = lw - 1 - u; break;
    }
}
static inline void fb_to_ui_f(int rot, int lw, int lh, float x, float y, float *u, float *v) {
    switch (rot) {
    case 0: *u = x; *v = y; break;
    case 1: *u = y; *v = (float)lh - x; break;
    case 2: *u = (float)lw - x; *v = (float)lh - y; break;
    default: *u = (float)lw - y; *v = x; break;
    }
}
static int marker_rot(const fbmap_t *m, int rot, int lw, int lh, int u, int v, const uint8_t mk[4][3]) {
    for (int k = 0; k < 4; k++) {
        int x, y;
        uint8_t c[3];
        ui_to_fb(rot, lw, lh, u + (k & 1), v + (k >> 1), &x, &y);
        if (!px_rgb(m, x, y, c) || !near_(c, mk[k])) return 0;
    }
    return 1;
}
static int page_here(const fbmap_t *m, int rot, int lw, int lh, int ox, int oy) {
    return marker_rot(m, rot, lw, lh, ox, oy, MARK_TL) && marker_rot(m, rot, lw, lh, ox + PAGE_W - 2, oy + PAGE_H - 2, MARK_BR);
}
static int page_known(const fbmap_t *m, const overlay_t *o) {
    return marker_rot(m, o->rot, o->lw, o->lh, o->box_x, o->box_y, MARK_TL) ||
           marker_rot(m, o->rot, o->lw, o->lh, o->box_x + PAGE_W - 2, o->box_y + PAGE_H - 2, MARK_BR);
}
static int find_page(const fbmap_t *m, int *rot, int *lw, int *lh, int *ox, int *oy) {
    for (int r = 0; r < 4; r++) {
        int LW = (r & 1) ? (int)m->h : (int)m->w, LH = (r & 1) ? (int)m->w : (int)m->h;
        if (LW < PAGE_W - 4 || LH < PAGE_H - 4) continue;
        for (int y0 = -2; y0 <= LH - PAGE_H + 2; y0++)
            for (int x0 = -2; x0 <= LW - PAGE_W + 2; x0++)
                if (page_here(m, r, LW, LH, x0, y0)) { *rot = r; *lw = LW; *lh = LH; *ox = x0; *oy = y0; return 1; }
    }
    return 0;
}
/* SAMPLELIB's screen: the page's place, OV_TOP rows higher, OV_H tall (the whole Force screen), clipped to MPC's screen */
static int compute_plane(overlay_t *o) {
    int x0 = o->box_x, y0 = o->box_y - (PAGE_ONLY ? 0 : OV_TOP), x1 = x0 + OV_W, y1 = y0 + (PAGE_ONLY ? PAGE_H : OV_H);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > o->lw) x1 = o->lw;
    if (y1 > o->lh) y1 = o->lh;
    o->ov_x = x0; o->ov_y = y0; o->ov_w = x1 - x0; o->ov_h = y1 - y0;
    int xa, ya, xb, yb;
    ui_to_fb(o->rot, o->lw, o->lh, x0, y0, &xa, &ya);
    ui_to_fb(o->rot, o->lw, o->lh, x1 - 1, y1 - 1, &xb, &yb);
    o->pl_x = xa < xb ? xa : xb;
    o->pl_y = ya < yb ? ya : yb;
    o->pw = abs(xa - xb) + 1;
    o->ph = abs(ya - yb) + 1;
    if (o->ov_w < PAGE_W || o->ov_h < PAGE_H || o->pw > o->bufd || o->ph > o->bufd || o->pl_x < 0 || o->pl_y < 0 ||
        o->pl_x + o->pw > (int)o->fb_w || o->pl_y + o->ph > (int)o->fb_h) {
        logf_(o, "SAMPLELIB's screen does not fit on the display: plane %d,%d %dx%d on %ux%u", o->pl_x, o->pl_y, o->pw, o->ph, o->fb_w, o->fb_h);
        return -1;
    }
    o->geom++;
    return 0;
}
static int locate(overlay_t *o, int full) {
    fbmap_t m;
    if (scanout_open(o, &m)) { o->fmt_unknown = o->fb_err_logged > 0; return 0; }
    o->fmt_unknown = 0;
    o->fb_w = m.w; o->fb_h = m.h;
    int on = 0;
    if (o->have_page) on = page_known(&m, o);
    if (!on && full) {
        int r, lw, lh, ox, oy;
        if (find_page(&m, &r, &lw, &lh, &ox, &oy)) {
            int moved = !o->have_page || r != o->rot || lw != o->lw || ox != o->box_x || oy != o->box_y;
            o->rot = r; o->lw = lw; o->lh = lh; o->box_x = ox; o->box_y = oy;
            if (compute_plane(o) == 0) {
                o->have_page = 1; on = 1;
                if (moved) logf_(o, "SAMPLELIB's page found: display %ux%u, MPC's %dx%d screen turned %s, page at %d,%d; screen %d,%d %dx%d; plane %d,%d %dx%d",
                                 m.w, m.h, lw, lh, r == 0 ? "not at all" : r == 1 ? "90 clockwise" : r == 2 ? "180" : "90 anticlockwise",
                                 ox, oy, o->ov_x, o->ov_y, o->ov_w, o->ov_h, o->pl_x, o->pl_y, o->pw, o->ph);
            } else o->have_page = 0;
        }
    }
    scanout_close(&m);
    return on;
}

/* ================================================================ drawing (land: OV_W x OV_H, ARGB) */
static uint32_t *land, *bgimg;
#define COL(r, g, b) (0xFF000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
/* MORI's colours */
#define C_BG COL(0x0b, 0x0b, 0x0a)
#define C_PANEL COL(0x15, 0x15, 0x13)
#define C_LINE COL(0x3a, 0x34, 0x27)
#define C_GOLD COL(0xdc, 0xbd, 0x85)
#define C_LIT COL(0xe7, 0xcb, 0x8f)
#define C_LIT2 COL(0x99, 0x7e, 0x5d)
#define C_INK COL(0xef, 0xe9, 0xdc)
#define C_DIM COL(0x9a, 0x92, 0x7f)
#define C_SEL COL(0x2a, 0x25, 0x18)
#define C_WHITE COL(255, 255, 255)
#define C_BLACK COL(0, 0, 0)

static inline uint32_t mix(uint32_t d, uint32_t c, int a) {   /* a 0..256 */
    if (a <= 0) return d;
    if (a >= 256) return c | 0xFF000000u;
    uint32_t rb = ((((c & 0xFF00FF) * (uint32_t)a) + ((d & 0xFF00FF) * (uint32_t)(256 - a))) >> 8) & 0xFF00FF;
    uint32_t g = ((((c & 0x00FF00) * (uint32_t)a) + ((d & 0x00FF00) * (uint32_t)(256 - a))) >> 8) & 0x00FF00;
    return 0xFF000000u | rb | g;
}
static uint32_t lerpc(uint32_t a, uint32_t b, float t) {
    int ar = a >> 16 & 255, ag = a >> 8 & 255, ab = a & 255, br = b >> 16 & 255, bg = b >> 8 & 255, bb = b & 255;
    return COL(ar + (int)((br - ar) * t), ag + (int)((bg - ag) * t), ab + (int)((bb - ab) * t));
}

/* a rounded rectangle, filled with col (or a top-to-bottom fade col -> col2), alpha 0..256, antialiased corners */
static void rrect(int x, int y, int w, int h, int r, uint32_t col, uint32_t col2, int alpha) {
    if (w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= OV_H) continue;
        uint32_t c = col2 ? lerpc(col, col2, h > 1 ? (float)j / (float)(h - 1) : 0) : col;
        uint32_t *row = land + (size_t)yy * OV_W;
        float cy = j < r ? (float)(r - j) - 0.5f : j >= h - r ? (float)(j - (h - r)) + 0.5f : 0;
        for (int i = 0; i < w; i++) {
            int xx = x + i;
            if (xx < 0 || xx >= OV_W) continue;
            int a = alpha;
            if (cy > 0) {
                float cx = i < r ? (float)(r - i) - 0.5f : i >= w - r ? (float)(i - (w - r)) + 0.5f : 0;
                if (cx > 0) {
                    float d = sqrtf(cx * cx + cy * cy) - (float)r;
                    if (d >= 0.5f) continue;
                    if (d > -0.5f) a = (int)(a * (0.5f - d));
                }
            }
            row[xx] = mix(row[xx], c, a);
        }
    }
}
/* the outline of a rounded rectangle, t pixels wide */
static void rframe(int x, int y, int w, int h, int r, int t, uint32_t col, int alpha) {
    if (w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int band = r > t ? r : t;   /* columns that can be on the frame in the middle rows */
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= OV_H) continue;
        uint32_t *row = land + (size_t)yy * OV_W;
        float cy = j < r ? (float)(r - j) - 0.5f : j >= h - r ? (float)(j - (h - r)) + 0.5f : 0;
        int edge_row = j < t || j >= h - t;
        int whole = edge_row || cy > 0;
        for (int i = 0; i < w; i++) {
            if (!whole && i == band && w - band > band) i = w - band;   /* skip the inside of the middle rows */
            int xx = x + i;
            if (xx < 0 || xx >= OV_W) continue;
            float cx = i < r ? (float)(r - i) - 0.5f : i >= w - r ? (float)(i - (w - r)) + 0.5f : 0;
            int a = 0;
            if (cy > 0 && cx > 0) {
                float d = sqrtf(cx * cx + cy * cy) - (float)r;
                float in = d + (float)t;
                if (d < 0.5f && in > -0.5f) {
                    float cov = 1.0f;
                    if (d > -0.5f) cov *= (0.5f - d);
                    if (in < 0.5f) cov *= (in + 0.5f);
                    a = (int)(alpha * cov);
                }
            } else if (edge_row || i < t || i >= w - t) a = alpha;
            if (a) row[xx] = mix(row[xx], col, a);
        }
    }
}
/* a soft light around a rectangle (layers of fading outlines) */
static void glow(int x, int y, int w, int h, int r, uint32_t col, int strength, int spread) {
    for (int k = spread; k >= 1; k -= 2) {
        int a = strength * (spread - k + 1) / (spread * 3);
        rframe(x - k, y - k, w + 2 * k, h + 2 * k, r + k, 2, col, a);
    }
}
static void blend_fill(int x, int y, int w, int h, uint32_t col, int alpha) {
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= OV_H) continue;
        uint32_t *row = land + (size_t)yy * OV_W;
        for (int i = 0; i < w; i++) { int xx = x + i; if (xx >= 0 && xx < OV_W) row[xx] = mix(row[xx], col, alpha); }
    }
}

/* the page background: near-black with two soft gold lights (made once) */
static void make_bg(void) {
    bgimg = malloc((size_t)OV_W * OV_H * 4);
    if (!bgimg) return;
    for (int y = 0; y < OV_H; y++)
        for (int x = 0; x < OV_W; x++) {
            float dx1 = (x - 0.15f * OV_W) / (0.6f * OV_W), dy1 = (y + 0.15f * OV_H) / (0.75f * OV_H);
            float dx2 = (x - 1.05f * OV_W) / (0.5f * OV_W), dy2 = (y - 1.15f * OV_H) / (0.6f * OV_H);
            float a1 = 1.0f - sqrtf(dx1 * dx1 + dy1 * dy1), a2 = 1.0f - sqrtf(dx2 * dx2 + dy2 * dy2);
            a1 = a1 < 0 ? 0 : a1 * a1 * 0.30f;
            a2 = a2 < 0 ? 0 : a2 * a2 * 0.16f;
            bgimg[(size_t)y * OV_W + x] = mix(mix(C_BG, C_GOLD, (int)(a1 * 256)), C_GOLD, (int)(a2 * 256));
        }
}

/* ---- text: Titillium Web SemiBold (OFL) through stb_truetype; sizes 26, 30, 34, 42 */
typedef struct { int px, ok, ascent; float scale; uint8_t *bm[96]; int w[96], h[96], xo[96], yo[96], adv[96]; } face_t;
static stbtt_fontinfo g_font;
static uint8_t *g_ttf;
static int g_font_ok;
static face_t g_faces[6];

static void font_load(sl_t *s) {
    char p[700];
    snprintf(p, sizeof p, "%s/TitilliumWeb-SemiBold.ttf", s->data_dir);
    FILE *f = fopen(p, "rb");
    if (!f) { sl_log(s, "font %s: %s", p, strerror(errno)); return; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    g_ttf = malloc((size_t)n);
    if (g_ttf && fread(g_ttf, 1, (size_t)n, f) == (size_t)n && stbtt_InitFont(&g_font, g_ttf, stbtt_GetFontOffsetForIndex(g_ttf, 0))) g_font_ok = 1;
    fclose(f);
    sl_log(s, "font %s", g_font_ok ? "loaded" : "NOT readable");
}
static face_t *face(int px) {
    for (int i = 0; i < 6; i++) if (g_faces[i].ok && g_faces[i].px == px) return &g_faces[i];
    for (int i = 0; i < 6; i++) if (!g_faces[i].ok) {
        face_t *fc = &g_faces[i];
        fc->px = px;
        fc->scale = stbtt_ScaleForPixelHeight(&g_font, (float)px);
        int asc, desc, gap;
        stbtt_GetFontVMetrics(&g_font, &asc, &desc, &gap);
        fc->ascent = (int)lroundf(asc * fc->scale);
        for (int c = 32; c < 128; c++) {
            int adv, lsb;
            stbtt_GetCodepointHMetrics(&g_font, c, &adv, &lsb);
            fc->adv[c - 32] = (int)lroundf(adv * fc->scale);
            fc->bm[c - 32] = stbtt_GetCodepointBitmap(&g_font, 0, fc->scale, c, &fc->w[c - 32], &fc->h[c - 32], &fc->xo[c - 32], &fc->yo[c - 32]);
        }
        fc->ok = 1;
        return fc;
    }
    return &g_faces[0];
}
static int glyph(int c) { if (c < 32 || c > 126) c = c >= 0xC0 ? '?' : ' '; return c; }
static int text_w(int px, const char *s) {
    if (!g_font_ok) return (int)strlen(s) * px / 2;
    face_t *fc = face(px);
    int x = 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 0x80 && c < 0xC0) continue;   /* the rest of a UTF-8 letter: drawn as one '?' */
        x += fc->adv[glyph(c) - 32];
    }
    return x;
}
/* text at (x, top), clipped to clip_w (an ellipsis when it doesn't fit); bold: drawn twice, one pixel apart */
static int text_(int x, int top, int px, const char *s, uint32_t col, int clip_w, int bold) {
    if (!g_font_ok || clip_w <= 0) return 0;
    face_t *fc = face(px);
    int full = text_w(px, s), dots = text_w(px, "..."), limit = x + clip_w;
    int cut = full > clip_w;
    int pen = x, base = top + fc->ascent;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch >= 0x80 && ch < 0xC0) continue;
        int k = glyph(ch) - 32;
        if (cut && pen + fc->adv[k] > limit - dots) { s = "..."; cut = 0; limit = x + clip_w; k = '.' - 32; }
        if (pen + fc->adv[k] > limit) break;
        const uint8_t *bm = fc->bm[k];
        for (int b = 0; b <= bold; b++)
        for (int j = 0; bm && j < fc->h[k]; j++) {
            int yy = base + fc->yo[k] + j;
            if (yy < 0 || yy >= OV_H) continue;
            for (int i = 0; i < fc->w[k]; i++) {
                int xx = pen + fc->xo[k] + i + b;
                if (xx < 0 || xx >= OV_W) continue;
                int a = bm[j * fc->w[k] + i];
                if (a) land[(size_t)yy * OV_W + xx] = mix(land[(size_t)yy * OV_W + xx], col, a + (a >> 7));
            }
        }
        pen += fc->adv[k];
        if (!*s) break;
    }
    return pen - x;
}
#define text(x, y, px, s, col, w) text_(x, y, px, s, col, w, 1)
static void text_mid(int x, int y, int w, int h, int px, const char *s, uint32_t col) {
    int tw = text_w(px, s);
    if (tw > w - 12) tw = w - 12;
    text(x + (w - tw) / 2, y + (h - px * 13 / 10) / 2, px, s, col, w - 12);
}

/* ================================================================ the layout: every tile's place (data/layout.txt) */
typedef struct { const char *id; int x, y, w, h; } box_t;
static box_t B[] = {
    /* SAMPLES */
    {"s_title", 24, 24, 216, 80}, {"s_lib", 254, 24, 610, 80}, {"s_filters", 880, 24, 190, 80}, {"s_remix", 1086, 24, 170, 80},
    {"s_pool", 24, 120, 1232, 520}, {"s_now", 24, 656, 592, 120},
    {"s_to1", 632, 656, 150, 120}, {"s_to2", 788, 656, 150, 120}, {"s_to3", 944, 656, 150, 120}, {"s_to4", 1100, 656, 156, 120},
    /* REMIX */
    {"r_back", 24, 24, 200, 76}, {"r_item", 238, 24, 520, 76}, {"r_patterns", 772, 24, 220, 76}, {"r_details", 1006, 24, 250, 76},
    {"r_play", 24, 114, 170, 76}, {"r_bpm", 208, 114, 190, 76}, {"r_shuffle", 484, 114, 248, 76}, {"r_prev", 746, 114, 248, 76},
    {"r_next", 1008, 114, 248, 76}, {"r_rows", 24, 204, 1232, 572},
    {"t1_label", 48, 218, 700, 50}, {"t1_play", 860, 218, 64, 50}, {"t1_set", 932, 218, 64, 50}, {"t1_solo", 1004, 218, 104, 50}, {"t1_mute", 1116, 218, 104, 50}, {"t1_steps", 48, 274, 1180, 60},
    {"t2_label", 48, 344, 700, 50}, {"t2_play", 860, 344, 64, 50}, {"t2_set", 932, 344, 64, 50}, {"t2_solo", 1004, 344, 104, 50}, {"t2_mute", 1116, 344, 104, 50}, {"t2_steps", 48, 400, 1180, 60},
    {"t3_label", 48, 470, 700, 50}, {"t3_play", 860, 470, 64, 50}, {"t3_set", 932, 470, 64, 50}, {"t3_solo", 1004, 470, 104, 50}, {"t3_mute", 1116, 470, 104, 50}, {"t3_steps", 48, 526, 1180, 60},
    {"t4_label", 48, 596, 700, 50}, {"t4_play", 860, 596, 64, 50}, {"t4_set", 932, 596, 64, 50}, {"t4_solo", 1004, 596, 104, 50}, {"t4_mute", 1116, 596, 104, 50}, {"t4_steps", 48, 652, 1180, 60},
    /* pop-ups */
    {"p_library", 232, 100, 680, 620}, {"p_filters", 220, 110, 840, 560}, {"p_list", 300, 90, 680, 640}, {"p_item", 236, 100, 820, 640},
    {"p_track", 120, 50, 1040, 680}, {"p_details", 200, 110, 880, 520}, {"p_patterns", 160, 60, 960, 690},
};
#define NB ((int)(sizeof B / sizeof B[0]))
static box_t *bx(const char *id) {
    for (int i = 0; i < NB; i++) if (!strcmp(B[i].id, id)) return &B[i];
    return &B[0];
}
static int inb(const box_t *b, float x, float y) { return b->w > 0 && x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h; }
static int inr(int x, int y, int w, int h, float px, float py) { return px >= x && px < x + w && py >= y && py < y + h; }
static box_t *tb(int t, const char *what) { char id[24]; snprintf(id, sizeof id, "t%d_%s", t + 1, what); return bx(id); }

static void layout_load(sl_t *s) {
    char p[700];
    snprintf(p, sizeof p, "%s/user/%s", s->data_dir, LAYOUT_FILE);   /* the user's own (kept when SAMPLELIB is updated) ... */
    FILE *f = fopen(p, "r");
    if (!f) { snprintf(p, sizeof p, "%s/%s", s->data_dir, LAYOUT_FILE); f = fopen(p, "r"); }   /* ... else the first places */
    if (!f) { sl_log(s, "no %s: every tile at its first place", LAYOUT_FILE); return; }
    sl_log(s, "layout: %s", p);
    char line[256], id[40];
    int x, y, w, h, n = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        if (sscanf(line, "%39s %d %d %d %d", id, &x, &y, &w, &h) != 5) continue;
        for (int i = 0; i < NB; i++) if (!strcmp(B[i].id, id)) { B[i].x = x; B[i].y = y; B[i].w = w; B[i].h = h; n++; }
    }
    fclose(f);
    sl_log(s, "%s: %d places read", LAYOUT_FILE, n);
}

/* ================================================================ widgets */
static int g_press_id = -1;   /* the tile a finger is on (an index into B, or 1000 + a pop-up button) */
static void tile(const box_t *b, const char *label, int lit, int pressed) {
    if (lit) {
        glow(b->x, b->y, b->w, b->h, 16, C_GOLD, 150, 12);
        rrect(b->x, b->y, b->w, b->h, 16, C_LIT, C_LIT2, 256);
        rframe(b->x, b->y, b->w, b->h, 16, 1, C_WHITE, 90);
        text_mid(b->x, b->y, b->w, b->h, 30, label, C_BG);
    } else {
        rrect(b->x, b->y, b->w, b->h, 16, C_WHITE, 0, pressed ? 46 : 14);
        rframe(b->x, b->y, b->w, b->h, 16, 1, C_WHITE, pressed ? 80 : 36);
        blend_fill(b->x + 16, b->y + 1, b->w - 32, 1, C_WHITE, 26);   /* the light on the top edge */
        text_mid(b->x, b->y, b->w, b->h, 30, label, C_INK);
    }
}
static void glass(int x, int y, int w, int h, int r) {
    glow(x, y + 6, w, h, r, C_BLACK, 200, 14);
    rrect(x, y, w, h, r, C_WHITE, 0, 9);
    rframe(x, y, w, h, r, 1, C_WHITE, 30);
}
static void readout(int x, int y, int w, int h) {
    glow(x, y, w, h, 16, C_GOLD, 60, 10);
    rrect(x, y, w, h, 16, C_SEL, 0, 160);
    rframe(x, y, w, h, 16, 1, C_GOLD, 90);
}

/* ================================================================ lists (pop-ups) */
typedef struct { int top, sel, n; float drag_y; } list_t;
static list_t L_lib, L_subj, L_note, L_item, L_pat;
#define ROW_H 76
static int list_rows(int h) { return h / (ROW_H + 8); }
static void list_keep(list_t *l, int rows) {
    if (l->sel >= l->n) l->sel = l->n - 1;
    if (l->sel < 0) l->sel = 0;
    if (l->sel < l->top) l->top = l->sel;
    if (l->sel >= l->top + rows) l->top = l->sel - rows + 1;
    if (l->top > l->n - rows) l->top = l->n - rows;
    if (l->top < 0) l->top = 0;
}
typedef const char *(*row_fn)(sl_t *s, int i, char *buf, int len, int *current);
static void draw_list(sl_t *s, list_t *l, int x, int y, int w, int h, row_fn fn) {
    int rows = list_rows(h);
    for (int r = 0; r < rows; r++) {
        int i = l->top + r;
        if (i >= l->n) break;
        char buf[300];
        int cur = 0;
        const char *t = fn(s, i, buf, sizeof buf, &cur);
        int yy = y + r * (ROW_H + 8);
        if (i == l->sel) {
            glow(x, yy, w, ROW_H, 14, C_GOLD, 110, 10);
            rrect(x, yy, w, ROW_H, 14, COL(0x46, 0x3c, 0x28), COL(0x2a, 0x25, 0x18), 230);
            rframe(x, yy, w, ROW_H, 14, 2, C_LIT, 256);
        } else {
            rrect(x, yy, w, ROW_H, 14, C_WHITE, 0, 13);
            rframe(x, yy, w, ROW_H, 14, 1, C_WHITE, 30);
        }
        int cw = cur ? text_w(26, "CURRENT") + 24 : 0;
        text(x + 24, yy + (ROW_H - 39) / 2, 30, t, i == l->sel ? C_WHITE : C_INK, w - 48 - cw);
        if (cur) text(x + w - cw, yy + (ROW_H - 34) / 2, 26, "CURRENT", C_LIT, cw - 12);
    }
}
static int list_hit(list_t *l, int y0, int h, float y) {
    int rows = list_rows(h);
    if (y < y0 || y >= y0 + rows * (ROW_H + 8)) return -1;
    int i = l->top + (int)((y - y0) / (ROW_H + 8));
    return i < l->n ? i : -1;
}

static const char *row_lib(sl_t *s, int i, char *b, int n, int *cur) { *cur = i == s->lib_i; snprintf(b, (size_t)n, "%s", s->libs[i].title); return b; }
/* how many clips of the pool each subject covers (some cover every clip, so picking them changes nothing) */
static const sl_lib_t *g_cnt_lib;
static int g_cnt_fill = -1;
static int *g_subj_cnt;
static void subj_counts(sl_t *s) {
    sl_lib_t *l = s->lib;
    if (!l || (g_cnt_lib == l && g_cnt_fill == l->nfill)) return;
    g_cnt_fill = l->nfill;
    free(g_subj_cnt);
    g_subj_cnt = calloc((size_t)l->nsubj + 1, sizeof(int));
    g_cnt_lib = l;
    if (!g_subj_cnt) return;
    for (int c = 0; c < l->ncell; c++) {
        int it = l->cells[c].item;
        if (it < 0) continue;
        if (it < 0 || it >= l->nitem) continue;
        for (int k = 0; k < l->items[it].nsub; k++) { int sj = l->items[it].subs[k]; if (sj >= 0 && sj < l->nsubj) g_subj_cnt[sj]++; }
    }
}
static const char *row_subj(sl_t *s, int i, char *b, int n, int *cur) {
    *cur = (i - 1) == s->f_subject;
    subj_counts(s);
    if (i == 0) snprintf(b, (size_t)n, "ALL  %d CLIPS", s->lib->ncell);
    else snprintf(b, (size_t)n, "%d  %s", g_subj_cnt ? g_subj_cnt[i - 1] : 0, s->lib->subj[i - 1]);
    return b;
}
static const char *row_note(sl_t *s, int i, char *b, int n, int *cur) {
    *cur = (i - 1) == s->f_note;
    snprintf(b, (size_t)n, "%s", i == 0 ? "ALL" : s->lib->notes[i - 1]);
    return b;
}
static const char *row_item(sl_t *s, int i, char *b, int n, int *cur) { *cur = i == s->remix_i; snprintf(b, (size_t)n, "%s", s->lib->remix[i].title); return b; }
static int g_nfac;
static const char *row_pat(sl_t *s, int i, char *b, int n, int *cur) {
    *cur = 0;
    char nm[120];
    sl_pat_name(s, i, nm, sizeof nm);
    snprintf(b, (size_t)n, "%s  %s", i < g_nfac ? "FACTORY" : "YOURS", nm);
    return b;
}

/* ================================================================ pages */
static double now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6; }
#define CELL 44
#define PITCH 48
static void pool_view(int *vx, int *vy, int *vw, int *vh) {
    box_t *p = bx("s_pool");
    *vx = p->x + 20; *vy = p->y + 60; *vw = p->w - 40; *vh = p->h - 80;
}
static void pool_clamp(sl_t *s) {
    sl_lib_t *l = s->lib;
    if (!l) return;
    int vx, vy, vw, vh;
    pool_view(&vx, &vy, &vw, &vh);
    float mx = (float)(l->cols * PITCH - vw), my = (float)(l->rows * PITCH - vh);
    if (mx < 0) mx = 0;
    if (my < 0) my = 0;
    if (s->pool_x < 0) s->pool_x = 0;
    if (s->pool_y < 0) s->pool_y = 0;
    if (s->pool_x > mx) s->pool_x = mx;
    if (s->pool_y > my) s->pool_y = my;
}
static void pool_show_cell(sl_t *s, int cell) {
    sl_lib_t *l = s->lib;
    if (!l || cell < 0) return;
    int vx, vy, vw, vh;
    pool_view(&vx, &vy, &vw, &vh);
    float cx = (float)(cell % l->cols) * PITCH, cy = (float)(cell / l->cols) * PITCH;
    if (cx < s->pool_x) s->pool_x = cx;
    if (cx + CELL > s->pool_x + vw) s->pool_x = cx + CELL - vw;
    if (cy < s->pool_y) s->pool_y = cy;
    if (cy + CELL > s->pool_y + vh) s->pool_y = cy + CELL - vh;
    pool_clamp(s);
}

static void draw_samples(sl_t *s) {
    sl_lib_t *l = s->lib;
    box_t *b = bx("s_title");
    text(b->x, b->y + (b->h - 44) / 2, 34, "SAMPLELIB", C_WHITE, b->w);
    b = bx("s_lib");
    int pressed = g_press_id == (int)(b - B);
    rrect(b->x, b->y, b->w, b->h, 16, C_WHITE, 0, pressed ? 46 : 14);
    rframe(b->x, b->y, b->w, b->h, 16, 1, C_WHITE, 36);
    int lw = text(b->x + 24, b->y + (b->h - 34) / 2, 26, "LIBRARY", C_DIM, 200);
    text(b->x + 24 + lw + 18, b->y + (b->h - 39) / 2, 30, l ? l->title : "-", C_INK, b->w - lw - 100);
    text(b->x + b->w - 44, b->y + (b->h - 34) / 2, 26, "v", C_GOLD, 30);
    b = bx("s_filters");
    int fon = l && (s->f_subject >= 0 || s->f_note >= 0 || s->f_pmin > l->pmin + 0.05f || s->f_pmax < l->pmax - 0.05f);
    tile(b, fon ? "FILTERS ON" : "FILTERS", 0, g_press_id == (int)(b - B));
    b = bx("s_remix");
    tile(b, s->pick_row >= 0 ? "DONE" : "REMIX", 1, 0);
    /* the pool */
    b = bx("s_pool");
    glass(b->x, b->y, b->w, b->h, 22);
    int nmatch = 0;
    if (l) for (int c = 0; c < l->ncell; c++) nmatch += sl_cell_active(s, c);
    char phead[220];
    int have = l ? (l->net ? l->nfill : l->ncell) : 0;
    if (l && l->net && nmatch < have) snprintf(phead, sizeof phead, "SAMPLE POOL  %d OF %d MATCH  %s", nmatch, have, l->scan_msg);
    else if (l && l->net) snprintf(phead, sizeof phead, "SAMPLE POOL  %d CLIPS  %s", have, l->scan_msg);
    else if (l && nmatch < l->ncell) snprintf(phead, sizeof phead, "SAMPLE POOL  %d OF %d MATCH", nmatch, l->ncell);
    else snprintf(phead, sizeof phead, "SAMPLE POOL  %d CLIPS", have);
    text(b->x + 20, b->y + 14, 26, phead, nmatch < have ? C_LIT : C_DIM, l && l->net ? b->w - 40 : 560);
    char hint[64];
    if (l && l->net && s->pick_row < 0) hint[0] = 0;   /* the header carries the scanner's progress instead */
    else if (s->pick_row >= 0) snprintf(hint, sizeof hint, "TAP A CLIP FOR SAMPLE %d", s->pick_row + 1);
    else snprintf(hint, sizeof hint, "TAP TO PLAY  DRAG TO MOVE  WHEEL");
    int hw = hint[0] ? text_w(26, hint) : 0;
    if (hint[0]) text(b->x + b->w - 20 - hw, b->y + 14, 26, hint, C_DIM, hw + 4);
    if (l) {
        int vx, vy, vw, vh;
        pool_view(&vx, &vy, &vw, &vh);
        int c0 = (int)(s->pool_x / PITCH), r0 = (int)(s->pool_y / PITCH);
        for (int r = r0; r < l->rows && (r * PITCH - (int)s->pool_y) < vh; r++)
            for (int c = c0; c < l->cols && (c * PITCH - (int)s->pool_x) < vw; c++) {
                int cell = r * l->cols + c;
                int x = vx + c * PITCH - (int)s->pool_x, y = vy + r * PITCH - (int)s->pool_y;
                int w = CELL, h = CELL;
                if (x < vx) { w -= vx - x; x = vx; }
                if (y < vy) { h -= vy - y; y = vy; }
                if (x + w > vx + vw) w = vx + vw - x;
                if (y + h > vy + vh) h = vy + vh - y;
                if (w <= 0 || h <= 0) continue;
                sl_cell_t *ce = &l->cells[cell];
                if (ce->item < 0) { rframe(x, y, w, h, 10, 1, C_LINE, 30); continue; }   /* not filled yet */
                if (cell == s->sel_cell) {
                    glow(x, y, w, h, 10, C_LIT, 220, 10);
                    rrect(x, y, w, h, 10, C_LIT, C_LIT2, 256);
                    rframe(x, y, w, h, 10, 3, C_WHITE, 256);
                } else if (sl_cell_active(s, cell)) {   /* a match: always clearly lit, brighter for louder clips */
                    int a = 120 + ce->bright * 136 / 100;
                    rrect(x, y, w, h, 10, C_GOLD, COL(0x46, 0x3c, 0x28), a > 256 ? 256 : a);
                    rframe(x, y, w, h, 10, 1, C_LIT, nmatch < l->ncell ? 200 : 70);
                } else {                                 /* filtered out: only a faint outline */
                    rframe(x, y, w, h, 10, 1, C_LINE, 70);
                }
            }
        blend_fill(b->x + 1, b->y + b->h - 30, b->w - 2, 29, C_BG, 90);   /* fade at the bottom edge: more below */
    }
    /* NOW PLAYING */
    b = bx("s_now");
    readout(b->x, b->y, b->w, b->h);
    char st[160] = "", t1[300] = "", cl[64] = "-";
    sl_net_busy(s, st, sizeof st);
    if (l && s->sel_cell >= 0) {
        sl_cell_t *ce = &l->cells[s->sel_cell];
        if (ce->item >= 0) {
            sl_item_t *it = &l->items[ce->item];
            snprintf(t1, sizeof t1, it->year[0] && it->title[strlen(it->title) - 1] != ')' ? "%s (%s)" : "%s", it->title, it->year);
        }
        snprintf(cl, sizeof cl, "ROW %d  %02d", s->sel_cell / l->cols + 1, s->sel_cell % l->cols + 1);
    } else snprintf(t1, sizeof t1, "TAP A CLIP IN THE POOL");
    char head[200];
    snprintf(head, sizeof head, "NOW PLAYING  IN CONTEXT%s%s", st[0] ? "  -  " : "", st);
    text(b->x + 28, b->y + 16, 26, head, C_GOLD, b->w - 300);
    text(b->x + 28, b->y + 56, 34, t1, C_INK, b->w - 300);
    int cw = text_w(26, "CLIP");
    text(b->x + b->w - 28 - cw, b->y + 16, 26, "CLIP", C_DIM, cw + 4);
    int vw2 = text_w(34, cl);
    text(b->x + b->w - 28 - vw2, b->y + 56, 34, cl, C_WHITE, vw2 + 4);
    /* TO SAMPLE 1-4: the selected clip into a lane; each shows what its lane holds */
    for (int t = 0; t < NTRK; t++) {
        char id[8], lab[16];
        snprintf(id, sizeof id, "s_to%d", t + 1);
        snprintf(lab, sizeof lab, "TO SAMPLE %d", t + 1);
        box_t *tb2 = bx(id);
        int pressed = g_press_id == (int)(tb2 - B);
        rrect(tb2->x, tb2->y, tb2->w, tb2->h, 16, C_WHITE, 0, pressed ? 46 : 14);
        rframe(tb2->x, tb2->y, tb2->w, tb2->h, 16, 1, pressed ? C_LIT : C_WHITE, pressed ? 200 : 36);
        blend_fill(tb2->x + 16, tb2->y + 1, tb2->w - 32, 1, C_WHITE, 26);
        text_mid(tb2->x, tb2->y + 6, tb2->w, 48, 26, lab, C_GOLD);
        const char *now = "-";
        char place[32];
        sl_track_t *k = &s->trk[t];
        if (l && k->cell >= 0 && k->cell < l->ncell && l->cols > 0) {   /* the clip's place in the pool: two clips never look alike */
            snprintf(place, sizeof place, "ROW %d  %02d", k->cell / l->cols + 1, k->cell % l->cols + 1);
            now = place;
        } else if (l && k->item >= 0 && k->item < l->nitem && l->items[k->item].title) now = l->items[k->item].title;
        else if (s->pend[t].valid) now = "LOADING";
        text_mid(tb2->x, tb2->y + 58, tb2->w, 48, 26, now, C_INK);
    }
}

static void fmt_time(char *b, int n, double sec) {
    int m = (int)(sec / 60);
    snprintf(b, (size_t)n, "%d:%06.3f", m, sec - m * 60);
}
static double g_hit_until[NTRK];
static uint32_t g_hits_seen[NTRK];

static void sliders_icon(int x, int y, int w, int h, uint32_t col) {
    int cx = x + w / 2, cy = y + h / 2;
    for (int k = -1; k <= 1; k++) {
        int lx = cx + k * 9;
        blend_fill(lx - 1, cy - 13, 3, 26, col, 256);
        int ky = cy + (k == -1 ? 5 : k == 0 ? -5 : 2);
        rrect(lx - 5, ky - 3, 11, 7, 3, col, 0, 256);
    }
}
static void draw_remix(sl_t *s) {
    sl_lib_t *l = s->lib;
    box_t *b = bx("r_back");
    tile(b, "< SAMPLES", 0, g_press_id == (int)(b - B));
    b = bx("r_item");
    rrect(b->x, b->y, b->w, b->h, 16, C_WHITE, 0, g_press_id == (int)(b - B) ? 46 : 14);
    rframe(b->x, b->y, b->w, b->h, 16, 1, C_WHITE, 36);
    int lw = text(b->x + 24, b->y + (b->h - 34) / 2, 26, "ITEM", C_DIM, 120);
    text(b->x + 24 + lw + 16, b->y + (b->h - 39) / 2, 30, l && l->nremix ? l->remix[s->remix_i].title : "-", C_INK, b->w - lw - 96);
    text(b->x + b->w - 44, b->y + (b->h - 34) / 2, 26, "v", C_GOLD, 30);
    b = bx("r_patterns"); tile(b, "PATTERNS", 0, g_press_id == (int)(b - B));
    b = bx("r_details"); tile(b, "ITEM DETAILS", 0, g_press_id == (int)(b - B));
    b = bx("r_play"); tile(b, s->host_playing ? "FORCE" : s->seq_on ? "STOP" : "PLAY", 1, 0);
    b = bx("r_bpm");
    readout(b->x, b->y, b->w, b->h);
    text(b->x + 22, b->y + (b->h - 34) / 2, 26, "BPM", C_DIM, 80);
    char bpm[16];
    snprintf(bpm, sizeof bpm, "%.0f", s->host_bpm > 0 ? s->host_bpm : 90.0);
    int bw = text_w(42, bpm);
    text(b->x + b->w - 22 - bw, b->y + (b->h - 55) / 2, 42, bpm, C_WHITE, bw + 4);
    b = bx("r_shuffle"); tile(b, "SHUFFLE ITEM", 0, g_press_id == (int)(b - B));
    b = bx("r_prev"); tile(b, "PREV PATTERN", 0, g_press_id == (int)(b - B));
    b = bx("r_next"); tile(b, "NEXT PATTERN", 0, g_press_id == (int)(b - B));
    b = bx("r_rows");
    glass(b->x, b->y, b->w, b->h, 22);
    if (!l) return;
    {   /* the pads: which notes play which row, and the last one that came in */
        char pl[200];
        int ln = s->last_note, lr = s->last_note_row;
        if (ln < 0) snprintf(pl, sizeof pl, "PADS PLAY SAMPLE %d CHROMATICALLY  MIDDLE PAD = ITS PITCH  TAP A SAMPLE NAME TO CHOOSE", s->pad_trk + 1);
        else if (lr < 0) snprintf(pl, sizeof pl, "PADS  LAST NOTE %d  OUTSIDE 36-99, PLAYS NOTHING", ln);
        else snprintf(pl, sizeof pl, "PADS  SAMPLE %d  LAST NOTE %d  %+d SEMITONES", s->pad_trk + 1, ln, ln - PAD_ROOT);
        text(b->x + 24, b->y + b->h - 48, 26, pl, lr < 0 && ln >= 0 ? C_LIT : C_DIM, b->w - 48);
    }
    double now = now_ms();
    for (int t = 0; t < NTRK; t++) {
        sl_track_t *k = &s->trk[t];
        uint32_t hits = __atomic_load_n(&s->pad_hits[t], __ATOMIC_ACQUIRE);
        if (hits != g_hits_seen[t]) { g_hits_seen[t] = hits; g_hit_until[t] = now + 150; }
        box_t *lb = tb(t, "label");
        char st[40] = "", lab[120];
        if (k->phrase >= 0 && k->phrase < l->nphrase) fmt_time(st, sizeof st, l->phrases[k->phrase].start / 1000.0 + k->cs);
        sl_clip_t *c = k->clip;
        const char *state = !c ? "" : c->state == CL_LOADING ? "  LOADING" : c->state == CL_FAILED ? "  NO SOUND" : "";
        if (t == s->pad_trk) {   /* the sample the pads play */
            rrect(lb->x - 6, lb->y, lb->w + 6, lb->h, 12, C_GOLD, 0, 34);
            rframe(lb->x - 6, lb->y, lb->w + 6, lb->h, 12, 1, C_LIT, 160);
        }
        if (k->own && k->phrase >= 0) {   /* picked from the pool: name its item */
            const char *ttl = k->item >= 0 && k->item < l->nitem && l->items[k->item].title ? l->items[k->item].title : "";
            snprintf(lab, sizeof lab, "%s  at %s%s", ttl, st, state);
        } else snprintf(lab, sizeof lab, "starting at %s%s", st, state);
        if (now < g_hit_until[t]) { glow(lb->x, lb->y, lb->w, lb->h, 12, C_GOLD, 160, 8); rrect(lb->x, lb->y, lb->w, lb->h, 12, C_GOLD, 0, 60); }
        char sn[24];
        snprintf(sn, sizeof sn, "SAMPLE %d", t + 1);
        if (t == s->pad_trk) snprintf(sn, sizeof sn, "SAMPLE %d  PADS", t + 1);
        int w1 = text(lb->x + 6, lb->y + (lb->h - 34) / 2, 26, sn, t == s->pad_trk ? C_LIT : C_GOLD, 260);
        text(lb->x + 6 + w1 + 22, lb->y + (lb->h - 34) / 2, 26, lab, C_INK, lb->w - w1 - 40);
        box_t *pb = tb(t, "play");
        rrect(pb->x, pb->y, pb->w, pb->h, 12, C_SEL, 0, 160);
        rframe(pb->x, pb->y, pb->w, pb->h, 12, 1, C_GOLD, 120);
        text_mid(pb->x, pb->y, pb->w, pb->h, 26, ">", C_LIT);
        box_t *sb = tb(t, "set");
        rrect(sb->x, sb->y, sb->w, sb->h, 12, C_SEL, 0, 160);
        rframe(sb->x, sb->y, sb->w, sb->h, 12, 1, C_GOLD, 120);
        sliders_icon(sb->x, sb->y, sb->w, sb->h, C_LIT);
        box_t *so = tb(t, "solo");
        if (k->solo) { rrect(so->x, so->y, so->w, so->h, 12, C_LIT, C_LIT2, 256); text_mid(so->x, so->y, so->w, so->h, 26, "SOLO", C_BG); }
        else { rrect(so->x, so->y, so->w, so->h, 12, C_WHITE, 0, 16); rframe(so->x, so->y, so->w, so->h, 12, 1, C_WHITE, 36); text_mid(so->x, so->y, so->w, so->h, 26, "SOLO", C_INK); }
        box_t *mu = tb(t, "mute");
        if (k->mute) { rrect(mu->x, mu->y, mu->w, mu->h, 12, C_LIT, C_LIT2, 256); text_mid(mu->x, mu->y, mu->w, mu->h, 26, "MUTE", C_BG); }
        else { rrect(mu->x, mu->y, mu->w, mu->h, 12, C_WHITE, 0, 16); rframe(mu->x, mu->y, mu->w, mu->h, 12, 1, C_WHITE, 36); text_mid(mu->x, mu->y, mu->w, mu->h, 26, "MUTE", C_INK); }
        box_t *stp = tb(t, "steps");
        int sw = (stp->w - 12 * 8 - 3 * 20) / 16;
        for (int i = 0; i < NSTEP; i++) {
            int x = stp->x + i * (sw + 8) + (i / 4) * 12;
            int playing = s->step == i;
            if (k->pat[i]) {
                glow(x, stp->y, sw, stp->h, 12, C_GOLD, playing ? 255 : 170, 10);
                rrect(x, stp->y, sw, stp->h, 12, C_LIT, C_LIT2, 256);
                rframe(x, stp->y, sw, stp->h, 12, 2, playing ? C_WHITE : C_INK, playing ? 256 : 200);
            } else {
                rrect(x, stp->y, sw, stp->h, 12, C_WHITE, 0, playing ? 60 : 18);
                rframe(x, stp->y, sw, stp->h, 12, 1, playing ? C_GOLD : C_WHITE, playing ? 200 : 30);
            }
        }
    }
}

/* ---- pop-ups */
static void pop_frame(const box_t *b, const char *title, const char *hint) {
    blend_fill(0, 0, OV_W, OV_H, C_BLACK, 160);
    glow(b->x, b->y, b->w, b->h, 22, C_GOLD, 90, 16);
    rrect(b->x, b->y, b->w, b->h, 22, C_PANEL, 0, 238);
    rframe(b->x, b->y, b->w, b->h, 22, 1, C_GOLD, 90);
    text(b->x + 28, b->y + 22, 30, title, C_WHITE, b->w - 56);
    if (hint) { int hw = text_w(26, hint); text(b->x + b->w - 28 - hw, b->y + 26, 26, hint, C_DIM, hw + 4); }
}
/* a pop-up's buttons along its bottom edge: from the right */
typedef struct { int x, y, w, h; const char *label; int lit; } btn_t;
static btn_t g_btn[4];
static int g_nbtn;
static void pop_buttons(const box_t *b, const char **labels, const int *lit, int n) {
    int x = b->x + b->w - 28;
    g_nbtn = n;
    for (int i = 0; i < n; i++) {
        int w = text_w(30, labels[i]) + 64;
        x -= w;
        btn_t *q = &g_btn[i];
        q->x = x; q->y = b->y + b->h - 28 - 72; q->w = w; q->h = 72; q->label = labels[i]; q->lit = lit[i];
        box_t tmp = {"", q->x, q->y, q->w, q->h};
        tile(&tmp, labels[i], lit[i], g_press_id == 1000 + i);
        x -= 16;
    }
}
static int btn_hit(float x, float y) {
    for (int i = 0; i < g_nbtn; i++) if (inr(g_btn[i].x, g_btn[i].y, g_btn[i].w, g_btn[i].h, x, y)) return i;
    return -1;
}
static void list_area(const box_t *b, int *x, int *y, int *w, int *h) { *x = b->x + 24; *y = b->y + 84; *w = b->w - 48; *h = b->h - 84 - 120; }

static int g_filter_row;   /* 0 subject, 1 note, 2 min pitch, 3 max pitch */
static int g_track_row;    /* 0 volume, 1 clip start, 2 clip duration, 3 attack, 4 decay, 5 sustain, 6 release */
static int g_track_env;    /* TRACK SETTINGS shows its ENVELOPE page (rows 3..6) instead of CLIP (rows 0..2) */
/* one track setting: name, range, value, readout text */
static void track_val(sl_t *s, int row, float *val, float *lo, float *hi, char *txt, int n) {
    sl_track_t *k = &s->trk[s->pop_trk];
    switch (row) {
    case 0: *val = k->gain_db; *lo = -16; *hi = 10; snprintf(txt, (size_t)n, "%.1f dB", k->gain_db); break;
    case 1: *val = k->cs; *lo = 0; *hi = k->phrase_dur; snprintf(txt, (size_t)n, "%.3f s", k->cs); break;
    case 2: *val = k->cd; *lo = 0; *hi = k->phrase_dur; snprintf(txt, (size_t)n, "%.3f s", k->cd); break;
    case 3: *val = k->att; *lo = 0; *hi = 2000; snprintf(txt, (size_t)n, "%.0f ms", k->att); break;
    case 4: *val = k->dec; *lo = 0; *hi = 2000; snprintf(txt, (size_t)n, "%.0f ms", k->dec); break;
    case 5: *val = k->sus * 100; *lo = 0; *hi = 100; snprintf(txt, (size_t)n, "%.0f %%", k->sus * 100); break;
    default: *val = k->rel; *lo = 0; *hi = 4000; snprintf(txt, (size_t)n, "%.0f ms", k->rel); break;
    }
}
static void filter_rows(const box_t *b, int i, int *x, int *y, int *w, int *h) { *x = b->x + 24; *y = b->y + 84 + i * 88; *w = b->w - 48; *h = 80; }
static void track_rows(const box_t *b, int i, int *x, int *y, int *w, int *h) { *x = b->x + 28; *y = b->y + (PAGE_ONLY ? 102 + i * 68 : 120 + i * 84); *w = b->w - 56; *h = PAGE_ONLY ? 62 : 72; }

static void draw_pop(sl_t *s) {
    sl_lib_t *l = s->lib;
    int x, y, w, h;
    switch (s->pop) {
    case POP_LIBRARY: {
        box_t *b = bx("p_library");
        char hint[40];
        snprintf(hint, sizeof hint, "%d / %d", L_lib.sel + 1, s->nlib);
        pop_frame(b, "LIBRARY", hint);
        list_area(b, &x, &y, &w, &h);
        L_lib.n = s->nlib; list_keep(&L_lib, list_rows(h));
        draw_list(s, &L_lib, x, y, w, h, row_lib);
        const char *lb[] = {"CLOSE", "OPEN"}; int li[] = {0, 1};
        pop_buttons(b, lb, li, 2);
        break;
    }
    case POP_FILTERS: {
        box_t *b = bx("p_filters");
        pop_frame(b, "FILTERS", "TAP A ROW  WHEEL CHANGES");
        if (!l) break;
        char v[4][160];
        snprintf(v[0], sizeof v[0], "%s", s->f_subject < 0 ? "ALL" : l->subj[s->f_subject]);
        snprintf(v[1], sizeof v[1], "%s", s->f_note < 0 ? "ALL" : l->notes[s->f_note]);
        snprintf(v[2], sizeof v[2], "%.1f", s->f_pmin);
        snprintf(v[3], sizeof v[3], "%.1f", s->f_pmax);
        static const char *N[4] = {"SUBJECT", "MUSICAL NOTE", "MINIMUM PITCH", "MAXIMUM PITCH"};
        for (int i = 0; i < 4; i++) {
            filter_rows(b, i, &x, &y, &w, &h);
            int on = i == g_filter_row;
            if (on) glow(x, y, w, h, 14, C_GOLD, 100, 8);
            rrect(x, y, w, h, 14, on ? C_SEL : C_WHITE, 0, on ? 220 : 13);
            rframe(x, y, w, h, 14, on ? 2 : 1, on ? C_LIT : C_WHITE, on ? 256 : 30);
            int nw = text(x + 24, y + (h - 39) / 2, 30, N[i], C_INK, 300);
            if (i >= 2) {   /* a slider bar under the value */
                float lo = l->pmin, hi = l->pmax, val = i == 2 ? s->f_pmin : s->f_pmax;
                float t = hi > lo ? (val - lo) / (hi - lo) : 0;
                int bx0 = x + 24 + nw + 30, bw = w - (24 + nw + 30) - 200;
                rrect(bx0, y + h / 2 - 5, bw, 10, 5, C_WHITE, 0, 24);
                rrect(bx0, y + h / 2 - 5, (int)(bw * t), 10, 5, C_LIT2, C_LIT, 256);
                rrect(bx0 + (int)(bw * t) - 14, y + h / 2 - 22, 28, 44, 8, C_SEL, 0, 256);
                rframe(bx0 + (int)(bw * t) - 14, y + h / 2 - 22, 28, 44, 8, 2, C_LIT, 256);
            }
            int vw = text_w(i >= 2 ? 34 : 30, v[i]);
            int maxw = i >= 2 ? 170 : w - nw - 90;
            if (vw > maxw) vw = maxw;
            text(x + w - 24 - vw - (i < 2 ? 34 : 0), y + (h - (i >= 2 ? 44 : 39)) / 2, i >= 2 ? 34 : 30, v[i], i >= 2 ? C_WHITE : C_LIT, maxw);
            if (i < 2) text(x + w - 44, y + (h - 34) / 2, 26, "v", C_GOLD, 30);
        }
        const char *lb[] = {"DONE", "CLEAR FILTERS"}; int li[] = {1, 0};
        pop_buttons(b, lb, li, 2);
        break;
    }
    case POP_SUBJECT: case POP_NOTE: {
        box_t *b = bx("p_list");
        list_t *L = s->pop == POP_SUBJECT ? &L_subj : &L_note;
        pop_frame(b, s->pop == POP_SUBJECT ? "SUBJECT" : "MUSICAL NOTE", "WHEEL");
        if (!l) break;
        list_area(b, &x, &y, &w, &h);
        L->n = 1 + (s->pop == POP_SUBJECT ? l->nsubj : l->nnote);
        list_keep(L, list_rows(h));
        draw_list(s, L, x, y, w, h, s->pop == POP_SUBJECT ? row_subj : row_note);
        const char *lb[] = {"BACK", "USE"}; int li[] = {0, 1};
        pop_buttons(b, lb, li, 2);
        break;
    }
    case POP_ITEM: {
        box_t *b = bx("p_item");
        char hint[40];
        snprintf(hint, sizeof hint, "ITEM %d / %d", L_item.sel + 1, l ? l->nremix : 0);
        pop_frame(b, "CHOOSE AN ITEM TO SAMPLE", hint);
        if (!l) break;
        list_area(b, &x, &y, &w, &h);
        L_item.n = l->nremix; list_keep(&L_item, list_rows(h));
        draw_list(s, &L_item, x, y, w, h, row_item);
        const char *lb[] = {"CLOSE", "OPEN"}; int li[] = {0, 1};
        pop_buttons(b, lb, li, 2);
        break;
    }
    case POP_TRACK: {
        box_t *b = bx("p_track");
        sl_track_t *k = &s->trk[s->pop_trk];
        char title[64];
        snprintf(title, sizeof title, "TRACK SETTINGS  SAMPLE %d", s->pop_trk + 1);
        pop_frame(b, title, NULL);
        if (!l || k->phrase < 0 || k->phrase >= l->nphrase) break;
        char sub[300], st[40];
        fmt_time(st, sizeof st, l->phrases[k->phrase].start / 1000.0 + k->cs);
        snprintf(sub, sizeof sub, "%s  starting at %s", k->own || !l->nremix ? "CLIP FROM THE POOL" : l->remix[s->remix_i].title, st);
        text(b->x + 28, b->y + 62, 26, sub, C_DIM, b->w - 56);
        static const char *N[7] = {"VOLUME", "CLIP START", "CLIP DUR", "ATTACK", "DECAY", "SUSTAIN", "RELEASE"};
        int r0 = g_track_env ? 3 : 0, nr = g_track_env ? 4 : 3;
        for (int pos = 0; pos < nr; pos++) {
            int i = r0 + pos;
            float val, lo, hi;
            char vs[32];
            track_val(s, i, &val, &lo, &hi, vs, sizeof vs);
            track_rows(b, pos, &x, &y, &w, &h);
            int on = i == g_track_row;
            text(x, y + (h - 39) / 2, 30, N[i], on ? C_WHITE : C_INK, 230);
            int bx0 = x + 250, bw = w - 250 - 220;
            float t = hi > lo ? (val - lo) / (hi - lo) : 0;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            rrect(bx0, y + h / 2 - 7, bw, 14, 7, C_WHITE, 0, 22);
            rframe(bx0, y + h / 2 - 7, bw, 14, 7, 1, C_LINE, 256);
            glow(bx0, y + h / 2 - 7, (int)(bw * t), 14, 7, C_GOLD, 120, 6);
            rrect(bx0, y + h / 2 - 7, (int)(bw * t), 14, 7, C_LIT2, C_LIT, 256);
            int kx = bx0 + (int)(bw * t) - 22;
            glow(kx, y + 4, 44, h - 8, 12, C_GOLD, on ? 200 : 110, 8);
            rrect(kx, y + 4, 44, h - 8, 12, C_SEL, C_PANEL, 256);
            rframe(kx, y + 4, 44, h - 8, 12, 2, C_LIT, 256);
            readout(x + w - 190, y + 4, 190, h - 8);
            int vw = text_w(30, vs);
            text(x + w - 18 - vw, y + (h - 39) / 2, 30, vs, C_WHITE, vw + 4);
        }
        if (g_track_env) {   /* the envelope's shape: attack, decay to sustain over the clip, release after it */
            int wx = b->x + 28, wy = b->y + (PAGE_ONLY ? 102 + 4 * 68 + 12 : 120 + 4 * 84 + 20), ww = b->w - 56, wh = PAGE_ONLY ? 112 : 120;
            rrect(wx, wy, ww, wh, 14, COL(0x0a, 0x0a, 0x09), 0, 256);
            float clip = k->cd * 1000 > 1 ? k->cd * 1000 : 1, total = (clip > k->att + k->dec ? clip : k->att + k->dec) + k->rel;
            if (total < 1) total = 1;
            int px = -1, py = 0;
            for (int i = 0; i < ww - 16; i++) {
                float ms = total * i / (ww - 16), e;
                float gate = clip > k->att + k->dec ? clip : k->att + k->dec;
                if (ms < k->att) e = k->att > 0 ? ms / k->att : 1;
                else if (ms < k->att + k->dec) e = 1 - (1 - k->sus) * (k->dec > 0 ? (ms - k->att) / k->dec : 1);
                else if (ms < gate) e = k->sus;
                else e = k->sus * (k->rel > 0 ? 1 - (ms - gate) / k->rel : 0);
                if (e < 0) e = 0;
                int yy = wy + wh - 10 - (int)(e * (wh - 20));
                if (px >= 0) { int y0 = py < yy ? py : yy, y1 = py < yy ? yy : py; blend_fill(wx + 8 + i, y0, 3, y1 - y0 + 3, C_LIT, 256); }
                px = i; py = yy;
            }
            int gx = wx + 8 + (int)((ww - 16) * ((clip > k->att + k->dec ? clip : k->att + k->dec) / total));
            blend_fill(gx, wy + 6, 2, wh - 12, C_GOLD, 140);
            rframe(wx, wy, ww, wh, 14, 1, C_LINE, 256);
            const char *lb[] = {"CLOSE", "CLIP"}; int li[] = {1, 0};
            pop_buttons(b, lb, li, 2);
            break;
        }
        /* the site's waveform picture of this phrase, the clip lit, the rest darkened */
        int wx = b->x + 28, wy = b->y + (PAGE_ONLY ? 102 + 3 * 68 + 44 : 120 + 3 * 84 + 40), ww = b->w - 56, wh = PAGE_ONLY ? 146 : 150;
        text(wx, wy - 38, 26, "Current clip is lit below  Q-Links or sliders adjust it", C_DIM, ww);
        rrect(wx, wy, ww, wh, 14, COL(0x0a, 0x0a, 0x09), 0, 256);
        sl_pic_t *pc = l->net ? NULL : sl_net_pic(s, l->uid, l->phrases[k->phrase].file);   /* pictures exist on Citizen DJ only */
        if (pc && pc->state == CL_READY && pc->px) {
            for (int j = 0; j < wh - 8; j++) {
                int sy = j * pc->h / (wh - 8);
                for (int i = 0; i < ww - 8; i++) {
                    int sx = i * pc->w / (ww - 8);
                    uint32_t p = pc->px[(size_t)sy * pc->w + sx];
                    int a = (int)(p >> 24);
                    /* the picture's dark ink drawn in MORI's cream */
                    int lum = ((p >> 16 & 255) + (p >> 8 & 255) + (p & 255)) / 3;
                    int ink = a * (255 - lum) / 255;
                    if (ink) { uint32_t *d = land + (size_t)(wy + 4 + j) * OV_W + wx + 4 + i; *d = mix(*d, C_INK, ink); }
                }
            }
        } else text_mid(wx, wy, ww, wh, 26, l->net ? "STREAMED LIBRARY: NO PICTURE, THE LIT PART IS THE CLIP" : pc && pc->state == CL_FAILED ? "NO PICTURE OF THIS PHRASE" : "LOADING THE PICTURE", C_DIM);
        if (k->phrase_dur > 0) {
            int a0 = (int)(ww * (k->cs / k->phrase_dur)), a1 = (int)(ww * ((k->cs + k->cd) / k->phrase_dur));
            blend_fill(wx, wy, a0, wh, C_BLACK, 150);
            blend_fill(wx + a1, wy, ww - a1, wh, C_BLACK, 150);
            blend_fill(wx + a0 - 1, wy, 3, wh, C_LIT, 256);
            blend_fill(wx + a1 - 1, wy, 3, wh, C_LIT, 256);
        }
        rframe(wx, wy, ww, wh, 14, 1, C_LINE, 256);
        const char *lb[] = {"CLOSE", "ENVELOPE", "PICK CLIP"}; int li[] = {1, 0, 0};
        pop_buttons(b, lb, li, 3);
        break;
    }
    case POP_DETAILS: {
        box_t *b = bx("p_details");
        pop_frame(b, "ITEM DETAILS", NULL);
        if (!l || !l->nremix) break;
        sl_item_t *it = &l->items[l->remix[s->remix_i].item];
        const char *H[4] = {"PART OF COLLECTION", "TITLE", "CONTRIBUTORS", "DATE CREATED/PUBLISHED"};
        const char *V[4] = {l->title, it->title, it->contrib[0] ? it->contrib : "-", it->year[0] ? it->year : "-"};
        for (int i = 0; i < 4; i++) {
            int yy = b->y + 80 + i * 84;
            text(b->x + 30, yy, 26, H[i], C_GOLD, b->w - 60);
            text(b->x + 30, yy + 34, 30, V[i], C_INK, b->w - 60);
        }
        const char *lb[] = {"CLOSE"}; int li[] = {1};
        pop_buttons(b, lb, li, 1);
        break;
    }
    case POP_PATTERNS: {
        box_t *b = bx("p_patterns");
        char hint[48];
        snprintf(hint, sizeof hint, "%d FACTORY  %d YOURS", g_nfac, L_pat.n - g_nfac);
        pop_frame(b, "PATTERNS", hint);
        list_area(b, &x, &y, &w, &h);
        list_keep(&L_pat, list_rows(h));
        draw_list(s, &L_pat, x, y, w, h, row_pat);
        int user = L_pat.sel >= g_nfac && L_pat.sel < L_pat.n;
        const char *lb[] = {"CLOSE", "LOAD", "SAVE NEW", "DELETE"}; int li[] = {0, 1, 0, 0};
        pop_buttons(b, lb, li, user ? 4 : 3);
        break;
    }
    }
}

/* ================================================================ the data wheel and the Q-Links (screen thread, s->lock held) */
static double g_wheel_play_at;
void sl_wheel(sl_t *s, int steps) {
    sl_lib_t *l = s->lib;
    if (!l || !steps) return;
    switch (s->pop) {
    case POP_LIBRARY: L_lib.sel += steps; break;
    case POP_SUBJECT: L_subj.sel += steps; break;
    case POP_NOTE: L_note.sel += steps; break;
    case POP_ITEM: L_item.sel += steps; break;
    case POP_PATTERNS: L_pat.sel += steps; break;
    case POP_FILTERS: sl_q_turn(s, 3 + g_filter_row, steps); break;   /* the page's own Q-Links k4..k7 do the same */
    case POP_TRACK: sl_q_turn(s, g_track_row, steps); break;
    case POP_DETAILS: break;
    default:
        if (s->page == PG_SAMPLES) {
            int c = s->sel_cell < 0 ? 0 : s->sel_cell + steps;
            if (c < 0) c = 0;
            if (c >= l->ncell) c = l->ncell - 1;
            s->sel_cell = c;
            pool_show_cell(s, c);
            g_wheel_play_at = now_ms() + 250;   /* plays once the wheel rests */
        } else sl_pat_step(s, steps);   /* REMIX: the wheel steps through the PATTERNS list, like NEXT / PREV */
    }
    sl_redraw(s);
}

static void q_names_changed(sl_t *s) {   /* the Q-Links mean something else now: MPC reads their names again */
    s->qmap_val ^= 1;
    __atomic_or_fetch(&s->changed, 1u << 17, __ATOMIC_RELEASE);
}
static void set_pop(sl_t *s, int pop) { if (s->pop != pop) { s->pop = pop; q_names_changed(s); } sl_redraw(s); }
static void set_page(sl_t *s, int page) { if (s->page != page) { s->page = page; s->pop = POP_NONE; q_names_changed(s); } sl_redraw(s); }

/* REMIX from the pool: the clip's own item, at the sample nearest the clip (the site's "Remix this") */
static void remix_from_cell(sl_t *s) {
    sl_lib_t *l = s->lib;
    if (l && s->sel_cell >= 0) {
        sl_cell_t *ce = &l->cells[s->sel_cell];
        for (int i = 0; i < l->nremix; i++) if (l->remix[i].item == ce->item) {
            sl_remix_t *r = &l->remix[i];
            int best = 0;
            for (int k = 0; k < r->n; k++) {
                sl_sample_t *sa = &l->samps[r->samp[k]];
                if (sa->start <= ce->start && ce->start < sa->start + sa->dur) { best = k; break; }
                if (sa->start <= ce->start) best = k;
            }
            sl_set_remix(s, i, best, 0);
            break;
        }
    }
    set_page(s, PG_REMIX);
}

/* ================================================================ touch */
typedef struct input_event ev_t;
typedef struct {
    int fd, mt, minx, maxx, miny, maxy, slot;
    struct { int down, fresh, x, y, target, sub, dragged; float sx, sy, lx, ly, px, py, v0; } s[10];
} touch_t;
#define TBIT(a, n) (((a)[(n) / 8] >> ((n) % 8)) & 1)
enum { TG_NONE = -1, TG_POOL = 2000, TG_LIST, TG_FROW, TG_TSLIDE, TG_STEP, TG_OUTSIDE, TG_PATROW };

static int touch_open(overlay_t *o, touch_t *t) {
    memset(t, 0, sizeof *t);
    t->fd = -1;
    char cand[40][64];
    int nc = 0;
    snprintf(cand[nc++], 64, "/dev/input/touchscreen0");
    for (int i = 0; i < 32 && nc < 40; i++) snprintf(cand[nc++], 64, "/dev/input/event%d", i);
    for (int round = 0; round < 2; round++)
    for (int i = 0; i < nc; i++) {
        int fd = open(cand[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (round == 0) {
            uint8_t props[(INPUT_PROP_MAX + 8) / 8 + 1];
            memset(props, 0, sizeof props);
            if (ioctl(fd, EVIOCGPROP(sizeof props), props) < 0 || !TBIT(props, INPUT_PROP_DIRECT)) { close(fd); continue; }
        }
        char name[96] = "?";
        ioctl(fd, EVIOCGNAME(sizeof name), name);
        uint8_t abs_[(ABS_MAX + 8) / 8 + 1];
        memset(abs_, 0, sizeof abs_);
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs_), abs_);
        int mt = TBIT(abs_, ABS_MT_POSITION_X) && TBIT(abs_, ABS_MT_POSITION_Y);
        int st = TBIT(abs_, ABS_X) && TBIT(abs_, ABS_Y);
        if (!mt && !st) { close(fd); continue; }
        struct input_absinfo ax, ay;
        if (ioctl(fd, EVIOCGABS(mt ? ABS_MT_POSITION_X : ABS_X), &ax) || ioctl(fd, EVIOCGABS(mt ? ABS_MT_POSITION_Y : ABS_Y), &ay)) { close(fd); continue; }
        if (ax.maximum <= ax.minimum || ay.maximum <= ay.minimum) { close(fd); continue; }
        t->fd = fd; t->mt = mt;
        t->minx = ax.minimum; t->maxx = ax.maximum; t->miny = ay.minimum; t->maxy = ay.maximum;
        logf_(o, "touch: %s \"%s\": x %d..%d, y %d..%d, multitouch %d", cand[i], name, t->minx, t->maxx, t->miny, t->maxy, mt);
        return 0;
    }
    logf_(o, "touch: no touchscreen found");
    return -1;
}

static int B_index(const char *id) { return (int)(bx(id) - B); }
static int hit_page_tile(sl_t *s, float x, float y) {
    static const char *SP[] = {"s_lib", "s_filters", "s_remix", "s_to1", "s_to2", "s_to3", "s_to4"};
    static const char *RP[] = {"r_back", "r_item", "r_patterns", "r_details", "r_play", "r_shuffle", "r_prev", "r_next"};
    if (s->page == PG_SAMPLES) { for (int i = 0; i < 7; i++) if (inb(bx(SP[i]), x, y)) return B_index(SP[i]); }
    else {
        for (int i = 0; i < 8; i++) if (inb(bx(RP[i]), x, y)) return B_index(RP[i]);
        for (int t = 0; t < NTRK; t++) {
            static const char *W[] = {"play", "set", "solo", "mute", "label"};
            for (int k = 0; k < 5; k++) if (inb(tb(t, W[k]), x, y)) return (int)(tb(t, W[k]) - B);
        }
    }
    return -1;
}
static int step_at(float x, float y, int *trk) {
    for (int t = 0; t < NTRK; t++) {
        box_t *stp = tb(t, "steps");
        if (!inb(stp, x, y)) continue;
        int sw = (stp->w - 12 * 8 - 3 * 20) / 16;
        for (int i = 0; i < NSTEP; i++) {
            int sx = stp->x + i * (sw + 8) + (i / 4) * 12;
            if (x >= sx - 4 && x < sx + sw + 4) { *trk = t; return i; }
        }
    }
    return -1;
}

static void page_tap(sl_t *s, int id) {
    const char *nm = B[id].id;
    if (!strcmp(nm, "s_lib")) { L_lib.sel = s->lib_i; L_lib.top = s->lib_i - 2; set_pop(s, POP_LIBRARY); }
    else if (!strcmp(nm, "s_filters")) set_pop(s, POP_FILTERS);
    else if (!strncmp(nm, "s_to", 4)) {   /* the selected clip into that sample lane */
        int t = nm[4] - '1';
        sl_lib_t *l = s->lib;
        if (t >= 0 && t < NTRK && l && s->sel_cell >= 0 && s->sel_cell < l->ncell && l->cells[s->sel_cell].item >= 0) {
            sl_track_set_cell(s, t, s->sel_cell);
            s->pad_trk = t;   /* the pads play the clip just sent */
            sl_status(s, "SAMPLE %d: %.80s", t + 1, l->items[l->cells[s->sel_cell].item].title);
        } else sl_status(s, "HOLD A CLIP IN THE POOL FIRST, THEN TAP TO SAMPLE %d", t + 1);
    }
    else if (!strcmp(nm, "s_remix")) {
        int picked = 0;   /* clips you put in the rows (TO SAMPLE, PICK CLIP, a pattern) stay: REMIX only opens the page */
        for (int t = 0; t < NTRK; t++) if (s->trk[t].own) picked = 1;
        if (s->pick_row >= 0 || picked) { s->pick_row = -1; set_page(s, PG_REMIX); } else remix_from_cell(s);
    }
    else if (!strcmp(nm, "r_back")) { s->pick_row = -1; set_page(s, PG_SAMPLES); }
    else if (!strcmp(nm, "r_item")) { L_item.sel = s->remix_i; L_item.top = s->remix_i - 2; set_pop(s, POP_ITEM); }
    else if (!strcmp(nm, "r_patterns")) { int nf = 0; L_pat.n = sl_pat_count(s, &nf); g_nfac = nf; set_pop(s, POP_PATTERNS); }
    else if (!strcmp(nm, "r_details")) set_pop(s, POP_DETAILS);
    else if (!strcmp(nm, "r_play")) {
        if (s->host_playing) sl_status(s, "THE FORCE IS PLAYING: ITS STOP STOPS THE SEQUENCER");
        else { s->seq_on = !s->seq_on; sl_log(s, "sequencer %s", s->seq_on ? "on" : "off"); }
    }
    else if (!strcmp(nm, "r_shuffle")) { if (s->lib && s->lib->nremix) { int i = rand() % s->lib->nremix; sl_set_remix(s, i, rand() % s->lib->remix[i].n, 0); } }
    else if (!strcmp(nm, "r_prev")) sl_pat_step(s, -1);   /* the PATTERNS list: factory ones, then yours, each loaded whole */
    else if (!strcmp(nm, "r_next")) sl_pat_step(s, 1);
    else if (nm[0] == 't' && nm[2] == '_') {
        int t = nm[1] - '1';
        if (t < 0 || t >= NTRK) return;
        const char *w = nm + 3;
        if (!strcmp(w, "play")) { s->pad_trk = t; }
        if (!strcmp(w, "play")) { s->trig_vel[t] = 1.0f; __atomic_add_fetch(&s->trig_req[t], 1, __ATOMIC_RELEASE); __atomic_add_fetch(&s->pad_hits[t], 1, __ATOMIC_RELEASE); }
        else if (!strcmp(w, "set")) { s->pop_trk = t; g_track_row = 0; g_track_env = 0; set_pop(s, POP_TRACK); }
        else if (!strcmp(w, "solo")) s->trk[t].solo = !s->trk[t].solo;
        else if (!strcmp(w, "mute")) s->trk[t].mute = !s->trk[t].mute;
        else if (!strcmp(w, "label")) s->pad_trk = t;   /* the pads play this sample chromatically */
    }
    sl_redraw(s);
}

static void pop_button(sl_t *s, int i) {
    const char *lab = g_btn[i].label;
    switch (s->pop) {
    case POP_LIBRARY:
        if (!strcmp(lab, "OPEN") && L_lib.sel != s->lib_i) sl_select_lib(s, L_lib.sel);
        set_pop(s, POP_NONE);
        break;
    case POP_FILTERS:
        if (!strcmp(lab, "CLEAR FILTERS") && s->lib) { s->f_subject = s->f_note = -1; s->f_pmin = s->lib->pmin; s->f_pmax = s->lib->pmax; }
        else set_pop(s, POP_NONE);
        break;
    case POP_SUBJECT: case POP_NOTE:
        if (!strcmp(lab, "USE")) { if (s->pop == POP_SUBJECT) s->f_subject = L_subj.sel - 1; else s->f_note = L_note.sel - 1; }
        set_pop(s, POP_FILTERS);
        break;
    case POP_TRACK:
        if (!strcmp(lab, "ENVELOPE")) { g_track_env = 1; if (g_track_row < 3) g_track_row = 3; }
        else if (!strcmp(lab, "CLIP")) { g_track_env = 0; if (g_track_row > 2) g_track_row = 0; }
        else if (!strcmp(lab, "PICK CLIP")) { s->pick_row = s->pop_trk; set_page(s, PG_SAMPLES); if (s->sel_cell >= 0) pool_show_cell(s, s->sel_cell); }
        else set_pop(s, POP_NONE);
        break;
    case POP_ITEM:
        if (!strcmp(lab, "OPEN")) sl_set_remix(s, L_item.sel, 0, 0);
        set_pop(s, POP_NONE);
        break;
    case POP_PATTERNS:
        if (!strcmp(lab, "LOAD")) { sl_pat_load(s, L_pat.sel); set_pop(s, POP_NONE); }
        else if (!strcmp(lab, "SAVE NEW")) { sl_pat_save_new(s); int nf; L_pat.n = sl_pat_count(s, &nf); g_nfac = nf; L_pat.sel = L_pat.n - 1; }
        else if (!strcmp(lab, "DELETE")) { sl_pat_delete(s, L_pat.sel); int nf; L_pat.n = sl_pat_count(s, &nf); g_nfac = nf; }
        else set_pop(s, POP_NONE);
        break;
    default: set_pop(s, POP_NONE);
    }
    sl_redraw(s);
}

static box_t *pop_box(sl_t *s) {
    switch (s->pop) {
    case POP_LIBRARY: return bx("p_library");
    case POP_FILTERS: return bx("p_filters");
    case POP_SUBJECT: case POP_NOTE: return bx("p_list");
    case POP_ITEM: return bx("p_item");
    case POP_TRACK: return bx("p_track");
    case POP_DETAILS: return bx("p_details");
    case POP_PATTERNS: return bx("p_patterns");
    }
    return NULL;
}
static list_t *pop_list(sl_t *s) {
    switch (s->pop) {
    case POP_LIBRARY: return &L_lib;
    case POP_SUBJECT: return &L_subj;
    case POP_NOTE: return &L_note;
    case POP_ITEM: return &L_item;
    case POP_PATTERNS: return &L_pat;
    }
    return NULL;
}

/* a finger on a slider (filters' pitch rows, track settings): the value under it */
static void slide_to(sl_t *s, int row, float x) {
    sl_lib_t *l = s->lib;
    if (!l) return;
    int rx, ry, rw, rh;
    if (s->pop == POP_FILTERS) {
        box_t *b = bx("p_filters");
        filter_rows(b, row, &rx, &ry, &rw, &rh);
        int nw = text_w(30, row == 2 ? "MINIMUM PITCH" : "MAXIMUM PITCH");
        int bx0 = rx + 24 + nw + 30, bw = rw - (24 + nw + 30) - 200;
        float t = bw > 0 ? (x - bx0) / bw : 0;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        float v = l->pmin + t * (l->pmax - l->pmin);
        if (row == 2) s->f_pmin = v > s->f_pmax ? s->f_pmax : v;
        else s->f_pmax = v < s->f_pmin ? s->f_pmin : v;
    } else if (s->pop == POP_TRACK) {
        box_t *b = bx("p_track");
        track_rows(b, row - (g_track_env ? 3 : 0), &rx, &ry, &rw, &rh);
        int bx0 = rx + 250, bw = rw - 250 - 220;
        float t = bw > 0 ? (x - bx0) / bw : 0;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        sl_track_t *k = &s->trk[s->pop_trk];
        if (row == 0) k->gain_db = -16 + t * 26;
        else if (row == 1) { k->cs = t * k->phrase_dur; if (k->cs + k->cd > k->phrase_dur) k->cd = k->phrase_dur - k->cs; }
        else if (row == 2) { float v = t * k->phrase_dur; k->cd = v > k->phrase_dur - k->cs ? k->phrase_dur - k->cs : v; }
        else if (row == 3) k->att = t * 2000;
        else if (row == 4) k->dec = t * 2000;
        else if (row == 5) k->sus = t;
        else k->rel = t * 4000;
    }
    sl_redraw(s);
}

static void finger_down(sl_t *s, typeof(((touch_t *)0)->s[0]) *f, float x, float y) {
    f->target = TG_NONE;
    f->dragged = 0;
    if (s->pop) {
        box_t *b = pop_box(s);
        int bi = btn_hit(x, y);
        if (bi >= 0) { f->target = 1000 + bi; g_press_id = 1000 + bi; sl_redraw(s); return; }
        if (!b || !inb(b, x, y)) { f->target = TG_OUTSIDE; return; }
        list_t *L = pop_list(s);
        if (L) { int lx, ly, lw, lh; list_area(b, &lx, &ly, &lw, &lh); f->target = TG_LIST; f->v0 = (float)L->top; return; }
        if (s->pop == POP_FILTERS) {
            for (int i = 0; i < 4; i++) {
                int rx, ry, rw, rh;
                filter_rows(b, i, &rx, &ry, &rw, &rh);
                if (inr(rx, ry, rw, rh, x, y)) { g_filter_row = i; f->target = TG_FROW; f->sub = i; if (i >= 2) slide_to(s, i, x); sl_redraw(s); return; }
            }
        }
        if (s->pop == POP_TRACK) {
            int r0 = g_track_env ? 3 : 0, nr = g_track_env ? 4 : 3;
            for (int pos = 0; pos < nr; pos++) {
                int rx, ry, rw, rh, i = r0 + pos;
                track_rows(b, pos, &rx, &ry, &rw, &rh);
                if (inr(rx, ry, rw, rh, x, y)) { g_track_row = i; f->target = TG_TSLIDE; f->sub = i; if (x > rx + 240) slide_to(s, i, x); return; }
            }
        }
        return;
    }
    int id = hit_page_tile(s, x, y);
    if (id >= 0) { f->target = id; g_press_id = id; sl_redraw(s); return; }
    if (s->page == PG_SAMPLES) {
        int vx, vy, vw, vh;
        pool_view(&vx, &vy, &vw, &vh);
        if (inr(vx, vy, vw, vh, x, y)) {
            f->target = TG_POOL;
            f->sub = -1;
            sl_lib_t *l = s->lib;
            if (l) {   /* the clip under the finger plays while it is held */
                int c = (int)((x - vx + s->pool_x) / PITCH), r = (int)((y - vy + s->pool_y) / PITCH);
                float inx = fmodf(x - vx + s->pool_x, PITCH), iny = fmodf(y - vy + s->pool_y, PITCH);
                if (c >= 0 && c < l->cols && r >= 0 && r < l->rows && inx < CELL + 2 && iny < CELL + 2) {
                    f->sub = r * l->cols + c;
                    sl_play_cell(s, f->sub);
                }
            }
            return;
        }
    } else {
        int t, st = step_at(x, y, &t);
        if (st >= 0) { f->target = TG_STEP; f->sub = t * NSTEP + st; return; }
    }
}

static void finger_move(sl_t *s, typeof(((touch_t *)0)->s[0]) *f, float x, float y) {
    if (fabsf(x - f->sx) > 14 || fabsf(y - f->sy) > 14) f->dragged = 1;
    if (f->target == TG_POOL && f->dragged) {
        if (f->sub >= 0) { sl_preview_stop(s); f->sub = -1; }   /* moving the pool: the held clip stops */
        s->pool_x -= x - f->lx;
        s->pool_y -= y - f->ly;
        pool_clamp(s);
        sl_redraw(s);
    } else if (f->target == TG_LIST && f->dragged) {
        list_t *L = pop_list(s);
        if (L) {
            int top = (int)lroundf(f->v0 - (y - f->sy) / (ROW_H + 8));
            if (top != L->top) {
                int lx, ly, lw, lh;
                list_area(pop_box(s), &lx, &ly, &lw, &lh);
                int rows = list_rows(lh);
                L->top = top < 0 ? 0 : top > L->n - rows ? (L->n - rows > 0 ? L->n - rows : 0) : top;
                if (L->sel < L->top) L->sel = L->top;
                if (L->sel >= L->top + rows) L->sel = L->top + rows - 1;
                sl_redraw(s);
            }
        }
    } else if ((f->target == TG_FROW && f->sub >= 2) || f->target == TG_TSLIDE) {
        slide_to(s, f->sub, x);
    } else if (f->target >= 0 && f->target < NB) {
        int on = inb(&B[f->target], x, y);
        if (on != (g_press_id == f->target)) { g_press_id = on ? f->target : -1; sl_redraw(s); }
    } else if (f->target >= 1000 && f->target < 1004) {
        int on = btn_hit(x, y) == f->target - 1000;
        if (on != (g_press_id == f->target)) { g_press_id = on ? f->target : -1; sl_redraw(s); }
    }
}

static void finger_up(sl_t *s, typeof(((touch_t *)0)->s[0]) *f) {
    float x = f->lx, y = f->ly;
    if (f->target >= 0 && f->target < NB) { if (g_press_id == f->target) page_tap(s, f->target); }
    else if (f->target >= 1000 && f->target < 1004) { if (g_press_id == f->target) pop_button(s, f->target - 1000); }
    else if (f->target == TG_OUTSIDE) { if (!f->dragged && s->pop != POP_SUBJECT && s->pop != POP_NOTE) set_pop(s, POP_NONE); }
    else if (f->target == TG_POOL) {   /* the finger lifts: the clip stops */
        if (f->sub >= 0) {
            sl_preview_stop(s);
            if (!f->dragged && s->pick_row >= 0) sl_track_set_cell(s, s->pick_row, f->sub);   /* each tap replaces it; DONE goes back */
        }
        (void)x; (void)y;
    } else if (f->target == TG_STEP && !f->dragged) {
        int t = f->sub / NSTEP, st = f->sub % NSTEP;
        s->trk[t].pat[st] = !s->trk[t].pat[st];
    } else if (f->target == TG_LIST && !f->dragged) {
        list_t *L = pop_list(s);
        int lx, ly, lw, lh;
        list_area(pop_box(s), &lx, &ly, &lw, &lh);
        int i = L ? list_hit(L, ly, lh, y) : -1;
        if (i >= 0) {
            int again = i == L->sel;
            L->sel = i;
            /* a second tap on the chosen row does what the lit button does */
            if (again) for (int k = 0; k < g_nbtn; k++) if (g_btn[k].lit) { pop_button(s, k); break; }
        }
    } else if (f->target == TG_FROW && !f->dragged && f->sub < 2) {
        if (f->sub == 0 && s->lib && s->lib->nsubj) { L_subj.sel = s->f_subject + 1; L_subj.top = L_subj.sel - 2; set_pop(s, POP_SUBJECT); }
        else if (f->sub == 1) { L_note.sel = s->f_note + 1; L_note.top = L_note.sel - 2; set_pop(s, POP_NOTE); }
    }
    g_press_id = -1;
    f->target = TG_NONE;
    sl_redraw(s);
}

static void touch_sync(overlay_t *o, touch_t *t, int shown) {
    sl_t *s = o->w;
    float fw = (float)(o->fb_w ? o->fb_w : o->disp_w), fh = (float)(o->fb_h ? o->fb_h : o->disp_h);
    pthread_mutex_lock(&s->lock);
    for (int i = 0; i < 10; i++) {
        typeof(t->s[0]) *f = &t->s[i];
        if (!f->down) {
            if (f->target != TG_NONE) finger_up(s, f);
            f->fresh = 0;
            continue;
        }
        float dx = ((float)(f->x - t->minx) / (float)(t->maxx - t->minx)) * fw;
        float dy = ((float)(f->y - t->miny) / (float)(t->maxy - t->miny)) * fh;
        float u = 0, v = 0;
        fb_to_ui_f(o->rot, o->lw, o->lh, dx, dy, &u, &v);
        /* SAMPLELIB's screen coordinates: 0..1280 x 0..800, the page starting OV_TOP rows down */
        float lx = u - (float)o->box_x, ly = v - (float)(o->box_y - OV_TOP);
        int inside = shown && lx >= 0 && lx < OV_W && ly >= (PAGE_ONLY ? OV_TOP : 0) && ly < (PAGE_ONLY ? OV_TOP + PAGE_H : OV_H);   /* MPC's bars are MPC's */
        if (f->fresh) {
            f->fresh = 0;
            f->target = TG_NONE;
            f->sx = lx; f->sy = ly; f->lx = lx; f->ly = ly;
            if (inside) finger_down(s, f, lx, ly);
            continue;
        }
        if (f->target != TG_NONE) finger_move(s, f, lx, ly);
        f->lx = lx; f->ly = ly;
    }
    pthread_mutex_unlock(&s->lock);
}

static void touch_read(overlay_t *o, touch_t *t, int shown) {
    ev_t ev[64];
    for (;;) {
        ssize_t n = read(t->fd, ev, sizeof ev);
        if (n <= 0) { if (n < 0 && errno == ENODEV) { logf_(o, "touch: device gone"); close(t->fd); t->fd = -1; } return; }
        int cnt = (int)(n / (ssize_t)sizeof(ev_t));
        for (int k = 0; k < cnt; k++) {
            if (ev[k].type == EV_ABS) {
                int c = ev[k].code, v = ev[k].value;
                if (t->mt) {
                    if (c == ABS_MT_SLOT) t->slot = v < 0 ? 0 : v > 9 ? 9 : v;
                    else if (c == ABS_MT_TRACKING_ID) { if (v < 0) t->s[t->slot].down = 0; else { t->s[t->slot].down = 1; t->s[t->slot].fresh = 1; } }
                    else if (c == ABS_MT_POSITION_X) t->s[t->slot].x = v;
                    else if (c == ABS_MT_POSITION_Y) t->s[t->slot].y = v;
                } else {
                    if (c == ABS_X) t->s[0].x = v; else if (c == ABS_Y) t->s[0].y = v;
                }
            } else if (ev[k].type == EV_KEY && ev[k].code == BTN_TOUCH && !t->mt) {
                t->s[0].down = ev[k].value != 0;
                if (ev[k].value) t->s[0].fresh = 1;
            } else if (ev[k].type == EV_SYN && ev[k].code == SYN_REPORT) {
                touch_sync(o, t, shown);
            }
        }
    }
}

/* ================================================================ onto the display */
static int is_marker(int u, int v) {   /* u, v: SAMPLELIB's screen; the page's markers stay MPC's own in frame mode */
    int pv = v - OV_TOP;
    return (u < 2 && pv >= 0 && pv < 2) || (u >= PAGE_W - 2 && pv >= PAGE_H - 2 && pv < PAGE_H);
}
static void put_rect(overlay_t *o, int rx, int ry, int rw, int rh) {
    /* rx..: SAMPLELIB's screen; only the part on MPC's screen (ov_*) */
    int sx0 = o->ov_x - o->box_x, sy0 = o->ov_y - (o->box_y - OV_TOP);   /* where MPC's screen starts on ours (>= 0) */
    if (rx < sx0) { rw -= sx0 - rx; rx = sx0; }
    if (ry < sy0) { rh -= sy0 - ry; ry = sy0; }
    if (rx + rw > sx0 + o->ov_w) rw = sx0 + o->ov_w - rx;
    if (ry + rh > sy0 + o->ov_h) rh = sy0 + o->ov_h - ry;
    if (rw <= 0 || rh <= 0) return;
    ovl_buf_t *b = &o->buf[0];
    long stride = o->frame_mode ? o->pw : (long)(b->pitch / 4);
    uint32_t *d = o->frame_mode ? o->fpx : (uint32_t *)b->map;
    if (!d) return;
    int x0, y0, x1, y1, x2, y2;
    ui_to_fb(o->rot, o->lw, o->lh, o->ov_x, o->ov_y, &x0, &y0);
    ui_to_fb(o->rot, o->lw, o->lh, o->ov_x + 1, o->ov_y, &x1, &y1);
    ui_to_fb(o->rot, o->lw, o->lh, o->ov_x, o->ov_y + 1, &x2, &y2);
    long sa = (long)(y1 - y0) * stride + (x1 - x0), sb = (long)(y2 - y0) * stride + (x2 - x0);
    long base = (long)(y0 - o->pl_y) * stride + (x0 - o->pl_x);
    for (int j = ry; j < ry + rh; j++) {
        long row = base + (long)(j - sy0) * sb;
        const uint32_t *src = land + (size_t)j * OV_W;
        if (o->frame_mode) {
            for (int i = rx; i < rx + rw; i++) d[row + (long)(i - sx0) * sa] = is_marker(i, j) ? 0 : (src[i] | 0xFF000000u);
        } else
            for (int i = rx; i < rx + rw; i++) d[row + (long)(i - sx0) * sa] = src[i];
    }
    if (o->frame_mode) {
        int ax, ay, bx_, by;
        ui_to_fb(o->rot, o->lw, o->lh, o->ov_x + (rx - sx0), o->ov_y + (ry - sy0), &ax, &ay);
        ui_to_fb(o->rot, o->lw, o->lh, o->ov_x + (rx - sx0) + rw - 1, o->ov_y + (ry - sy0) + rh - 1, &bx_, &by);
        fh_touch(ax < bx_ ? ax : bx_, ay < by ? ay : by, abs(ax - bx_) + 1, abs(ay - by) + 1);
    }
}

/* frame mode: only the parts of the screen that differ from the last picture (full: all of it), in 64 x 32 pieces */
static uint32_t *land_was;
static void put_changed(overlay_t *o, int full) {
    if (!land_was) { land_was = malloc((size_t)OV_W * OV_H * 4); full = 1; }
    if (full || !land_was) put_rect(o, 0, 0, OV_W, OV_H);
    else for (int y = 0; y < OV_H; y += 32) {
        int from = -1;
        for (int x = 0; x <= OV_W; x += 64) {
            int diff = 0;
            for (int j = y; x < OV_W && j < y + 32 && !diff; j++)
                diff = memcmp(land + (size_t)j * OV_W + x, land_was + (size_t)j * OV_W + x, 64 * 4) != 0;
            if (diff && from < 0) from = x;
            else if (!diff && from >= 0) { put_rect(o, from, y, x - from, 32); from = -1; }
        }
    }
    if (land_was) memcpy(land_was, land, (size_t)OV_W * OV_H * 4);
    fh_flush();
}

static int plane_still_ours(overlay_t *o, uint32_t fb_id) {
    struct drm_mode_get_plane gp;
    memset(&gp, 0, sizeof gp);
    gp.plane_id = o->plane_id;
    if (xioctl(o->fd, DRM_IOCTL_MODE_GETPLANE, &gp)) return 1;
    int ok = gp.fb_id == fb_id && gp.crtc_id == o->crtc_id;
    if (o->has_zpos && o->zpos_max) {
        uint64_t z = 0;
        uint32_t pid = 0;
        if (get_prop_u64(o->fd, o->plane_id, DRM_MODE_OBJECT_PLANE, "zpos", &z, &pid, NULL, NULL) == 1 && z != o->zpos_max) {
            struct drm_mode_obj_set_property sp = {.value = o->zpos_max, .prop_id = pid, .obj_id = o->plane_id, .obj_type = DRM_MODE_OBJECT_PLANE};
            xioctl(o->fd, DRM_IOCTL_MODE_OBJ_SETPROPERTY, &sp);
            ok = 0;
        }
    }
    return ok;
}
static int frame_check(void *ctx, const uint8_t *map, uint32_t pitch, uint32_t w, uint32_t h, uint32_t fmt) {
    overlay_t *o = (overlay_t *)ctx;
    fbmap_t m;
    memset(&m, 0, sizeof m);
    m.map = (uint8_t *)map; m.pitch = pitch; m.w = w; m.h = h; m.fmt = fmt;
    return page_known(&m, o);
}
static overlay_t *g_log_ovl;
static void frame_log(const char *msg) { if (g_log_ovl) logf_(g_log_ovl, "%s", msg); }

/* ================================================================ the thread */
static void draw_all(sl_t *s) {
    if (bgimg) memcpy(land, bgimg, (size_t)OV_W * OV_H * 4);
    else for (size_t i = 0; i < (size_t)OV_W * OV_H; i++) land[i] = C_BG;
    if (s->page == PG_SAMPLES) draw_samples(s); else draw_remix(s);
    if (s->pop) draw_pop(s);
    char st[160];
    pthread_mutex_lock(&s->ui_lock);
    snprintf(st, sizeof st, "%s", s->status);
    pthread_mutex_unlock(&s->ui_lock);
    if (st[0] && !s->lib) text_mid(0, OV_H / 2 - 40, OV_W, 80, 42, st, C_INK);
}

static void *screen_thread(void *p) {
    overlay_t *o = p;
    sl_t *s = o->w;
    o->bufd = OV_W;   /* square buffers, big enough for the screen turned either way */
    font_load(s);
    layout_load(s);
    make_bg();
    land = malloc((size_t)OV_W * OV_H * 4);
    touch_t t;
    t.fd = -1;
    int tries = 0;
    while (!s->stop && drm_setup(o)) {
        for (int i = 0; i < 2; i++) destroy_buffer(o, &o->buf[i]);
        if (++tries >= 3) { logf_(o, "giving up: no overlay (SAMPLELIB's screen can't be shown)"); goto done; }
        for (int i = 0; i < 30 && !s->stop; i++) usleep(100000);
    }
    if (s->stop || !land) goto done;
    touch_open(o, &t);
    logf_(o, "live");
    int shown = 0, looks = 0, full = 1, fails = 0;
    unsigned ui_seen = ~0u, geom_seen = ~0u;
    double last_look = 0, last_draw = 0, last_check = 0, last_fix = 0;
    long retaken = 0;
    unsigned fpx_geom = ~0u;
    int frame_bad = 0;         /* MPC's picture can't be painted here: the spare layer instead */
    double frame_since = 0;
    while (!s->stop) {
        if (t.fd >= 0) {
            struct pollfd pf = {.fd = t.fd, .events = POLLIN};
            if (poll(&pf, 1, 5) > 0 && (pf.revents & POLLIN)) touch_read(o, &t, shown);
        } else usleep(5000);
        double now = now_ms();
        if (now - last_look >= 100) {
            int on = locate(o, (looks++ % 5) == 0);
            if (on != o->on_screen) logf_(o, "page %s", on ? "on screen" : "not on screen");
            o->on_screen = on;
            last_look = now;
        }
        /* the data wheel and the Q-Links */
        pthread_mutex_lock(&s->lock);
        float acc = s->scroll_acc;
        int st = (int)(acc / 2.0f);
        if (st) { s->scroll_acc = acc - st * 2.0f; sl_wheel(s, st); }
        for (int k = 0; k < QN; k++) {
            float qa = s->q_acc[k];
            int qs = (int)qa;
            if (qs) { s->q_acc[k] = qa - (float)qs; sl_q_turn(s, k, qs); if (s->page == PG_SAMPLES && k >= 1 && k <= 2) pool_clamp(s); }
        }
        if (g_wheel_play_at > 0 && now >= g_wheel_play_at) {   /* the wheel rests on a clip: just that clip plays */
            g_wheel_play_at = 0;
            sl_lib_t *wl = s->lib;
            if (wl && s->sel_cell >= 0 && s->sel_cell < wl->ncell) {
                float d = wl->cells[s->sel_cell].dur / 1000.0f;
                sl_play_cell_len(s, s->sel_cell, d > 0.05f ? d : 0.5f);
            }
        }
        {   /* SAMPLES page pads: the selected clip while any pad is held */
            static uint32_t pad_seen;
            static int pad_playing;
            uint32_t on = __atomic_load_n(&s->prev_pad_on, __ATOMIC_ACQUIRE);
            if (on != pad_seen) { pad_seen = on; if (s->sel_cell >= 0) { sl_play_cell(s, s->sel_cell); pad_playing = 1; } }
            if (pad_playing && __atomic_load_n(&s->prev_pad_down, __ATOMIC_ACQUIRE) <= 0) { sl_preview_stop(s); pad_playing = 0; }
        }
        if (now - last_fix >= 500) {   /* tracks still waiting for a free sound slot: ask again */
            last_fix = now;
            sl_lib_t *l = s->lib;
            for (int k = 0; l && k < NTRK; k++) {
                sl_track_t *tk = &s->trk[k];
                if (tk->phrase >= 0 && tk->phrase < l->nphrase && (!tk->clip || tk->clip->state == CL_NONE)) {
                    sl_clip_t *c = sl_net_clip(s, l->uid, l->phrases[tk->phrase].file, 2);
                    __atomic_store_n(&tk->clip, c, __ATOMIC_RELEASE);
                }
                if (tk->clip && tk->clip->state == CL_LOADING) sl_redraw(s);
            }
        }
        pthread_mutex_unlock(&s->lock);
        int on = o->on_screen && !o->fmt_unknown && o->have_page;
        if (!on) {
            if (shown) { if (!o->frame_mode) set_plane(o, 0, 0, 0); shown = 0; logf_(o, "hidden"); }
            continue;
        }
        if (PAGE_ONLY && !o->frame_mode && !frame_bad) {   /* Gen2: into MPC's picture from the start, no fight over the layer */
            g_log_ovl = o;
            if (o->primary && !fh_install(frame_log)) {
                fh_target(o->fd, o->crtc_id, o->primary);
                o->frame_mode = 1;
                shown = 0; full = 1; fpx_geom = ~0u; frame_since = now;
                logf_(o, "frame mode: SAMPLELIB's page is painted into MPC's picture");
            } else { frame_bad = 1; logf_(o, "frame mode not possible: on the spare layer"); }
        }
        if (PAGE_ONLY && o->frame_mode && shown && now - frame_since > 3000) {   /* it never once worked: the layer after all */
            long nc, np;
            fh_stats(&nc, &np);
            if (np == 0 && fh_failures() > 0) {
                fh_publish(NULL, 0, 0, 0, 0, 0, NULL, NULL);
                fh_target(-1, 0, 0);
                o->frame_mode = 0; frame_bad = 1; shown = 0; full = 1;
                logf_(o, "frame mode: MPC's picture can't be painted: on the spare layer");
            }
        }
        if (shown && !o->frame_mode && now - last_check >= 10) {
            last_check = now;
            if (!plane_still_ours(o, o->buf[0].fb_id)) {
                if (++retaken <= 20 || retaken % 500 == 0) logf_(o, "MPC took the plane back (%ld times): set again", retaken);
                set_plane(o, o->buf[0].fb_id, o->pl_x, o->pl_y);
                if (retaken >= 3 && o->primary && !frame_bad) {
                    g_log_ovl = o;
                    if (!fh_install(frame_log)) {
                        set_plane(o, 0, 0, 0);
                        fh_target(o->fd, o->crtc_id, o->primary);
                        o->frame_mode = 1;
                        shown = 0; full = 1; fpx_geom = ~0u;
                        logf_(o, "frame mode: SAMPLELIB's screen is painted into MPC's picture from now on");
                    } else logf_(o, "frame mode not possible: staying on the plane");
                }
            }
        }
        if (o->frame_mode && fpx_geom != o->geom) {
            fh_publish(NULL, 0, 0, 0, 0, 0, NULL, NULL);
            free(o->fpx);
            o->fpx = calloc((size_t)o->pw * o->ph, 4);
            if (!o->fpx) { logf_(o, "frame mode: no memory"); break; }
            fh_publish_shared(o->fpx, o->pl_x, o->pl_y, o->pw, o->ph, frame_check, o);
            fpx_geom = o->geom; full = 1;
        }
        if (now - last_draw < 33) continue;   /* at most 30 pictures a second */
        unsigned ui = __atomic_load_n(&s->ui_rev, __ATOMIC_ACQUIRE);
        if (o->geom != geom_seen || !shown) full = 1;
        if (!full && ui == ui_seen) continue;
        pthread_mutex_lock(&s->lock);
        pool_clamp(s);
        draw_all(s);
        pthread_mutex_unlock(&s->lock);
        ui_seen = ui;
        {   /* the Q-Links' little screens follow what changed here (touch, the wheel, the pads' page) */
            static char seen[QN][96];
            pthread_mutex_lock(&s->lock);
            for (int k = 0; k < QN; k++) {
                char nm[48], vl[48], both[96];
                sl_q_names(s, k, nm, sizeof nm, vl, sizeof vl);
                snprintf(both, sizeof both, "%s|%s", nm, vl);
                if (strcmp(both, seen[k])) { snprintf(seen[k], sizeof seen[k], "%s", both); __atomic_or_fetch(&s->changed, 1u << (k + 1), __ATOMIC_RELEASE); }
            }
            pthread_mutex_unlock(&s->lock);
        }
        if (!o->no_vblank && !o->frame_mode) {
            union drm_wait_vblank wv;
            memset(&wv, 0, sizeof wv);
            wv.request.type = _DRM_VBLANK_RELATIVE | (o->crtc_index ? (unsigned)(o->crtc_index << _DRM_VBLANK_HIGH_CRTC_SHIFT) & _DRM_VBLANK_HIGH_CRTC_MASK : 0);
            wv.request.sequence = 1;
            if (xioctl(o->fd, DRM_IOCTL_WAIT_VBLANK, &wv)) { o->no_vblank = 1; logf_(o, "WAIT_VBLANK: %s (drawing without it)", strerror(errno)); }
        }
        if (o->frame_mode) put_changed(o, full); else put_rect(o, 0, 0, OV_W, OV_H);
        last_draw = now;
        if (o->frame_mode) { shown = 1; geom_seen = o->geom; full = 0; continue; }
        if (full || o->geom != geom_seen) {
            if (set_plane(o, o->buf[0].fb_id, o->pl_x, o->pl_y)) {
                if (++fails == 1 || fails % 300 == 0) logf_(o, "SETPLANE: %s (%d so far)", strerror(errno), fails);
                if (errno == EACCES || errno == EPERM) { logf_(o, "not the display's master: no overlay"); break; }
                shown = 0;
            } else { shown = 1; logf_(o, "shown: plane at %d,%d, %dx%d", o->pl_x, o->pl_y, o->pw, o->ph); }
            geom_seen = o->geom;
            full = 0;
        }
    }
    set_plane(o, 0, 0, 0);
    if (o->frame_mode) { fh_publish(NULL, 0, 0, 0, 0, 0, NULL, NULL); fh_target(-1, 0, 0); o->frame_mode = 0; }
done:
    free(o->fpx); o->fpx = NULL;
    for (int i = 0; i < 2; i++) destroy_buffer(o, &o->buf[i]);
    if (t.fd >= 0) close(t.fd);
    free(land); land = NULL;
    free(land_was); land_was = NULL;
    free(bgimg); bgimg = NULL;
    logf_(o, "stopped");
    return NULL;
}

void sl_screen_start(sl_t *s) {
    overlay_t *o = calloc(1, sizeof *o);
    if (!o) return;
    o->w = s;
    o->fd = -1;
    s->screen = o;
    if (access("/proc/self/fd", R_OK)) { sl_log(s, "no /proc/self/fd: no overlay"); return; }
    if (pthread_create(&o->thread, NULL, screen_thread, o) == 0) o->started = 1;
    else sl_log(s, "no screen thread");
}

void sl_screen_stop(sl_t *s) {
    overlay_t *o = s->screen;
    if (!o) return;
    if (o->started) pthread_join(o->thread, NULL);
    free(o);
    s->screen = NULL;
}
