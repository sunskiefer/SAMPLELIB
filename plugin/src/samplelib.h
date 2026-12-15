/* SAMPLELIB (L'Cronx): Citizen DJ's sample pool and sample sequencer (citizen-dj.labs.loc.gov, Library of Congress) on the Force.
 * Shared state of the plugin's parts:
 *   samplelib.c  the engine the wrapper drives: sound out, MIDI in (REMIX page only), the Force's tempo, Q-Links, state
 *   sl_data.c    the bundled Citizen DJ data (data/libs: 17 libraries, from the site's own JSON files, Unlicense)
 *   sl_net.c     sounds and pictures fetched from the site into memory (MPC OS's own libcurl, minimp3, stb_image); nothing saved
 *   sl_screen.c  the overlay on the Force's screen (1280 x 800), the touchscreen, the pages and pop-ups */
#pragma once
#include <pthread.h>
#include <stdint.h>

#define SL_VERSION "0.2.6"
#define PAGE_W 1280          /* the plugin page MPC shows (the skin): found on the display by its marker pixels */
#define PAGE_H 628
#define OV_W 1280            /* SAMPLELIB's screen: the whole Force screen (MPC's bars included), 1280 x 800 */
#define OV_H 800
#define OV_TOP 86            /* the plugin page starts this far down SAMPLELIB's screen */
#define QN 16
#define NTRK 4
#define NSTEP 16
#define NPADV 8            /* voices for the pads (chromatic, several at once) */
#define PAD_ROOT 68        /* the middle pad (36 + 32) plays the sample at its own pitch */
#define SITE "https://citizen-dj.labs.loc.gov"

/* ---------------------------------------------------------------- the data (sl_data.c) */
typedef struct { char *title, *year, *contrib, *url, *audio; int nsub; short *subs; } sl_item_t;   /* audio: a streamed library's recording */
typedef struct { char *file; int start, dur; } sl_phrase_t;
typedef struct { int item, start, dur, phrase; } sl_sample_t;
typedef struct { int item; char *title; int n; int *samp; } sl_remix_t;
typedef struct { int item, start, dur, phrase; float pitch; uint8_t note, bright; } sl_cell_t;
typedef struct {
    char uid[64], title[128];
    int cols, rows;
    int nsubj; char **subj;
    int nnote; char notes[12][4];
    int nitem; sl_item_t *items;
    int nphrase; sl_phrase_t *phrases;
    int nsamp; sl_sample_t *samps;
    int nremix; sl_remix_t *remix;
    int ncell; sl_cell_t *cells;
    float pmin, pmax;
    char *blob;   /* the file's text; every string above points into it */
    /* a streamed library (no Citizen DJ data): its recordings are fetched on the Force and cut into clips there, the pool
     * fills as they come in. Everything below is written by the scanner (sl_scan.c) with s->lock held. */
    int net;
    char catalog[64], catarg[600];   /* "", or how the recording list is fetched: jukebox <subject> / iowa <pages> / nasa <page> */
    volatile int nfill;              /* clips found so far (cells 0..nfill-1) */
    int scan_pos, *order;            /* the next recording to cut (a shuffled order) */
    int cat_state;                   /* 0 list not read yet, 1 read, -1 failed */
    char scan_msg[160];
    char **own; int nown, capown;    /* strings the scanner made (freed with the library) */
    int cap_item, cap_remix;
} sl_lib_t;
typedef struct { char uid[64], title[128]; } sl_libname_t;

int sl_data_names(const char *dir, sl_libname_t **out);       /* collections.txt -> count */
sl_lib_t *sl_data_load(const char *dir, const char *uid);     /* NULL on failure */
void sl_data_free(sl_lib_t *l);

/* ---------------------------------------------------------------- sounds and pictures (sl_net.c) */
enum { CL_NONE, CL_LOADING, CL_READY, CL_FAILED };
typedef struct sl_clip {
    char key[720];          /* "<uid>/<phrase file>" (a streamed library: "<uid>/<url>#<start ms>#<ms>") */
    int16_t *pcm;           /* 44100 Hz stereo interleaved */
    int frames;
    volatile int state, refs, dead;
    volatile double used;   /* last time something asked for it (ms) */
} sl_clip_t;
typedef struct { char key[720]; uint32_t *px; int w, h; volatile int state; } sl_pic_t;

