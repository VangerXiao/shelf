#define _GNU_SOURCE
#include "SDL.h"
#include "SDL_image.h"
#include "SDL_ttf.h"
#include "SDL_mixer.h"
#include "ons_platform.h"
#include "shelf_audioc.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "stb_image.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#define DR_WAV_IMPLEMENTATION
#define DR_WAV_NO_STDIO
#include "dr_wav.h"
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "dr_mp3.h"
#include "stb_vorbis.h"

/* ----------------------------------------------------------- common */

static char g_error[256] = "";
static uint64_t g_start_ms;
static SDL_Surface *g_screen;

static void set_error(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_error, sizeof(g_error), fmt, ap);
    va_end(ap);
    ons_plat_log("[ons] %s", g_error);
}

const char *SDL_GetError(void)
{
    return g_error;
}

static uint64_t now_ms(void)
{
    return ons_plat_now_ms();
}

Uint32 SDL_GetTicks(void)
{
    if (!g_start_ms) g_start_ms = now_ms();
    uint64_t t = now_ms();
    if (t < g_start_ms) return 0;
    return (Uint32) (t - g_start_ms);
}

void SDL_Delay(Uint32 ms)
{
    if (ms) usleep((useconds_t) ms * 1000u);
}

/* ----------------------------------------------------------- mutex */

struct SDL_mutex {
    pthread_mutex_t m;
};

SDL_mutex *SDL_CreateMutex(void)
{
    SDL_mutex *mu = (SDL_mutex *) calloc(1, sizeof(*mu));
    if (!mu) return NULL;
    pthread_mutex_init(&mu->m, NULL);
    return mu;
}

void SDL_DestroyMutex(SDL_mutex *mutex)
{
    if (!mutex) return;
    pthread_mutex_destroy(&mutex->m);
    free(mutex);
}

int SDL_mutexP(SDL_mutex *mutex)
{
    if (!mutex) return -1;
    return pthread_mutex_lock(&mutex->m);
}

int SDL_mutexV(SDL_mutex *mutex)
{
    if (!mutex) return -1;
    return pthread_mutex_unlock(&mutex->m);
}

/* ---------------------------------------------------------- events */

#define EVQ_CAP 512
static SDL_Event g_evq[EVQ_CAP];
static int g_evq_head, g_evq_count;
static pthread_mutex_t g_evq_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_evq_cv;
static bool g_evq_inited;

static void event_init_once(void)
{
    if (!g_evq_inited) {
        pthread_condattr_t attr;
        pthread_condattr_init(&attr);
        pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
        pthread_cond_init(&g_evq_cv, &attr);
        pthread_condattr_destroy(&attr);
        g_evq_inited = true;
    }
}

static bool event_matches(const SDL_Event *e, Uint32 mask)
{
    if (mask == SDL_ALLEVENTS) return true;
    if (e->type >= 32) return true;
    return (mask & (1u << e->type)) != 0;
}

static int event_pop_locked(SDL_Event *out)
{
    if (g_evq_count <= 0) return 0;
    if (out) *out = g_evq[g_evq_head];
    g_evq_head = (g_evq_head + 1) % EVQ_CAP;
    g_evq_count--;
    return 1;
}

static void event_push_locked(const SDL_Event *ev)
{
    if (g_evq_count >= EVQ_CAP) {
        /* Keep the newest events; drop the oldest. */
        g_evq_head = (g_evq_head + 1) % EVQ_CAP;
        g_evq_count--;
    }
    int idx = (g_evq_head + g_evq_count) % EVQ_CAP;
    g_evq[idx] = *ev;
    g_evq_count++;
}

int SDL_PushEvent(SDL_Event *event)
{
    if (!event) return 0;
    event_init_once();
    pthread_mutex_lock(&g_evq_mu);
    event_push_locked(event);
    pthread_cond_broadcast(&g_evq_cv);
    pthread_mutex_unlock(&g_evq_mu);
    return 1;
}

int SDL_PollEvent(SDL_Event *event)
{
    ons_plat_pump_input();
    event_init_once();
    pthread_mutex_lock(&g_evq_mu);
    int r = event_pop_locked(event);
    pthread_mutex_unlock(&g_evq_mu);
    return r;
}

int SDL_PeepEvents(SDL_Event *events, int numevents, int action, Uint32 mask)
{
    if (!events || numevents <= 0) return 0;
    event_init_once();
    pthread_mutex_lock(&g_evq_mu);
    if (action == SDL_ADDEVENT) {
        int added = 0;
        for (int i = 0; i < numevents; i++) {
            event_push_locked(&events[i]);
            added++;
        }
        pthread_mutex_unlock(&g_evq_mu);
        return added;
    }
    if (action == SDL_PEEKEVENT) {
        int n = 0;
        for (int i = 0; i < g_evq_count && n < numevents; i++) {
            const SDL_Event *e = &g_evq[(g_evq_head + i) % EVQ_CAP];
            if (event_matches(e, mask)) events[n++] = *e;
        }
        pthread_mutex_unlock(&g_evq_mu);
        return n;
    }
    if (action == SDL_GETEVENT) {
        SDL_Event tmp[EVQ_CAP];
        int keep = 0, got = 0;
        for (int i = 0; i < g_evq_count; i++) {
            const SDL_Event *e = &g_evq[(g_evq_head + i) % EVQ_CAP];
            if (got < numevents && event_matches(e, mask)) {
                events[got++] = *e;
            } else if (keep < EVQ_CAP) {
                tmp[keep++] = *e;
            }
        }
        g_evq_head = 0;
        g_evq_count = keep;
        for (int i = 0; i < keep; i++) g_evq[i] = tmp[i];
        pthread_mutex_unlock(&g_evq_mu);
        return got;
    }
    pthread_mutex_unlock(&g_evq_mu);
    return 0;
}

int SDL_WaitEvent(SDL_Event *event)
{
    event_init_once();
    for (;;) {
        ons_plat_pump_input();
        pthread_mutex_lock(&g_evq_mu);
        if (event_pop_locked(event)) {
            pthread_mutex_unlock(&g_evq_mu);
            return 1;
        }
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += 5 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        pthread_cond_timedwait(&g_evq_cv, &g_evq_mu, &ts);
        int r = event_pop_locked(event);
        pthread_mutex_unlock(&g_evq_mu);
        if (r) return 1;
    }
}

/* ---------------------------------------------------------- timers */

#define TIMER_MAX 32
typedef struct {
    bool active;
    bool firing;
    SDL_TimerID id;
    Uint32 interval;
    SDL_NewTimerCallback cb;
    void *param;
    uint64_t next_due;
} timer_slot_t;

static timer_slot_t g_timers[TIMER_MAX];
static pthread_mutex_t g_timer_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_timer_cv = PTHREAD_COND_INITIALIZER;
static pthread_t g_timer_thread;
static bool g_timer_thread_on;
static bool g_timer_quit;
static int g_next_timer_id = 1;

static void *timer_thread_fn(void *arg)
{
    (void) arg;
    for (;;) {
        pthread_mutex_lock(&g_timer_mu);
        if (g_timer_quit) {
            pthread_mutex_unlock(&g_timer_mu);
            break;
        }
        uint64_t now = now_ms();
        int pick = -1;
        uint64_t soonest = UINT64_MAX;
        for (int i = 0; i < TIMER_MAX; i++) {
            if (!g_timers[i].active || g_timers[i].firing) continue;
            if (g_timers[i].next_due <= now) {
                pick = i;
                break;
            }
            if (g_timers[i].next_due < soonest) soonest = g_timers[i].next_due;
        }
        if (pick < 0) {
            if (soonest == UINT64_MAX) {
                pthread_cond_wait(&g_timer_cv, &g_timer_mu);
            } else {
                struct timespec ts;
                clock_gettime(CLOCK_REALTIME, &ts);
                uint64_t wait_ms = soonest - now;
                if (wait_ms > 1000) wait_ms = 1000;
                if (wait_ms == 0) wait_ms = 1;
                ts.tv_sec += (time_t) (wait_ms / 1000);
                ts.tv_nsec += (long) ((wait_ms % 1000) * 1000000ull);
                if (ts.tv_nsec >= 1000000000L) {
                    ts.tv_sec++;
                    ts.tv_nsec -= 1000000000L;
                }
                pthread_cond_timedwait(&g_timer_cv, &g_timer_mu, &ts);
            }
            pthread_mutex_unlock(&g_timer_mu);
            continue;
        }
        timer_slot_t *t = &g_timers[pick];
        t->firing = true;
        SDL_NewTimerCallback cb = t->cb;
        Uint32 interval = t->interval;
        void *param = t->param;
        pthread_mutex_unlock(&g_timer_mu);

        Uint32 ret = cb ? cb(interval, param) : 0;

        pthread_mutex_lock(&g_timer_mu);
        t->firing = false;
        if (ret == 0 || !t->active) {
            t->active = false;
        } else {
            t->interval = ret;
            t->next_due = now_ms() + ret;
        }
        pthread_mutex_unlock(&g_timer_mu);
    }
    return NULL;
}

SDL_TimerID SDL_AddTimer(Uint32 interval, SDL_NewTimerCallback callback, void *param)
{
    if (!callback) return 0;
    if (interval == 0) interval = 1;
    pthread_mutex_lock(&g_timer_mu);
    int slot = -1;
    for (int i = 0; i < TIMER_MAX; i++) {
        if (!g_timers[i].active) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        pthread_mutex_unlock(&g_timer_mu);
        return 0;
    }
    SDL_TimerID id = g_next_timer_id++;
    if (g_next_timer_id <= 0) g_next_timer_id = 1;
    timer_slot_t *t = &g_timers[slot];
    memset(t, 0, sizeof(*t));
    t->active = true;
    t->id = id;
    t->interval = interval;
    t->cb = callback;
    t->param = param;
    t->next_due = now_ms() + interval;
    if (!g_timer_thread_on) {
        g_timer_quit = false;
        if (pthread_create(&g_timer_thread, NULL, timer_thread_fn, NULL) == 0)
            g_timer_thread_on = true;
    }
    pthread_cond_broadcast(&g_timer_cv);
    pthread_mutex_unlock(&g_timer_mu);
    return id;
}

int SDL_RemoveTimer(SDL_TimerID id)
{
    if (id == 0) return 0;
    pthread_mutex_lock(&g_timer_mu);
    int found = 0;
    for (int i = 0; i < TIMER_MAX; i++) {
        if (g_timers[i].active && g_timers[i].id == id) {
            g_timers[i].active = false;
            found = 1;
            break;
        }
    }
    pthread_cond_broadcast(&g_timer_cv);
    pthread_mutex_unlock(&g_timer_mu);
    return found;
}

/* ---------------------------------------------------------- RWops */

SDL_RWops *SDL_RWFromMem(void *mem, int size)
{
    SDL_RWops *rw = (SDL_RWops *) calloc(1, sizeof(*rw));
    if (!rw) return NULL;
    rw->type = 0;
    rw->mem = (unsigned char *) mem;
    rw->size = size > 0 ? (size_t) size : 0;
    rw->pos = 0;
    return rw;
}

SDL_RWops *SDL_RWFromFile(const char *file, const char *mode)
{
    FILE *fp = fopen(file, mode ? mode : "rb");
    if (!fp) return NULL;
    SDL_RWops *rw = (SDL_RWops *) calloc(1, sizeof(*rw));
    if (!rw) {
        fclose(fp);
        return NULL;
    }
    rw->type = 2;
    rw->fp = fp;
    rw->free_fp = 1;
    return rw;
}

SDL_RWops *SDL_RWFromFP(FILE *fp, SDL_bool autoclose)
{
    if (!fp) return NULL;
    SDL_RWops *rw = (SDL_RWops *) calloc(1, sizeof(*rw));
    if (!rw) return NULL;
    rw->type = 2;
    rw->fp = fp;
    rw->free_fp = autoclose ? 1 : 0;
    return rw;
}

int SDL_RWclose(SDL_RWops *context)
{
    if (!context) return 0;
    if (context->type == 0) {
        if (context->free_mem) free(context->mem);
    } else {
        if (context->free_fp && context->fp) fclose(context->fp);
    }
    free(context);
    return 0;
}

static unsigned char *rw_get_data(SDL_RWops *rw, size_t *len, int *owned)
{
    *len = 0;
    *owned = 0;
    if (!rw) return NULL;
    if (rw->type == 0) {
        *len = rw->size;
        return rw->mem;
    }
    FILE *fp = rw->fp;
    if (!fp) return NULL;
    long save = ftell(fp);
    if (fseek(fp, 0, SEEK_END) != 0) return NULL;
    long n = ftell(fp);
    if (n < 0) return NULL;
    if (fseek(fp, 0, SEEK_SET) != 0) return NULL;
    unsigned char *buf = (unsigned char *) malloc((size_t) n + 1);
    if (!buf) return NULL;
    size_t got = n > 0 ? fread(buf, 1, (size_t) n, fp) : 0;
    if (save >= 0) fseek(fp, save, SEEK_SET);
    *len = got;
    *owned = 1;
    return buf;
}

/* --------------------------------------------------------- surfaces */

static int mask_shift(Uint32 mask)
{
    if (!mask) return 0;
    return __builtin_ctz(mask);
}

static int mask_bits(Uint32 mask)
{
    if (!mask) return 0;
    return __builtin_popcount(mask);
}

static void pixel_format_init(SDL_PixelFormat *f)
{
    f->BytesPerPixel = (Uint8) ((f->BitsPerPixel + 7) / 8);
    if (f->BytesPerPixel < 1) f->BytesPerPixel = 1;
    f->Rshift = (Uint8) mask_shift(f->Rmask);
    f->Gshift = (Uint8) mask_shift(f->Gmask);
    f->Bshift = (Uint8) mask_shift(f->Bmask);
    f->Ashift = (Uint8) mask_shift(f->Amask);
    int rb = mask_bits(f->Rmask), gb = mask_bits(f->Gmask);
    int bb = mask_bits(f->Bmask), ab = mask_bits(f->Amask);
    f->Rloss = (Uint8) (rb ? 8 - rb : 8);
    f->Gloss = (Uint8) (gb ? 8 - gb : 8);
    f->Bloss = (Uint8) (bb ? 8 - bb : 8);
    f->Aloss = (Uint8) (ab ? 8 - ab : 8);
    f->format = SDL_PIXELFORMAT_ARGB8888;
    if (f->BitsPerPixel == 16 && f->Rmask == 0xf800)
        f->format = SDL_PIXELFORMAT_RGB565;
}

static SDL_Surface *surface_new(int w, int h, int depth,
                                Uint32 Rmask, Uint32 Gmask, Uint32 Bmask, Uint32 Amask)
{
    if (w <= 0 || h <= 0) return NULL;
    SDL_Surface *s = (SDL_Surface *) calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->format = (SDL_PixelFormat *) calloc(1, sizeof(*s->format));
    if (!s->format) {
        free(s);
        return NULL;
    }
    SDL_PixelFormat *f = s->format;
    f->BitsPerPixel = (Uint8) depth;
    f->Rmask = Rmask;
    f->Gmask = Gmask;
    f->Bmask = Bmask;
    f->Amask = Amask;
    pixel_format_init(f);
    if (depth == 8) {
        f->BytesPerPixel = 1;
        f->Rloss = f->Gloss = f->Bloss = f->Aloss = 8;
        f->Rshift = f->Gshift = f->Bshift = f->Ashift = 0;
    }
    s->w = w;
    s->h = h;
    s->pitch = w * (int) f->BytesPerPixel;
    s->pixels = calloc((size_t) s->pitch, (size_t) h);
    if (!s->pixels) {
        free(s->format);
        free(s);
        return NULL;
    }
    s->clip_rect.x = 0;
    s->clip_rect.y = 0;
    s->clip_rect.w = w;
    s->clip_rect.h = h;
    s->refcount = 1;
    s->alpha = 255;
    return s;
}

static SDL_Surface *surface_new_like(const SDL_Surface *src, int w, int h)
{
    return surface_new(w, h, src->format->BitsPerPixel,
                       src->format->Rmask, src->format->Gmask,
                       src->format->Bmask, src->format->Amask);
}

static unsigned int extract8(Uint32 p, Uint32 mask, int shift, int bits)
{
    if (!mask || bits <= 0) return 0;
    unsigned int v = (p & mask) >> shift;
    if (bits == 8) return v & 0xff;
    if (bits > 8) return (v >> (bits - 8)) & 0xff;
    return ((v << (8 - bits)) | (v >> (2 * bits - 8))) & 0xff;
}

static Uint32 pack8(unsigned int v, Uint32 mask, int shift, int bits)
{
    if (!mask || bits <= 0) return 0;
    if (bits < 8) v >>= (8 - bits);
    return (v << shift) & mask;
}

static inline Uint32 surface_get(SDL_Surface *s, int x, int y)
{
    unsigned char *row = (unsigned char *) s->pixels + (size_t) y * (size_t) s->pitch;
    if (s->format->BytesPerPixel == 4)
        return ((Uint32 *) row)[x];
    if (s->format->BytesPerPixel == 2)
        return ((Uint16 *) row)[x];
    return row[x];
}

static inline void surface_set(SDL_Surface *s, int x, int y, Uint32 v)
{
    unsigned char *row = (unsigned char *) s->pixels + (size_t) y * (size_t) s->pitch;
    if (s->format->BytesPerPixel == 4)
        ((Uint32 *) row)[x] = v;
    else if (s->format->BytesPerPixel == 2)
        ((Uint16 *) row)[x] = (Uint16) v;
    else
        row[x] = (unsigned char) v;
}

static Uint32 convert_pixel(Uint32 p, const SDL_PixelFormat *sf, const SDL_PixelFormat *df)
{
    unsigned int a = 255;
    if (sf->Amask)
        a = extract8(p, sf->Amask, sf->Ashift, mask_bits(sf->Amask));
    unsigned int r = extract8(p, sf->Rmask, sf->Rshift, mask_bits(sf->Rmask));
    unsigned int g = extract8(p, sf->Gmask, sf->Gshift, mask_bits(sf->Gmask));
    unsigned int b = extract8(p, sf->Bmask, sf->Bshift, mask_bits(sf->Bmask));
    Uint32 out = pack8(r, df->Rmask, df->Rshift, mask_bits(df->Rmask)) |
                 pack8(g, df->Gmask, df->Gshift, mask_bits(df->Gmask)) |
                 pack8(b, df->Bmask, df->Bshift, mask_bits(df->Bmask));
    if (df->Amask) out |= pack8(a, df->Amask, df->Ashift, mask_bits(df->Amask));
    return out;
}

static bool formats_equal(const SDL_PixelFormat *a, const SDL_PixelFormat *b)
{
    return a->BitsPerPixel == b->BitsPerPixel &&
           a->Rmask == b->Rmask && a->Gmask == b->Gmask &&
           a->Bmask == b->Bmask && a->Amask == b->Amask;
}