/* ---------------------------------------------------------------- the engine */
typedef struct {
    int samp;               /* index into lib->samps, -1 none */
    int phrase;
    uint8_t pat[NSTEP];
    float gain_db;          /* -16 .. 10 (the site's range) */
    float cs, cd;           /* clip start / clip duration, seconds within the phrase file */
    float phrase_dur;       /* seconds */
    int solo, mute;
    int own;                /* 1: the clip was picked from the pool for this row (not the item's own sample) */
    int cell;               /* the pool clip put here with TO SAMPLE, -1 none */
    int item;               /* the recording (item) its clip comes from, -1 none */
    float att, dec, sus, rel;   /* envelope: attack / decay / release in ms, sustain 0..1 */
    sl_clip_t *volatile clip;
} sl_track_t;

typedef struct {            /* one playing sound */
    sl_clip_t *clip;
    double pos, end;        /* frames */
    double rate;            /* playback speed (the pads: 2^(semitones/12)) */
    int note;               /* a pad voice: its MIDI note (-1 none) */
    float gain;
    int fade;               /* frames left of a 2 ms fade-out (a retrigger) */
    float fl, fr;
    double gate_min;        /* frames: a pad's note-off never ends the sound before its clip */
    double gate_end;        /* frames: the envelope lets go here (a pad held: pushed on until its note-off) */
    int held;               /* a pad holds it: gate_end follows the note-off */
    int stage;              /* 0 attack, 1 decay, 2 sustain, 3 release */
    float env, a_inc, d_dec, sus, r_dec;
} sl_voice_t;

enum { PG_SAMPLES, PG_REMIX };
enum { POP_NONE, POP_LIBRARY, POP_FILTERS, POP_SUBJECT, POP_NOTE, POP_ITEM, POP_TRACK, POP_DETAILS, POP_PATTERNS };

typedef struct sl {
    char data_dir[600], log_path[700];
    pthread_mutex_t log_lock;
    volatile int stop;

    /* the libraries */
    int nlib; sl_libname_t *libs;
    int lib_i;
    sl_lib_t *volatile lib;
    volatile unsigned lib_gen;  /* bumped on every library change (the scanner checks it before writing) */
    pthread_mutex_t lock;   /* model changes (screen thread, set_param); the audio thread never takes it */

    /* SAMPLES page */
    int sel_cell;           /* -1 none */
    float pool_x, pool_y;   /* scroll (pixels) */
    int f_subject, f_note;  /* -1: all */
    float f_pmin, f_pmax;
    int preview_phrase;     /* the phrase playing in context */
    float preview_from;     /* seconds into it */
    volatile int preview_req;   /* bumped: the audio thread starts the preview when its clip is ready */
    sl_clip_t *volatile preview_clip;
    volatile int preview_stop;
    volatile float preview_len;        /* seconds the preview plays (the data wheel: the clip), 0: until stopped */
    volatile uint32_t prev_pad_on;      /* SAMPLES page pads: bumped per note-on (the screen starts the preview) */
    volatile int prev_pad_down;         /* SAMPLES page pads held now (the preview stops when none is) */

    /* REMIX page */
    int remix_i, samp_i;    /* item (index in lib->remix) and its first sample (index in that item's list) */
    sl_track_t trk[NTRK];
    volatile int seq_on;
    volatile int step;      /* the step playing (-1 stopped), for the screen */
    double seq_phase;       /* steps (fractional) when free running */
    volatile double host_bpm;
    volatile int host_playing;
    double host_ppq;

    /* voices: one per track, one for the preview */
    sl_voice_t v[NTRK + 1 + NPADV];   /* 0..3 the rows (sequencer, ▶), 4 the preview, 5.. the pads */
    volatile int pad_trk;               /* the sample the pads play chromatically */
    struct { uint8_t note, vel, on; } pad_ev[64];
    volatile uint32_t pad_w, pad_r;     /* pad events: MIDI side writes, audio side reads */
    volatile uint32_t pad_hits[NTRK];   /* bumped on every pad / ▶ hit (the screen flashes the row) */
    volatile uint32_t trig_req[NTRK];   /* play requests (pads, ▶): the audio thread starts the sound */
    volatile float trig_vel[NTRK];
    volatile int trig_held[NTRK];       /* the request came from a pad (held until its note-off) */
    volatile uint32_t off_req[NTRK];    /* pad note-offs: the audio thread releases the row's sound */
    volatile int last_note, last_note_row;   /* the last pad note in (shown on REMIX), -1 none */
    volatile int host_was_playing;      /* the Force's transport last block (start / stop edges) */
    volatile int pick_row;              /* -1, or the REMIX row the next pool clip goes into */
    /* a streamed library's lane clips, by recording and time (saved patterns, factory patterns): applied once the
     * library's recording list is in; abs < 0: the recording's strongest clip, cut on the Force by the scanner */
    struct { int valid, item; float abs, dur; } pend[NTRK];
    int pat_i;                          /* the PATTERNS entry loaded last (NEXT / PREV step from it), -1 none */

    /* screen */
    volatile int page, pop, pop_trk;
    volatile unsigned ui_rev;
    char status[160];
    pthread_mutex_t ui_lock;
    void *screen;
    void *net;
    void *scan;

    /* parameters: the data wheel ("scroll") and the 16 Q-Links (k1..k16), all relative (kept near 50) */
    volatile float scroll_last, scroll_val;
    volatile float scroll_acc;
    volatile float q_last[QN];
    volatile float q_acc[QN];
    volatile unsigned changed;  /* bit 0 scroll, bits 1..16 k1..k16, bit 17 qmap */
    int qmap_val;
    unsigned q_seen_page;

    /* patterns (presets) */
    int npat_user;
} sl_t;