SDL_Surface *SDL_CreateRGBSurface(Uint32 flags, int width, int height, int depth,
                                  Uint32 Rmask, Uint32 Gmask, Uint32 Bmask, Uint32 Amask)
{
    (void) flags;
    SDL_Surface *s = surface_new(width, height, depth, Rmask, Gmask, Bmask, Amask);
    if (!s) set_error("SDL_CreateRGBSurface(%d,%d,%d) failed", width, height, depth);
    return s;
}

void SDL_FreeSurface(SDL_Surface *surface)
{
    if (!surface) return;
    free(surface->pixels);
    free(surface->format);
    free(surface);
}

int SDL_LockSurface(SDL_Surface *surface)
{
    (void) surface;
    return 0;
}

void SDL_UnlockSurface(SDL_Surface *surface)
{
    (void) surface;
}

SDL_Surface *SDL_ConvertSurface(SDL_Surface *src, SDL_PixelFormat *fmt, Uint32 flags)
{
    (void) flags;
    if (!src || !fmt) return NULL;
    SDL_Surface *dst = surface_new(src->w, src->h, fmt->BitsPerPixel,
                                   fmt->Rmask, fmt->Gmask, fmt->Bmask, fmt->Amask);
    if (!dst) return NULL;
    int bpp = src->format->BytesPerPixel;
    if (formats_equal(src->format, dst->format)) {
        for (int y = 0; y < src->h; y++)
            memcpy((unsigned char *) dst->pixels + (size_t) y * dst->pitch,
                   (unsigned char *) src->pixels + (size_t) y * src->pitch,
                   (size_t) src->w * (size_t) bpp);
        return dst;
    }
    for (int y = 0; y < src->h; y++) {
        unsigned char *srow = (unsigned char *) src->pixels + (size_t) y * src->pitch;
        if (bpp == 4) {
            Uint32 *sp = (Uint32 *) srow;
            for (int x = 0; x < src->w; x++)
                surface_set(dst, x, y, convert_pixel(sp[x], src->format, dst->format));
        } else if (bpp == 2) {
            Uint16 *sp = (Uint16 *) srow;
            for (int x = 0; x < src->w; x++)
                surface_set(dst, x, y, convert_pixel(sp[x], src->format, dst->format));
        } else {
            for (int x = 0; x < src->w; x++)
                surface_set(dst, x, y, convert_pixel(srow[x], src->format, dst->format));
        }
    }
    return dst;
}

int SDL_SetAlpha(SDL_Surface *surface, Uint32 flag, Uint8 alpha)
{
    if (!surface) return -1;
    surface->alpha_flags = flag;
    surface->alpha = alpha;
    return 0;
}

int SDL_FillRect(SDL_Surface *dst, SDL_Rect *rect, Uint32 color)
{
    if (!dst) return -1;
    SDL_Rect r = {0, 0, dst->w, dst->h};
    if (rect) r = *rect;
    if (r.x < 0) { r.w += r.x; r.x = 0; }
    if (r.y < 0) { r.h += r.y; r.y = 0; }
    if (r.x + r.w > dst->w) r.w = dst->w - r.x;
    if (r.y + r.h > dst->h) r.h = dst->h - r.y;
    if (r.w <= 0 || r.h <= 0) return 0;
    int bpp = dst->format->BytesPerPixel;
    for (int y = r.y; y < r.y + r.h; y++) {
        if (bpp == 4) {
            Uint32 *p = (Uint32 *) ((unsigned char *) dst->pixels + (size_t) y * dst->pitch);
            for (int x = r.x; x < r.x + r.w; x++) p[x] = color;
        } else if (bpp == 2) {
            Uint16 *p = (Uint16 *) ((unsigned char *) dst->pixels + (size_t) y * dst->pitch);
            for (int x = r.x; x < r.x + r.w; x++) p[x] = (Uint16) color;
        } else {
            unsigned char *p = (unsigned char *) dst->pixels + (size_t) y * dst->pitch;
            memset(p + r.x, (int) color, (size_t) r.w);
        }
    }
    return 0;
}

int SDL_BlitSurface(SDL_Surface *src, SDL_Rect *srcrect, SDL_Surface *dst, SDL_Rect *dstrect)
{
    if (!src || !dst || !src->pixels || !dst->pixels) return -1;
    SDL_Rect sr = {0, 0, src->w, src->h};
    if (srcrect) sr = *srcrect;
    int dx = dstrect ? dstrect->x : 0;
    int dy = dstrect ? dstrect->y : 0;
    if (sr.x < 0) { sr.w += sr.x; sr.x = 0; }
    if (sr.y < 0) { sr.h += sr.y; sr.y = 0; }
    if (sr.x + sr.w > src->w) sr.w = src->w - sr.x;
    if (sr.y + sr.h > src->h) sr.h = src->h - sr.y;
    if (dx < 0) { sr.x -= dx; sr.w += dx; dx = 0; }
    if (dy < 0) { sr.y -= dy; sr.h += dy; dy = 0; }
    if (dx + sr.w > dst->w) sr.w = dst->w - dx;
    if (dy + sr.h > dst->h) sr.h = dst->h - dy;
    if (sr.w <= 0 || sr.h <= 0) return 0;

    int sbpp = src->format->BytesPerPixel;
    bool same = formats_equal(src->format, dst->format);
    if (same) {
        size_t bytes = (size_t) sr.w * (size_t) sbpp;
        for (int y = 0; y < sr.h; y++) {
            unsigned char *srow = (unsigned char *) src->pixels +
                                  (size_t) (sr.y + y) * src->pitch + (size_t) sr.x * sbpp;
            unsigned char *drow = (unsigned char *) dst->pixels +
                                  (size_t) (dy + y) * dst->pitch + (size_t) dx * sbpp;
            memmove(drow, srow, bytes);
        }
        return 0;
    }
    for (int y = 0; y < sr.h; y++) {
        unsigned char *srow = (unsigned char *) src->pixels +
                              (size_t) (sr.y + y) * src->pitch;
        for (int x = 0; x < sr.w; x++) {
            Uint32 p;
            int sx = sr.x + x;
            if (sbpp == 4) p = ((Uint32 *) srow)[sx];
            else if (sbpp == 2) p = ((Uint16 *) srow)[sx];
            else p = srow[sx];
            surface_set(dst, dx + x, dy + y, convert_pixel(p, src->format, dst->format));
        }
    }
    return 0;
}

Uint32 SDL_MapRGBA(SDL_PixelFormat *fmt, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    if (!fmt) return 0;
    Uint32 v = (((Uint32) (r >> fmt->Rloss)) << fmt->Rshift) |
               (((Uint32) (g >> fmt->Gloss)) << fmt->Gshift) |
               (((Uint32) (b >> fmt->Bloss)) << fmt->Bshift);
    if (fmt->Amask)
        v |= (((Uint32) (a >> fmt->Aloss)) << fmt->Ashift) & fmt->Amask;
    return v;
}

static int bmp_write_surface(SDL_Surface *s, SDL_RWops *dst)
{
    if (!dst || dst->type != 2 || !dst->fp) return 0;
    FILE *f = dst->fp;
    int row = (s->w * 3 + 3) & ~3;
    int size = 54 + row * s->h;
    unsigned char h[54];
    memset(h, 0, sizeof(h));
    h[0] = 'B'; h[1] = 'M';
    h[2] = (unsigned char) (size); h[3] = (unsigned char) (size >> 8);
    h[4] = (unsigned char) (size >> 16); h[5] = (unsigned char) (size >> 24);
    h[10] = 54;
    h[14] = 40;
    h[18] = (unsigned char) s->w; h[19] = (unsigned char) (s->w >> 8);
    h[20] = (unsigned char) (s->w >> 16); h[21] = (unsigned char) (s->w >> 24);
    h[22] = (unsigned char) s->h; h[23] = (unsigned char) (s->h >> 8);
    h[24] = (unsigned char) (s->h >> 16); h[25] = (unsigned char) (s->h >> 24);
    h[26] = 1; h[28] = 24;
    h[34] = (unsigned char) (row * s->h);
    h[35] = (unsigned char) ((row * s->h) >> 8);
    h[36] = (unsigned char) ((row * s->h) >> 16);
    h[37] = (unsigned char) ((row * s->h) >> 24);
    fwrite(h, 1, 54, f);
    unsigned char *line = (unsigned char *) calloc(1, (size_t) row);
    if (!line) return 0;
    for (int y = s->h - 1; y >= 0; y--) {
        for (int x = 0; x < s->w; x++) {
            Uint32 p = surface_get(s, x, y);
            unsigned int r = extract8(p, s->format->Rmask, s->format->Rshift, mask_bits(s->format->Rmask));
            unsigned int g = extract8(p, s->format->Gmask, s->format->Gshift, mask_bits(s->format->Gmask));
            unsigned int b = extract8(p, s->format->Bmask, s->format->Bshift, mask_bits(s->format->Bmask));
            line[x * 3 + 0] = (unsigned char) b;
            line[x * 3 + 1] = (unsigned char) g;
            line[x * 3 + 2] = (unsigned char) r;
        }
        fwrite(line, 1, (size_t) row, f);
    }
    free(line);
    return 1;
}

int SDL_SaveBMP_RW(SDL_Surface *surface, SDL_RWops *dst, int freedst)
{
    int r = 0;
    if (surface && dst) r = bmp_write_surface(surface, dst);
    if (freedst && dst) SDL_RWclose(dst);
    return r;
}

/* ------------------------------------------------------- video/misc */

SDL_Surface *SDL_SetVideoMode(int width, int height, int bpp, Uint32 flags)
{
    (void) flags;
    if (g_screen && g_screen->w == width && g_screen->h == height &&
        g_screen->format->BitsPerPixel == bpp)
        return g_screen;
    if (g_screen) {
        SDL_FreeSurface(g_screen);
        g_screen = NULL;
    }
    if (bpp == 16) {
        g_screen = surface_new(width, height, 16, 0xf800, 0x07e0, 0x001f, 0);
    } else {
        g_screen = surface_new(width, height, 32, 0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
    }
    if (!g_screen) set_error("SDL_SetVideoMode(%d,%d,%d) failed", width, height, bpp);
    else ons_plat_log("[ons] video mode %dx%d %d bpp", width, height, bpp);
    return g_screen;
}

void SDL_UpdateRect(SDL_Surface *screen, Sint32 x, Sint32 y, Uint32 w, Uint32 h)
{
    (void) x; (void) y; (void) w; (void) h;
    if (!screen || !screen->pixels) return;
    if (screen != g_screen && g_screen) return;
    ons_plat_present(screen->pixels, screen->w, screen->h, screen->pitch);
}

void SDL_WM_SetCaption(const char *title, const char *icon)
{
    (void) title; (void) icon;
}

int SDL_ShowCursor(int toggle)
{
    (void) toggle;
    return 0;
}

static Uint16 g_mouse_x, g_mouse_y;
static Uint8 g_mouse_state;

void SDL_WarpMouse(Uint16 x, Uint16 y)
{
    g_mouse_x = x;
    g_mouse_y = y;
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SDL_MOUSEMOTION;
    ev.motion.x = x;
    ev.motion.y = y;
    ev.motion.state = g_mouse_state;
    SDL_PushEvent(&ev);
}

Uint8 SDL_GetMouseState(int *x, int *y)
{
    if (x) *x = g_mouse_x;
    if (y) *y = g_mouse_y;
    return g_mouse_state;
}

Uint8 SDL_GetAppState(void)
{
    return SDL_APPMOUSEFOCUS | SDL_APPINPUTFOCUS | SDL_APPACTIVE;
}

SDL_Rect **SDL_ListModes(SDL_PixelFormat *format, Uint32 flags)
{
    (void) format; (void) flags;
    return (SDL_Rect **) -1;
}

int SDL_WM_ToggleFullScreen(SDL_Surface *surface)
{
    (void) surface;
    return 1;
}

SDL_Joystick *SDL_JoystickOpen(int index)
{
    (void) index;
    return NULL;
}

int SDL_Init(Uint32 flags)
{
    (void) flags;
    event_init_once();
    if (!g_start_ms) g_start_ms = now_ms();
    return 0;
}

int SDL_InitSubSystem(Uint32 flags)
{
    if (flags & SDL_INIT_JOYSTICK) return -1;
    return 0;
}

void SDL_Quit(void)
{
    static bool quitting;
    if (quitting) return;
    quitting = true;
    ons_plat_log("[ons] SDL_Quit");
    Mix_CloseAudio();
    pthread_mutex_lock(&g_timer_mu);
    g_timer_quit = true;
    pthread_cond_broadcast(&g_timer_cv);
    bool have_timer = g_timer_thread_on;
    pthread_mutex_unlock(&g_timer_mu);
    if (have_timer) pthread_join(g_timer_thread, NULL);
    ons_plat_shutdown();
}

/* ----------------------------------------------------------- images */

int IMG_Init(int flags)
{
    (void) flags;
    return 0;
}

void IMG_Quit(void)
{
}

const char *IMG_GetError(void)
{
    return g_error;
}

int IMG_isPNG(SDL_RWops *src)
{
    size_t len = 0;
    int owned = 0;
    unsigned char *data = rw_get_data(src, &len, &owned);
    int ok = data && len >= 8 &&
             data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4e && data[3] == 0x47 &&
             data[4] == 0x0d && data[5] == 0x0a && data[6] == 0x1a && data[7] == 0x0a;
    if (owned) free(data);
    return ok ? 1 : 0;
}

SDL_Surface *IMG_Load_RW(SDL_RWops *src, int freesrc)
{
    size_t len = 0;
    int owned = 0;
    unsigned char *data = rw_get_data(src, &len, &owned);
    if (!data || len == 0) {
        set_error("IMG_Load_RW: no data");
        if (owned) free(data);
        if (freesrc) SDL_RWclose(src);
        return NULL;
    }
    int is_png = len >= 8 &&
                 data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4e && data[3] == 0x47;
    int w = 0, h = 0, comp = 0;
    unsigned char *rgba = stbi_load_from_memory(data, (int) len, &w, &h, &comp, 4);
    if (owned) free(data);
    if (!rgba) {
        set_error("IMG_Load_RW: %s", stbi_failure_reason() ? stbi_failure_reason() : "decode failed");
        if (freesrc) SDL_RWclose(src);
        return NULL;
    }
    /* JPEGs in ONScripter have no alpha channel; :a; images store the mask
     * in the right half and rely on Amask being zero so has_alpha is false. */
    SDL_Surface *s = surface_new(w, h, 32, 0x00ff0000, 0x0000ff00, 0x000000ff,
                                 is_png ? 0xff000000u : 0u);
    if (!s) {
        stbi_image_free(rgba);
        if (freesrc) SDL_RWclose(src);
        return NULL;
    }
    for (int y = 0; y < h; y++) {
        const unsigned char *sp = rgba + (size_t) y * (size_t) w * 4;
        Uint32 *dp = (Uint32 *) ((unsigned char *) s->pixels + (size_t) y * s->pitch);
        for (int x = 0; x < w; x++) {
            unsigned int r = sp[x * 4 + 0], g = sp[x * 4 + 1];
            unsigned int b = sp[x * 4 + 2], a = sp[x * 4 + 3];
            dp[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    stbi_image_free(rgba);
    if (freesrc) SDL_RWclose(src);
    return s;
}

SDL_Surface *IMG_LoadJPG_RW(SDL_RWops *src)
{
    return IMG_Load_RW(src, 0);
}

/* ------------------------------------------------------------ TTF */

struct TTF_Font {
    stbtt_fontinfo info;
    float scale;
    int ptsize;
    int ascent;
    int descent;
    int height;
    int line_skip;
    int style;
    int outline;
};

static unsigned char *g_ttf_data;
static size_t g_ttf_size;
static char g_ttf_path[1024];
static bool g_ttf_mapped;

static bool font_load_shared(const char *path)
{
    if (!path || !path[0]) return false;
    if (g_ttf_data && strcmp(path, g_ttf_path) == 0) return true;
    unsigned char *buf = NULL;
    size_t size = 0;
    bool mapped = false;

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        struct stat st;
        if (fstat(fd, &st) == 0 && st.st_size > 0) {
            void * map = mmap(NULL, (size_t) st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
            if (map != MAP_FAILED) {
                buf = (unsigned char *) map;
                size = (size_t) st.st_size;
                mapped = true;
            }
        }
        close(fd);
    }
    if (!buf) {
        FILE *fp = fopen(path, "rb");
        if (!fp) return false;
        if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return false; }
        long n = ftell(fp);
        if (n <= 0) { fclose(fp); return false; }
        if (fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return false; }
        buf = (unsigned char *) malloc((size_t) n);
        if (!buf) { fclose(fp); return false; }
        size_t got = fread(buf, 1, (size_t) n, fp);
        fclose(fp);
        if (got != (size_t) n) { free(buf); return false; }
        size = got;
    }
    int off = stbtt_GetFontOffsetForIndex(buf, 0);
    stbtt_fontinfo probe;
    if (off < 0 || !stbtt_InitFont(&probe, buf, off)) {
        if (mapped) munmap(buf, size); else free(buf);
        ons_plat_log("[ons] invalid font: %s", path);
        return false;
    }
    if (g_ttf_data) {
        if (g_ttf_mapped) munmap(g_ttf_data, g_ttf_size);
        else free(g_ttf_data);
    }
    g_ttf_data = buf;
    g_ttf_size = size;
    g_ttf_mapped = mapped;
    snprintf(g_ttf_path, sizeof(g_ttf_path), "%s", path);
    ons_plat_log("[ons] loaded font: %s (%u bytes%s)", path, (unsigned) size,
                 mapped ? ", mmap" : "");
    return true;
}

int TTF_Init(void)
{
    return 0;
}

void TTF_Quit(void)
{
}

TTF_Font *TTF_OpenFont(const char *file, int ptsize)
{
    if (ptsize <= 0) ptsize = 12;
    if (!font_load_shared(file)) return NULL;
    TTF_Font *f = (TTF_Font *) calloc(1, sizeof(*f));
    if (!f) return NULL;
    int off = stbtt_GetFontOffsetForIndex(g_ttf_data, 0);
    if (off < 0 || !stbtt_InitFont(&f->info, g_ttf_data, off)) {
        free(f);
        return NULL;
    }
    f->ptsize = ptsize;
    f->scale = stbtt_ScaleForPixelHeight(&f->info, (float) ptsize);
    int a = 0, d = 0, gap = 0;
    stbtt_GetFontVMetrics(&f->info, &a, &d, &gap);
    f->ascent = (int) floorf(a * f->scale + 0.5f);
    f->descent = (int) floorf(d * f->scale - 0.5f);
    if (f->descent > 0) f->descent = -f->descent;
    f->height = f->ascent - f->descent;
    f->line_skip = f->height + (int) floorf(gap * f->scale + 0.5f);
    f->style = TTF_STYLE_NORMAL;
    return f;
}

TTF_Font *TTF_OpenFontRW(SDL_RWops *src, int freesrc, int ptsize)
{
    size_t len = 0;
    int owned = 0;
    unsigned char *data = rw_get_data(src, &len, &owned);
    TTF_Font *f = NULL;
    if (data && len) {
        FILE *tmp = tmpfile();
        if (tmp) {
            fwrite(data, 1, len, tmp);
            long pos = ftell(tmp);
            rewind(tmp);
            char path[64];
            snprintf(path, sizeof(path), "/proc/self/fd/%d", fileno(tmp));
            f = TTF_OpenFont(path, ptsize);
            (void) pos;
            fclose(tmp);
        }
    }
    if (owned) free(data);
    if (freesrc) SDL_RWclose(src);
    return f;
}

void TTF_CloseFont(TTF_Font *font)
{
    free(font);
}

int TTF_SetFontStyle(TTF_Font *font, int style)
{
    if (!font) return 0;
    font->style = style;
    return 0;
}

int TTF_GetFontStyle(const TTF_Font *font)
{
    return font ? font->style : 0;
}

void TTF_SetFontOutline(TTF_Font *font, int outline)
{
    if (font) font->outline = outline;
}

int TTF_FontHeight(const TTF_Font *font)
{
    return font ? font->height : 0;
}

int TTF_FontAscent(const TTF_Font *font)
{
    return font ? font->ascent : 0;
}

int TTF_FontDescent(const TTF_Font *font)
{
    return font ? -font->descent : 0;
}

int TTF_FontLineSkip(const TTF_Font *font)
{
    return font ? font->line_skip : 0;
}

int TTF_GlyphMetrics(TTF_Font *font, Uint16 ch,
                     int *minx, int *maxx, int *miny, int *maxy, int *advance)
{
    if (!font) {
        if (minx) *minx = 0;
        if (maxx) *maxx = 0;
        if (miny) *miny = 0;
        if (maxy) *maxy = 0;
        if (advance) *advance = 0;
        return 0;
    }
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&font->info, ch, &adv, &lsb);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (ch != 0) {
        stbtt_GetCodepointBitmapBox(&font->info, ch, font->scale, font->scale,
                                    &x0, &y0, &x1, &y1);
    }
    if (minx) *minx = x0;
    if (maxx) *maxx = x1;
    if (miny) *miny = -y1;
    if (maxy) *maxy = -y0;
    if (advance) *advance = (int) floorf(adv * font->scale + 0.5f);
    return 0;
}

SDL_Surface *TTF_RenderGlyph_Shaded(TTF_Font *font, Uint16 ch, SDL_Color fg, SDL_Color bg)
{
    (void) fg; (void) bg;
    if (!font || ch == 0) return NULL;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetCodepointBitmapBox(&font->info, ch, font->scale, font->scale,
                                &x0, &y0, &x1, &y1);
    int w = x1 - x0;
    int h = y1 - y0;
    if (w <= 0 || h <= 0) return NULL;
    SDL_Surface *s = surface_new(w, h, 8, 0, 0, 0, 0);
    if (!s) return NULL;
    stbtt_MakeCodepointBitmap(&font->info, (unsigned char *) s->pixels,
                              w, h, s->pitch, font->scale, font->scale, ch);
    return s;
}

/* ----------------------------------------------------------- audio */

#define ONS_DEFAULT_RATE 22050
#define ONS_MAX_CHANNELS 64
#define ONS_MIX_FRAMES 512
#define ONS_MUSIC_FIFO_CAP 4096

struct Mix_Chunk {
    int16_t *pcm;
    uint32_t frames;
    int volume;
};

typedef struct {
    bool active;
    Mix_Chunk *chunk;
    uint32_t pos;
    int loops;
    int volume;
} mix_channel_t;

enum { MUS_NONE = 0, MUS_MP3, MUS_OGG };

struct Mix_Music {
    int kind;
    unsigned char *data;
    size_t size;
    int owns_data;
    int src_rate;
    int src_ch;
    int loops;
    volatile int playing;
    int eof;
    drmp3 mp3;
    stb_vorbis *ogg;
    int16_t *fifo;
    int fifo_frames;
    int fifo_pos;
    double frac;
};

static pthread_mutex_t g_audio_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_audio_thread;
static bool g_audio_thread_on;
static bool g_audio_open;
static bool g_audio_quit;
static int g_audio_fd = -1;
static int g_audio_rate = ONS_DEFAULT_RATE;
static int g_audio_channels = 2;
static mix_channel_t g_channels[ONS_MAX_CHANNELS];
static int g_num_channels = ONS_MAX_CHANNELS;
static int g_music_volume = MIX_MAX_VOLUME;
static Mix_Music *g_music;
static void (*g_channel_finished)(int) = NULL;
static void (*g_music_finished)(void) = NULL;
static void (*g_music_hook)(void *, Uint8 *, int) = NULL;
static void *g_music_hook_arg = NULL;
static int g_music_loads_logged;

static void audio_log_once(const char *fmt, ...)
{
    static int count;
    if (count >= 12) return;
    count++;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    ons_plat_log("[ons] %s", buf);
}

static int audio_decode_ogg(const unsigned char *data, size_t size, int16_t **out,
                            int *out_ch, int *out_rate, size_t *out_frames)
{
    int err = 0;
    stb_vorbis *v = stb_vorbis_open_memory(data, (int) size, &err, NULL);
    if (!v) return -1;
    stb_vorbis_info info = stb_vorbis_get_info(v);
    int ch = info.channels > 2 ? 2 : info.channels;
    if (ch < 1) ch = 1;
    int rate = (int) info.sample_rate;
    size_t cap = 4096;
    int16_t *buf = (int16_t *) malloc(cap * (size_t) ch * sizeof(int16_t));
    size_t total = 0;
    if (!buf) {
        stb_vorbis_close(v);
        return -1;
    }
    for (;;) {
        if (total + 2048 > cap) {
            cap *= 2;
            int16_t *nb = (int16_t *) realloc(buf, cap * (size_t) ch * sizeof(int16_t));
            if (!nb) {
                free(buf);
                stb_vorbis_close(v);
                return -1;
            }
            buf = nb;
        }
        int got = stb_vorbis_get_samples_short_interleaved(
            v, ch, buf + total * (size_t) ch,
            (int) ((cap - total) * (size_t) ch));
        if (got <= 0) break;
        total += (size_t) got;
    }
    stb_vorbis_close(v);
    if (total == 0) {
        free(buf);
        return -1;
    }
    *out = buf;
    *out_ch = ch;
    *out_rate = rate;
    *out_frames = total;
    return 0;
}

static int audio_decode_mp3(const unsigned char *data, size_t size, int16_t **out,
                            int *out_ch, int *out_rate, size_t *out_frames)
{
    drmp3 mp3;
    if (!drmp3_init_memory(&mp3, data, size, NULL)) return -1;
    int ch = (int) (int) mp3.channels;
    int rate = (int) (int) mp3.sampleRate;
    if (ch < 1) ch = 1;
    if (ch > 2) ch = 2;
    size_t cap = 4096;
    int16_t *buf = (int16_t *) malloc(cap * (size_t) ch * sizeof(int16_t));
    size_t total = 0;
    if (!buf) {
        drmp3_uninit(&mp3);
        return -1;
    }
    for (;;) {
        if (total + 2048 > cap) {
            cap *= 2;
            int16_t *nb = (int16_t *) realloc(buf, cap * (size_t) ch * sizeof(int16_t));
            if (!nb) {
                free(buf);
                drmp3_uninit(&mp3);
                return -1;
            }
            buf = nb;
        }
        drmp3_uint64 got = drmp3_read_pcm_frames_s16(&mp3, (drmp3_uint64) (cap - total),
                                                      buf + total * (size_t) ch);
        if (got == 0) break;
        total += (size_t) got;
    }
    drmp3_uninit(&mp3);
    if (total == 0) {
        free(buf);
        return -1;
    }
    *out = buf;
    *out_ch = ch;
    *out_rate = rate;
    *out_frames = total;
    return 0;
}

static int audio_decode_wav(const unsigned char *data, size_t size, int16_t **out,
                            int *out_ch, int *out_rate, size_t *out_frames)
{
    drwav wav;
    if (!drwav_init_memory(&wav, data, size, NULL)) return -1;
    int raw_ch = (int) wav.channels;
    int ch = raw_ch;
    int rate = (int) wav.sampleRate;
    if (ch < 1) ch = 1;
    if (ch > 2) ch = 2;
    size_t cap = 4096;
    int16_t *buf = (int16_t *) malloc(cap * (size_t) ch * sizeof(int16_t));
    size_t total = 0;
    if (!buf) {
        drwav_uninit(&wav);
        return -1;
    }
    if (raw_ch < 1 || raw_ch > 8) raw_ch = raw_ch < 1 ? 1 : 8;
    int16_t *tmp = (int16_t *) malloc(4096 * (size_t) raw_ch * sizeof(int16_t));
    if (!tmp) {
        free(buf);
        drwav_uninit(&wav);
        return -1;
    }
    for (;;) {
        drwav_uint64 got = drwav_read_pcm_frames_s16(&wav, 4096 / (drwav_uint64) raw_ch, tmp);
        if (got == 0) break;
        if (total + (size_t) got > cap) {
            while (total + (size_t) got > cap) cap *= 2;
            int16_t *nb = (int16_t *) realloc(buf, cap * (size_t) ch * sizeof(int16_t));
            if (!nb) {
                free(tmp);
                free(buf);
                drwav_uninit(&wav);
                return -1;
            }
            buf = nb;
        }
        size_t n = (size_t) got * (size_t) raw_ch;
        if (raw_ch == ch) {
            memcpy(buf + total * (size_t) ch, tmp, (size_t) got * (size_t) ch * sizeof(int16_t));
        } else {
            for (size_t i = 0; i < (size_t) got; i++) {
                buf[(total + i) * (size_t) ch] = tmp[i * raw_ch];
                buf[(total + i) * (size_t) ch + 1] = tmp[i * raw_ch + 1];
            }
        }
        total += (size_t) got;
        (void) n;
    }
    free(tmp);
    drwav_uninit(&wav);
    if (total == 0) {
        free(buf);
        return -1;
    }
    *out = buf;
    *out_ch = ch;
    *out_rate = rate;
    *out_frames = total;
    return 0;
}

static Mix_Chunk *chunk_from_raw(int16_t *raw, size_t frames, int src_ch, int src_rate)
{
    if (!raw || frames == 0) {
        free(raw);
        return NULL;
    }
    Mix_Chunk *c = (Mix_Chunk *) calloc(1, sizeof(*c));
    if (!c) {
        free(raw);
        return NULL;
    }
    c->volume = MIX_MAX_VOLUME;
    if (src_rate == g_audio_rate && src_ch == 2) {
        c->pcm = raw;
        c->frames = (uint32_t) frames;
        return c;
    }
    uint32_t out_frames = (uint32_t) ((double) frames * (double) g_audio_rate /
                                       (double) (src_rate > 0 ? src_rate : g_audio_rate) + 0.999);
    if (out_frames < 1) out_frames = 1;
    int16_t *pcm = (int16_t *) malloc((size_t) out_frames * 2 * sizeof(int16_t));
    if (!pcm) {
        free(raw);
        free(c);
        return NULL;
    }
    int sr_ch = src_ch > 2 ? 2 : src_ch;
    double step = (src_rate > 0 ? (double) src_rate : (double) g_audio_rate) /
                  (double) g_audio_rate;
    for (uint32_t i = 0; i < out_frames; i++) {
        double pos = (double) i * step;
        size_t i0 = (size_t) pos;
        if (i0 >= frames) i0 = frames - 1;
        size_t i1 = i0 + 1 < frames ? i0 + 1 : i0;
        double fr = pos - (double) i0;
        if (fr < 0) fr = 0;
        if (fr > 1) fr = 1;
        if (sr_ch <= 1) {
            double s0 = raw[i0], s1 = raw[i1];
            int16_t v = (int16_t) (s0 + (s1 - s0) * fr);
            pcm[i * 2] = v;
            pcm[i * 2 + 1] = v;
        } else {
            double l0 = raw[i0 * 2], r0 = raw[i0 * 2 + 1];
            double l1 = raw[i1 * 2], r1 = raw[i1 * 2 + 1];
            pcm[i * 2] = (int16_t) (l0 + (l1 - l0) * fr);
            pcm[i * 2 + 1] = (int16_t) (r0 + (r1 - r0) * fr);
        }
    }
    free(raw);
    c->pcm = pcm;
    c->frames = out_frames;
    return c;
}

Mix_Chunk *Mix_LoadWAV_RW(SDL_RWops *src, int freesrc)
{
    size_t len = 0;
    int owned = 0;
    unsigned char *data = rw_get_data(src, &len, &owned);
    if (!data || len < 4) {
        audio_log_once("chunk load: empty RWops");
        if (owned) free(data);
        if (freesrc) SDL_RWclose(src);
        return NULL;
    }
    int16_t *raw = NULL;
    int ch = 0, rate = 0;
    size_t frames = 0;
    int rc = -1;
    if (len >= 12 && memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WAVE", 4) == 0)
        rc = audio_decode_wav(data, len, &raw, &ch, &rate, &frames);
    else if (memcmp(data, "OggS", 4) == 0)
        rc = audio_decode_ogg(data, len, &raw, &ch, &rate, &frames);
    else if ((len >= 3 && memcmp(data, "ID3", 3) == 0) ||
             (len >= 2 && data[0] == 0xff && (data[1] & 0xe0) == 0xe0))
        rc = audio_decode_mp3(data, len, &raw, &ch, &rate, &frames);
    else {
        /* Last resort: let stb_vorbis and dr_mp3 try. */
        rc = audio_decode_ogg(data, len, &raw, &ch, &rate, &frames);
        if (rc != 0) rc = audio_decode_mp3(data, len, &raw, &ch, &rate, &frames);
    }
    if (owned) free(data);
    if (freesrc) SDL_RWclose(src);
    if (rc != 0) {
        audio_log_once("chunk load failed (%u bytes)", (unsigned) len);
        return NULL;
    }
    Mix_Chunk *c = chunk_from_raw(raw, frames, ch, rate);
    if (c) {
        audio_log_once("chunk: %d Hz %d ch %lu frames -> %lu out frames",
                       rate, ch, (unsigned long) frames, (unsigned long) c->frames);
    }
    return c;
}

static void music_close_decoder(Mix_Music *m)
{
    if (!m) return;
    if (m->kind == MUS_OGG && m->ogg) {
        stb_vorbis_close(m->ogg);
        m->ogg = NULL;
    } else if (m->kind == MUS_MP3) {
        drmp3_uninit(&m->mp3);
    }
}

static int music_open_decoder(Mix_Music *m)
{
    m->eof = 0;
    m->fifo_frames = 0;
    m->fifo_pos = 0;
    m->frac = 0.0;
    if (m->kind == MUS_OGG) {
        if (m->ogg) stb_vorbis_close(m->ogg);
        int err = 0;
        m->ogg = stb_vorbis_open_memory(m->data, (int) m->size, &err, NULL);
        return m->ogg ? 0 : -1;
    }
    if (m->kind == MUS_MP3) {
        memset(&m->mp3, 0, sizeof(m->mp3));
        if (!drmp3_init_memory(&m->mp3, m->data, m->size, NULL)) return -1;
        return 0;
    }
    return -1;
}

static Mix_Music *music_new_from_buffer(unsigned char *data, size_t size, int owns_data)
{
    int kind = MUS_NONE;
    int rate = 0, ch = 0;
    if (size >= 4 && memcmp(data, "OggS", 4) == 0) {
        int err = 0;
        stb_vorbis *v = stb_vorbis_open_memory(data, (int) size, &err, NULL);
        if (!v) return NULL;
        stb_vorbis_info info = stb_vorbis_get_info(v);
        rate = (int) info.sample_rate;
        ch = info.channels > 2 ? 2 : info.channels;
        stb_vorbis_close(v);
        kind = MUS_OGG;
    } else {
        drmp3 probe;
        if (!drmp3_init_memory(&probe, data, size, NULL)) return NULL;
        rate = (int) (int) probe.sampleRate;
        ch = (int) (int) probe.channels;
        drmp3_uninit(&probe);
        if (ch < 1) ch = 1;
        if (ch > 2) ch = 2;
        kind = MUS_MP3;
    }
    Mix_Music *m = (Mix_Music *) calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->kind = kind;
    m->data = data;
    m->size = size;
    m->owns_data = owns_data;
    m->src_rate = rate > 0 ? rate : ONS_DEFAULT_RATE;
    m->src_ch = ch > 0 ? ch : 1;
    m->loops = 0;
    m->fifo = (int16_t *) malloc((size_t) ONS_MUSIC_FIFO_CAP * (size_t) m->src_ch * sizeof(int16_t));
    if (!m->fifo) {
        music_close_decoder(m);
        free(m);
        return NULL;
    }
    if (music_open_decoder(m) != 0) {
        free(m->fifo);
        free(m);
        return NULL;
    }
    if (g_music_loads_logged < 12) {
        g_music_loads_logged++;
        ons_plat_log("[ons] music load: %s %d Hz %d ch (%u bytes)",
                     kind == MUS_OGG ? "ogg" : "mp3", rate, ch, (unsigned) size);
    }
    return m;
}

Mix_Music *Mix_LoadMUS_RW(SDL_RWops *rw)
{
    if (!rw) return NULL;
    if (rw->type == 0) {
        unsigned char *data = rw->mem;
        size_t size = rw->size;
        SDL_RWclose(rw);
        return music_new_from_buffer(data, size, 0);
    }
    size_t len = 0;
    int owned = 0;
    unsigned char *data = rw_get_data(rw, &len, &owned);
    SDL_RWclose(rw);
    if (!data) return NULL;
    Mix_Music *m = music_new_from_buffer(data, len, 1);
    if (!m && owned) free(data);
    return m;
}

Mix_Music *Mix_LoadMUS(const char *file)
{
    if (!file) return NULL;
    FILE *fp = fopen(file, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    if (n <= 0) { fclose(fp); return NULL; }
    fseek(fp, 0, SEEK_SET);
    unsigned char *data = (unsigned char *) malloc((size_t) n);
    if (!data) { fclose(fp); return NULL; }
    size_t got = fread(data, 1, (size_t) n, fp);
    fclose(fp);
    if (got != (size_t) n) { free(data); return NULL; }
    Mix_Music *m = music_new_from_buffer(data, got, 1);
    if (!m) free(data);
    return m;
}

void Mix_FreeMusic(Mix_Music *music)
{
    if (!music) return;
    pthread_mutex_lock(&g_audio_mu);
    if (g_music == music) {
        g_music->playing = 0;
        g_music = NULL;
    }
    music_close_decoder(music);
    free(music->fifo);
    if (music->owns_data) free(music->data);
    pthread_mutex_unlock(&g_audio_mu);
    free(music);
}

static void music_fill(Mix_Music *m)
{
    if (!m || m->eof) return;
    if (m->fifo_pos > 0 && (m->fifo_pos > ONS_MUSIC_FIFO_CAP / 2 ||
                            m->fifo_frames == ONS_MUSIC_FIFO_CAP)) {
        int remain = m->fifo_frames - m->fifo_pos;
        if (remain > 0) {
            memmove(m->fifo, m->fifo + (size_t) m->fifo_pos * (size_t) m->src_ch,
                    (size_t) remain * (size_t) m->src_ch * sizeof(int16_t));
        }
        m->fifo_frames = remain;
        m->fifo_pos = 0;
    }
    int room = ONS_MUSIC_FIFO_CAP - m->fifo_frames;
    if (room <= 0) return;
    int16_t *dst = m->fifo + (size_t) m->fifo_frames * (size_t) m->src_ch;
    int got = 0;
    if (m->kind == MUS_OGG) {
        if (!m->ogg) { m->eof = 1; return; }
        got = stb_vorbis_get_samples_short_interleaved(
            m->ogg, m->src_ch, dst, room * m->src_ch);
    } else if (m->kind == MUS_MP3) {
        got = (int) drmp3_read_pcm_frames_s16(&m->mp3, (drmp3_uint64) room, dst);
    }
    if (got > 0)
        m->fifo_frames += got;
    else
        m->eof = 1;
}

static int music_restart(Mix_Music *m)
{
    m->fifo_frames = 0;
    m->fifo_pos = 0;
    m->frac = 0.0;
    m->eof = 0;
    if (m->kind == MUS_OGG) {
        if (!m->ogg || !stb_vorbis_seek_start(m->ogg)) {
            if (m->ogg) stb_vorbis_close(m->ogg);
            int err = 0;
            m->ogg = stb_vorbis_open_memory(m->data, (int) m->size, &err, NULL);
            if (!m->ogg) return -1;
        }
        return 0;
    }
    if (m->kind == MUS_MP3) {
        if (!drmp3_seek_to_pcm_frame(&m->mp3, 0)) {
            drmp3_uninit(&m->mp3);
            if (!drmp3_init_memory(&m->mp3, m->data, m->size, NULL)) return -1;
        }
        return 0;
    }
    return -1;
}

static bool music_next_frame(Mix_Music *m, int16_t *ol, int16_t *or_)
{
    double ratio = (double) m->src_rate / (double) g_audio_rate;
    for (;;) {
        if (m->fifo_pos >= m->fifo_frames) {
            music_fill(m);
            if (m->fifo_pos >= m->fifo_frames) {
                if (m->eof) {
                    if (m->loops < 0 || m->loops > 0) {
                        if (m->loops > 0) m->loops--;
                        if (music_restart(m) == 0) continue;
                    }
                    return false;
                }
                return false;
            }
        }
        if (!m->eof && m->fifo_pos + 1 >= m->fifo_frames) {
            music_fill(m);
            if (m->fifo_pos >= m->fifo_frames && m->eof) {
                if (m->loops < 0 || m->loops > 0) {
                    if (m->loops > 0) m->loops--;
                    if (music_restart(m) == 0) continue;
                }
                return false;
            }
        }
        int i = m->fifo_pos;
        if (i >= m->fifo_frames) continue;
        int i1 = (i + 1 < m->fifo_frames) ? i + 1 : i;
        double f = (i + 1 < m->fifo_frames) ? m->frac : 0.0;
        int32_t l0, r0, l1, r1;
        if (m->src_ch <= 1) {
            l0 = r0 = m->fifo[i];
            l1 = r1 = m->fifo[i1];
        } else {
            l0 = m->fifo[i * 2];
            r0 = m->fifo[i * 2 + 1];
            l1 = m->fifo[i1 * 2];
            r1 = m->fifo[i1 * 2 + 1];
        }
        *ol = (int16_t) (l0 + (l1 - l0) * f);
        *or_ = (int16_t) (r0 + (r1 - r0) * f);
        if (i + 1 < m->fifo_frames) {
            double next = m->frac + ratio;
            int adv = (int) next;
            m->frac = next - adv;
            if (adv > 0) m->fifo_pos += adv;
        } else {
            m->fifo_pos = m->fifo_frames;
            m->frac = 0.0;
        }
        return true;
    }
}

static void *audio_thread_fn(void *arg)
{
    (void) arg;
    int16_t mix[ONS_MIX_FRAMES * 2];
    int32_t acc[ONS_MIX_FRAMES * 2];
    int finished[ONS_MAX_CHANNELS];
    for (;;) {
        pthread_mutex_lock(&g_audio_mu);
        if (g_audio_quit || !g_audio_open) {
            pthread_mutex_unlock(&g_audio_mu);
            break;
        }
        int frames = ONS_MIX_FRAMES;
        memset(acc, 0, (size_t) frames * 2 * sizeof(int32_t));
        int nfin = 0;
        for (int i = 0; i < g_num_channels && i < ONS_MAX_CHANNELS; i++) {
            mix_channel_t *c = &g_channels[i];
            if (!c->active || !c->chunk || !c->chunk->pcm || c->chunk->frames == 0) continue;
            int vol = c->volume;
            if (vol < 0) vol = 0;
            if (vol > MIX_MAX_VOLUME) vol = MIX_MAX_VOLUME;
            int done = 0;
            while (done < frames && c->active && c->chunk) {
                Mix_Chunk *ck = c->chunk;
                if (c->pos >= ck->frames) c->pos = 0;
                uint32_t remain = ck->frames - c->pos;
                int n = (frames - done) < (int) remain ? (frames - done) : (int) remain;
                for (int j = 0; j < n; j++) {
                    acc[(done + j) * 2] += (int32_t) ck->pcm[(c->pos + (uint32_t) j) * 2] * vol;
                    acc[(done + j) * 2 + 1] += (int32_t) ck->pcm[(c->pos + (uint32_t) j) * 2 + 1] * vol;
                }
                c->pos += (uint32_t) n;
                done += n;
                if (c->pos >= ck->frames) {
                    if (c->loops < 0) {
                        c->pos = 0;
                    } else if (c->loops > 0) {
                        c->loops--;
                        c->pos = 0;
                    } else {
                        c->active = false;
                        c->chunk = NULL;
                        if (nfin < ONS_MAX_CHANNELS) finished[nfin++] = i;
                    }
                }
            }
        }
        void (*mfin)(void) = NULL;
        if (g_music && g_music->playing) {
            int vol = g_music_volume;
            if (vol < 0) vol = 0;
            if (vol > MIX_MAX_VOLUME) vol = MIX_MAX_VOLUME;
            int done = 0;
            for (int j = 0; j < frames; j++) {
                int16_t l = 0, r = 0;
                if (!music_next_frame(g_music, &l, &r)) {
                    g_music->playing = 0;
                    mfin = g_music_finished;
                    done = 1;
                    break;
                }
                acc[j * 2] += (int32_t) l * vol;
                acc[j * 2 + 1] += (int32_t) r * vol;
            }
            (void) done;
        }
        for (int i = 0; i < frames * 2; i++) {
            int32_t v = acc[i] >> 7;
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            mix[i] = (int16_t) v;
        }
        int fd = g_audio_fd;
        int rate = g_audio_rate;
        pthread_mutex_unlock(&g_audio_mu);

        if (g_channel_finished)
            for (int i = 0; i < nfin; i++) g_channel_finished(finished[i]);
        if (mfin) mfin();

        if (fd >= 0) {
            if (shelf_audioc_stream_write(fd, mix, (uint32_t) frames, 2) != 0) {
                ons_plat_log("[ons] audiod stream write failed; continuing silent");
                pthread_mutex_lock(&g_audio_mu);
                if (g_audio_fd == fd) {
                    close(fd);
                    g_audio_fd = -1;
                }
                pthread_mutex_unlock(&g_audio_mu);
            }
        } else {
            uint32_t sleep_us = (uint32_t) ((uint64_t) frames * 1000000ull / (uint64_t) (rate > 0 ? rate : ONS_DEFAULT_RATE));
            if (sleep_us > 0) usleep(sleep_us);
        }
    }
    return NULL;
}

int Mix_OpenAudio(int frequency, Uint16 format, int channels, int chunksize)
{
    (void) chunksize;
    if (g_audio_open) Mix_CloseAudio();
    g_audio_rate = frequency > 0 ? frequency : ONS_DEFAULT_RATE;
    g_audio_channels = channels > 0 ? channels : 2;
    (void) format;
    memset(g_channels, 0, sizeof(g_channels));
    for (int i = 0; i < ONS_MAX_CHANNELS; i++) g_channels[i].volume = MIX_MAX_VOLUME;
    g_num_channels = ONS_MAX_CHANNELS;

    bool null_audio = getenv("SHELF_EMU_NULL_AUDIO") != NULL;
    pthread_mutex_lock(&g_audio_mu);
    g_audio_open = true;
    g_audio_quit = false;
    g_audio_fd = -1;
    if (!null_audio) {
        g_audio_fd = shelf_audioc_stream_open((unsigned int) g_audio_rate, 2,
                                              "s16le", "shelf-ons", 1);
    }
    int fd = g_audio_fd;
    pthread_mutex_unlock(&g_audio_mu);
    ons_plat_log("[ons] audio open %d Hz stereo audiod=%s%s",
                 g_audio_rate, fd >= 0 ? "ok" : "absent",
                 null_audio ? " (null)" : "");
    if (!g_audio_thread_on) {
        if (pthread_create(&g_audio_thread, NULL, audio_thread_fn, NULL) != 0) {
            set_error("audio thread create failed");
            return -1;
        }
        g_audio_thread_on = true;
    }
    return 0;
}

void Mix_CloseAudio(void)
{
    pthread_mutex_lock(&g_audio_mu);
    if (!g_audio_open && !g_audio_thread_on) {
        pthread_mutex_unlock(&g_audio_mu);
        return;
    }
    g_audio_open = false;
    g_audio_quit = true;
    pthread_mutex_unlock(&g_audio_mu);
    if (g_audio_thread_on) {
        pthread_join(g_audio_thread, NULL);
        g_audio_thread_on = false;
    }
    pthread_mutex_lock(&g_audio_mu);
    if (g_audio_fd >= 0) {
        close(g_audio_fd);
        g_audio_fd = -1;
    }
    pthread_mutex_unlock(&g_audio_mu);
}

int Mix_QuerySpec(int *frequency, Uint16 *format, int *channels)
{
    if (frequency) *frequency = g_audio_rate;
    if (format) *format = AUDIO_S16SYS;
    if (channels) *channels = g_audio_channels;
    return 1;
}

int Mix_AllocateChannels(int numchans)
{
    if (numchans < 0 || numchans > ONS_MAX_CHANNELS) numchans = ONS_MAX_CHANNELS;
    pthread_mutex_lock(&g_audio_mu);
    for (int i = 0; i < ONS_MAX_CHANNELS; i++) {
        g_channels[i].active = false;
        g_channels[i].chunk = NULL;
        g_channels[i].pos = 0;
        g_channels[i].loops = 0;
        g_channels[i].volume = MIX_MAX_VOLUME;
    }
    g_num_channels = numchans;
    pthread_mutex_unlock(&g_audio_mu);
    return numchans;
}

void Mix_ChannelFinished(void (*channel_finished)(int channel))
{
    g_channel_finished = channel_finished;
}

void Mix_HookMusic(void (*mix_func)(void *udata, Uint8 *stream, int len), void *arg)
{
    g_music_hook = mix_func;
    g_music_hook_arg = arg;
    (void) g_music_hook;
    (void) g_music_hook_arg;
}

void Mix_HookMusicFinished(void (*music_finished)(void))
{
    g_music_finished = music_finished;
}

int Mix_PlayChannel(int channel, Mix_Chunk *chunk, int loops)
{
    if (!chunk || !chunk->pcm || chunk->frames == 0) return -1;
    pthread_mutex_lock(&g_audio_mu);
    if (channel < 0) {
        channel = -1;
        for (int i = 0; i < g_num_channels && i < ONS_MAX_CHANNELS; i++) {
            if (!g_channels[i].active) {
                channel = i;
                break;
            }
        }
        if (channel < 0) channel = 0;
    }
    if (channel >= g_num_channels || channel >= ONS_MAX_CHANNELS) {
        pthread_mutex_unlock(&g_audio_mu);
        return -1;
    }
    mix_channel_t *c = &g_channels[channel];
    c->chunk = chunk;
    c->pos = 0;
    c->loops = loops;
    c->active = true;
    pthread_mutex_unlock(&g_audio_mu);
    return channel;
}

void Mix_Pause(int channel)
{
    pthread_mutex_lock(&g_audio_mu);
    if (channel < 0) {
        for (int i = 0; i < ONS_MAX_CHANNELS; i++) {
            g_channels[i].active = false;
            g_channels[i].chunk = NULL;
        }
    } else if (channel < ONS_MAX_CHANNELS) {
        g_channels[channel].active = false;
        g_channels[channel].chunk = NULL;
    }
    pthread_mutex_unlock(&g_audio_mu);
}

int Mix_Volume(int channel, int volume)
{
    if (volume < 0) volume = 0;
    if (volume > MIX_MAX_VOLUME) volume = MIX_MAX_VOLUME;
    pthread_mutex_lock(&g_audio_mu);
    int old = 0;
    if (channel < 0) {
        old = g_channels[0].volume;
        for (int i = 0; i < ONS_MAX_CHANNELS; i++) g_channels[i].volume = volume;
    } else if (channel < ONS_MAX_CHANNELS) {
        old = g_channels[channel].volume;
        g_channels[channel].volume = volume;
    }
    pthread_mutex_unlock(&g_audio_mu);
    return old;
}

void Mix_FreeChunk(Mix_Chunk *chunk)
{
    if (!chunk) return;
    pthread_mutex_lock(&g_audio_mu);
    for (int i = 0; i < ONS_MAX_CHANNELS; i++) {
        if (g_channels[i].chunk == chunk) {
            g_channels[i].active = false;
            g_channels[i].chunk = NULL;
        }
    }
    pthread_mutex_unlock(&g_audio_mu);
    free(chunk->pcm);
    free(chunk);
}

int Mix_PlayMusic(Mix_Music *music, int loops)
{
    if (!music) return -1;
    pthread_mutex_lock(&g_audio_mu);
    if (g_music && g_music != music) g_music->playing = 0;
    if (music->kind == MUS_OGG && music->ogg) {
        stb_vorbis_close(music->ogg);
        music->ogg = NULL;
    } else if (music->kind == MUS_MP3) {
        drmp3_uninit(&music->mp3);
    }
    g_music = music;
    music->loops = loops;
    if (music_open_decoder(music) != 0) {
        music->playing = 0;
        pthread_mutex_unlock(&g_audio_mu);
        return -1;
    }
    music->playing = 1;
    pthread_mutex_unlock(&g_audio_mu);
    return 0;
}

int Mix_PlayingMusic(void)
{
    pthread_mutex_lock(&g_audio_mu);
    int p = g_music && g_music->playing ? 1 : 0;
    pthread_mutex_unlock(&g_audio_mu);
    return p;
}

int Mix_PauseMusic(void)
{
    pthread_mutex_lock(&g_audio_mu);
    if (g_music) g_music->playing = 0;
    pthread_mutex_unlock(&g_audio_mu);
    return 0;
}

int Mix_ResumeMusic(void)
{
    return 0;
}

int Mix_HaltMusic(void)
{
    pthread_mutex_lock(&g_audio_mu);
    if (g_music) g_music->playing = 0;
    pthread_mutex_unlock(&g_audio_mu);
    return 0;
}

int Mix_VolumeMusic(int volume)
{
    if (volume < 0) volume = 0;
    if (volume > MIX_MAX_VOLUME) volume = MIX_MAX_VOLUME;
    pthread_mutex_lock(&g_audio_mu);
    int old = g_music_volume;
    g_music_volume = volume;
    pthread_mutex_unlock(&g_audio_mu);
    return old;
}

int Mix_SetMusicPosition(double position)
{
    if (position < 0) position = 0;
    pthread_mutex_lock(&g_audio_mu);
    Mix_Music *m = g_music;
    if (m) {
        uint64_t frame = (uint64_t) (position * (double) m->src_rate);
        int ok = 0;
        if (m->kind == MUS_OGG && m->ogg) {
            ok = stb_vorbis_seek(m->ogg, (unsigned int) frame) != 0;
        } else if (m->kind == MUS_MP3) {
            ok = drmp3_seek_to_pcm_frame(&m->mp3, frame) != 0;
        }
        if (ok) {
            m->fifo_frames = 0;
            m->fifo_pos = 0;
            m->frac = 0.0;
            m->eof = 0;
        }
    }
    pthread_mutex_unlock(&g_audio_mu);
    return 0;
}

int Mix_SetMusicCMD(const char *command)
{
    (void) command;
    return 0;
}

/* ------------------------------------------------------------ bzlib stub */

#include "bzlib.h"

struct BZFILE { int dummy; };

BZFILE *BZ2_bzReadOpen(int *bzerror, FILE *f, int verbosity, int small,
                       void *unused, int nUnused)
{
    (void) f; (void) verbosity; (void) small; (void) unused; (void) nUnused;
    if (bzerror) *bzerror = BZ_OK;
    return NULL;
}

int BZ2_bzRead(int *bzerror, BZFILE *b, void *buf, int len)
{
    (void) b; (void) buf; (void) len;
    if (bzerror) *bzerror = BZ_OK;
    return 0;
}

void BZ2_bzReadGetUnused(int *bzerror, BZFILE *b, void **unused, int *nUnused)
{
    (void) b;
    if (bzerror) *bzerror = BZ_OK;
    if (unused) *unused = NULL;
    if (nUnused) *nUnused = 0;
}

void BZ2_bzReadClose(int *bzerror, BZFILE *b)
{
    (void) b;
    if (bzerror) *bzerror = BZ_OK;
}

BZFILE *BZ2_bzWriteOpen(int *bzerror, FILE *f, int blockSize100k,
                        int verbosity, int workFactor)
{
    (void) f; (void) blockSize100k; (void) verbosity; (void) workFactor;
    if (bzerror) *bzerror = BZ_OK;
    return NULL;
}

void BZ2_bzWrite(int *bzerror, BZFILE *b, void *buf, int len)
{
    (void) b; (void) buf; (void) len;
    if (bzerror) *bzerror = BZ_OK;
}

void BZ2_bzWriteClose(int *bzerror, BZFILE *b, int abandon,
                      unsigned int *nbytes_in, unsigned int *nbytes_out)
{
    (void) b; (void) abandon;
    if (bzerror) *bzerror = BZ_OK;
    if (nbytes_in) *nbytes_in = 0;
    if (nbytes_out) *nbytes_out = 0;
}