void sl_log(sl_t *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void sl_status(sl_t *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static inline void sl_redraw(sl_t *s) { __atomic_add_fetch(&s->ui_rev, 1, __ATOMIC_RELEASE); }

/* model (samplelib.c), called with s->lock held */
void sl_select_lib(sl_t *s, int i);
void sl_set_remix(sl_t *s, int remix_i, int samp_i, int keep_edits);
void sl_play_cell(sl_t *s, int cell);                  /* plays until sl_preview_stop (a held finger or pad) */
void sl_play_cell_len(sl_t *s, int cell, float secs);  /* plays secs (the data wheel: just the clip) */
void sl_preview_stop(sl_t *s);
int sl_cell_active(sl_t *s, int cell);
void sl_track_set_cell(sl_t *s, int t, int cell);   /* a pool clip into REMIX row t */
void sl_pend_apply(sl_t *s);                        /* lane clips waiting for their recording (s->lock held) */
int sl_lib_phrase(sl_lib_t *l, const char *audio, int start_ms);   /* a streamed library's phrase for a recording (s->lock held) */
void sl_q_names(sl_t *s, int k, char *name, int nn, char *val, int nv);
void sl_q_turn(sl_t *s, int k, int steps);
void sl_wheel(sl_t *s, int steps);
int sl_state_save(sl_t *s, char *buf, int len);
void sl_state_load(sl_t *s, const char *str);
/* patterns: factory (data/factory.txt) and the user's own (data/patterns, .slp files), no limit on how many */
int sl_pat_count(sl_t *s, int *nfactory);
void sl_pat_name(sl_t *s, int i, char *buf, int len);
void sl_pat_load(sl_t *s, int i);
void sl_pat_step(sl_t *s, int dir);   /* NEXT / PREV PATTERN: the next or previous entry of the PATTERNS list, loaded whole */
int sl_pat_save_new(sl_t *s);
void sl_pat_delete(sl_t *s, int i);

/* net (sl_net.c) */
void sl_net_start(sl_t *s);
void sl_net_stop(sl_t *s);
sl_clip_t *sl_net_clip(sl_t *s, const char *uid, const char *file, int prio);   /* asks for it; returns the slot (maybe still loading) */
sl_pic_t *sl_net_pic(sl_t *s, const char *uid, const char *file);              /* the waveform picture for a phrase */
int sl_net_busy(sl_t *s, char *msg, int len);
int sl_net_get(sl_t *s, const char *url, uint8_t **buf, size_t *len, long timeout_s);   /* 0 ok (caller frees *buf) */
/* any mp3 / AIFF in memory: mono at `rate` Hz (the scanner's analysis), up to max_s seconds */
int sl_decode_mono(const uint8_t *b, size_t len, int rate, double max_s, int16_t **out, long *n);
/* 44100 Hz stereo from start_ms for dur_ms (a streamed library's phrase) */
int sl_decode_window(const uint8_t *b, size_t len, double start_ms, double dur_ms, int16_t **out, int *frames);
void sl_url_fix(char *out, size_t len, const char *url);   /* spaces and other unsafe bytes as %XX */

/* scanner (sl_scan.c): reads a streamed library's recording list and cuts its recordings into the pool */
void sl_scan_start(sl_t *s);
void sl_scan_stop(sl_t *s);
static inline void sl_clip_ref(sl_clip_t *c) { __atomic_add_fetch(&c->refs, 1, __ATOMIC_ACQ_REL); }
static inline void sl_clip_unref(sl_clip_t *c) { __atomic_sub_fetch(&c->refs, 1, __ATOMIC_ACQ_REL); }

/* screen (sl_screen.c) */
void sl_screen_start(sl_t *s);
void sl_screen_stop(sl_t *s);
