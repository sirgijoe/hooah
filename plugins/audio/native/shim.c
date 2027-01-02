/* shim.c: the C half of the audio plugin. Only hua_plugin.h, the C library and the vendored decoders (../vendor):
   dr_wav, dr_flac and dr_mp3 (as bundled in miniaudio, prefix ma_dr_) and stb_vorbis. The prototypes of the hp_audio_* functions
   come from audio.gen.h (force-included by the driver). Everything else here is static, including every function of the decoders.

   What this file does: it sniffs the format from the first bytes, decodes a whole file held in memory to 16-bit little-endian
   interleaved PCM, and refuses more than `max_frames` frames (a decoding bomb: a few bytes can claim hours of audio). It also holds the
   small sample helpers (to_mono, resample, gain, encode_wav). Nothing here opens a file, a socket or a thread.
   Failure codes (NativeError.code): 1 bad data, 2 too big, 3 unsupported; the Hooah side maps them to audio.Error. */
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "hua_plugin.h"

#include "hp_ma_compat.h"
#include "ma_dr_wav.h"
#include "ma_dr_flac.h"
#include "ma_dr_mp3.h"

/* stb_vorbis: its API is `extern`, which would export stb_vorbis_* from the program; make all of it static instead */
/* stb_vorbis allocates with malloc/realloc/free and leaks on some error paths of a damaged file. Its three calls go to this tracker for the
   length of the include: every live block is on a list, the total is capped, and `vorbis_release` frees whatever a failed or finished open left
   behind. A request that is negative as an int (it arrives as a huge size_t) or over the cap is refused with NULL, as a failed malloc would be. */
#define VORBIS_MEM_CAP ((size_t)64 << 20)
typedef struct VBlk { struct VBlk* next; struct VBlk* prev; size_t size; size_t pad; } VBlk;
static VBlk* g_vblk = NULL;
static size_t g_vlive = 0;
static void* vorbis_malloc(size_t n) {
    if (n > VORBIS_MEM_CAP || g_vlive + n > VORBIS_MEM_CAP) return NULL;
    VBlk* b = (VBlk*)malloc(sizeof(VBlk) + n);
    if (!b) return NULL;
    b->size = n; b->prev = NULL; b->next = g_vblk;
    if (g_vblk) g_vblk->prev = b;
    g_vblk = b; g_vlive += n;
    return (void*)(b + 1);
}
static void vorbis_free(void* p) {
    if (!p) return;
    VBlk* b = (VBlk*)p - 1;
    if (b->prev) b->prev->next = b->next; else g_vblk = b->next;
    if (b->next) b->next->prev = b->prev;
    g_vlive -= b->size;
    free(b);
}
static void* vorbis_realloc(void* p, size_t n) {
    if (!p) return vorbis_malloc(n);
    VBlk* b = (VBlk*)p - 1;
    if (n > VORBIS_MEM_CAP || g_vlive - b->size + n > VORBIS_MEM_CAP) return NULL;
    void* q = vorbis_malloc(n);
    if (!q) return NULL;
    memcpy(q, p, b->size < n ? b->size : n);
    vorbis_free(p);
    return q;
}
static void vorbis_release(void) { while (g_vblk) vorbis_free((void*)(g_vblk + 1)); }

#include <assert.h>
#if defined(_MSC_VER) || defined(__MINGW32__)
#include <malloc.h>
#endif
#if defined(__linux__) || defined(__linux)
#include <alloca.h>
#endif
#define extern static
#define malloc vorbis_malloc
#define realloc vorbis_realloc
#define free vorbis_free
#include "stb_vorbis.c"
#undef malloc
#undef realloc
#undef free
#undef extern

#define E_BAD 1
#define E_BIG 2
#define E_UNS 3

#define MAX_CHANNELS 8
#define MAX_RATE 768000
#define MAX_BYTES ((int64_t)1 << 30)   /* never hold more than 1 GiB of samples, whatever the caller allows */
#define CHUNK 4096                     /* frames decoded per step */

enum { F_UNKNOWN = 0, F_WAV = 1, F_MP3 = 2, F_FLAC = 3, F_OGG = 4 };

typedef struct {
    int64_t channels, rate, frames;
    uint8_t* data;   /* frames * channels * 2 bytes, 16-bit little-endian interleaved */
} Pcm;

static int32_t fail(HpCall* c, int64_t code, const char* msg) { hp_fail(c, code, msg, -1); return 1; }

static int sniff(const uint8_t* p, int64_t n) {
    if (n >= 12 && (memcmp(p, "RIFF", 4) == 0 || memcmp(p, "RF64", 4) == 0) && memcmp(p + 8, "WAVE", 4) == 0) return F_WAV;
    if (n >= 4 && memcmp(p, "fLaC", 4) == 0) return F_FLAC;
    if (n >= 4 && memcmp(p, "OggS", 4) == 0) return F_OGG;
    if (n >= 3 && memcmp(p, "ID3", 3) == 0) return F_MP3;
    if (n >= 2 && p[0] == 0xFF && (p[1] & 0xE0) == 0xE0) return F_MP3;
    return F_UNKNOWN;
}

int32_t hp_audio_sniff(HpCall* c, const uint8_t* p, int64_t n, int64_t* out) { (void)c; *out = sniff(p, n); return 0; }

/* the output buffer: grows by doubling, never past the frame cap or MAX_BYTES */
typedef struct { int16_t* buf; int64_t frames, cap, ch, limit; } Sink;

static int sink_room(Sink* s, int64_t want) {   /* room for `want` more frames; 0 on failure */
    int64_t need = s->frames + want;
    if (need <= s->cap) return 1;
    int64_t nc = s->cap ? s->cap : CHUNK;
    while (nc < need) nc *= 2;
    if (nc > s->limit + CHUNK) nc = s->limit + CHUNK;
    if (nc < need) return 0;
    int16_t* nb = (int16_t*)realloc(s->buf, (size_t)nc * (size_t)s->ch * 2);
    if (!nb) return 0;
    s->buf = nb; s->cap = nc;
    return 1;
}

static int32_t finish(HpCall* c, Sink* s, int64_t rate, void** out) {
    Pcm* p = (Pcm*)malloc(sizeof(Pcm));
    if (!p) { free(s->buf); return fail(c, E_BIG, "out of memory"); }
    p->channels = s->ch; p->rate = rate; p->frames = s->frames;
    p->data = (uint8_t*)s->buf;
    if (!p->data) { p->data = (uint8_t*)malloc(1); if (!p->data) { free(p); return fail(c, E_BIG, "out of memory"); } }
#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    for (int64_t i = 0; i < p->frames * p->channels; i++) { uint8_t t = p->data[2 * i]; p->data[2 * i] = p->data[2 * i + 1]; p->data[2 * i + 1] = t; }
#endif
    *out = p;
    return 0;
}

/* one decoder step: read up to n frames into dst, return the frames read (0 = the end or an error) */
typedef struct {
    int kind;
    ma_dr_wav* wav; ma_dr_flac* flac; ma_dr_mp3* mp3; stb_vorbis* ogg;
} Dec;

static int64_t step(Dec* d, int16_t* dst, int64_t n, int64_t ch) {
    switch (d->kind) {
    case F_WAV:  return (int64_t)ma_dr_wav_read_pcm_frames_s16(d->wav, (ma_uint64)n, dst);
    case F_FLAC: return (int64_t)ma_dr_flac_read_pcm_frames_s16(d->flac, (ma_uint64)n, dst);
    case F_MP3:  return (int64_t)ma_dr_mp3_read_pcm_frames_s16(d->mp3, (ma_uint64)n, dst);
    default:     return (int64_t)stb_vorbis_get_samples_short_interleaved(d->ogg, (int)ch, dst, (int)(n * ch));
    }
}

static void dec_close(Dec* d) {
    if (d->wav) { ma_dr_wav_uninit(d->wav); free(d->wav); }
    if (d->flac) ma_dr_flac_close(d->flac);
    if (d->mp3) { ma_dr_mp3_uninit(d->mp3); free(d->mp3); }
    if (d->ogg) stb_vorbis_close(d->ogg);
    vorbis_release();
    memset(d, 0, sizeof *d);
}

static int ogg_not_vorbis(const uint8_t* p, int64_t n, const char** what) {
    int64_t lim = n < 128 ? n : 128;
    for (int64_t i = 0; i + 8 <= lim; i++) {
        if (memcmp(p + i, "OpusHead", 8) == 0) { *what = "Ogg Opus is not supported (only Ogg Vorbis)"; return 1; }
    }
    for (int64_t i = 0; i + 5 <= lim; i++) {
        if (memcmp(p + i, "\x7f" "FLAC", 5) == 0) { *what = "FLAC in Ogg is not supported (only Ogg Vorbis)"; return 1; }
    }
    return 0;
}

/* a WAV whose data chunk says it is longer than the bytes that follow it was cut short (dr_wav would quietly stop at the end of the bytes).
   A size of 0xFFFFFFFF is "unknown" (streamed files, RF64), and a file with no data chunk is left for dr_wav to refuse. */
static int wav_cut_short(const uint8_t* p, int64_t n) {
    int64_t off = 12;
    while (off + 8 <= n) {
        uint32_t sz = (uint32_t)p[off + 4] | ((uint32_t)p[off + 5] << 8) | ((uint32_t)p[off + 6] << 16) | ((uint32_t)p[off + 7] << 24);
        if (memcmp(p + off, "data", 4) == 0) return sz != 0xFFFFFFFFu && (int64_t)sz > n - (off + 8);
        off += 8 + (int64_t)sz + (int64_t)(sz & 1);
    }
    return 0;
}

/* Vorbis has its own order of channels (left, centre, right, ...); WAV, FLAC and MP3 use left, right, centre, low frequency, back, side.
   Puts decoded Vorbis frames into that order. Row ch: for each place in the result, the Vorbis channel that goes there. */
static void vorbis_to_wav_order(int16_t* s, int64_t frames, int64_t ch) {
    static const uint8_t from[MAX_CHANNELS + 1][MAX_CHANNELS] = {
        [3] = {0, 2, 1}, [5] = {0, 2, 1, 3, 4}, [6] = {0, 2, 1, 5, 3, 4}, [7] = {0, 2, 1, 6, 5, 3, 4}, [8] = {0, 2, 1, 7, 5, 6, 3, 4}};
    if (ch != 3 && (ch < 5 || ch > MAX_CHANNELS)) return;   /* 1, 2 and 4 channels are in the same order */
    for (int64_t f = 0; f < frames; f++, s += ch) {
        int16_t v[MAX_CHANNELS];
        memcpy(v, s, (size_t)ch * sizeof *s);
        for (int64_t k = 0; k < ch; k++) s[k] = v[from[ch][k]];
    }
}

int32_t hp_audio_decode(HpCall* c, const uint8_t* p, int64_t n, int64_t max_frames, void** out) {
    Dec d; memset(&d, 0, sizeof d);
    Sink s; memset(&s, 0, sizeof s);
    int64_t ch = 0, rate = 0, declared = -1;
    if (n < 4) return fail(c, E_BAD, "the data is too short to be an audio file");
    d.kind = sniff(p, n);
    if (d.kind == F_UNKNOWN) return fail(c, E_UNS, "not a WAV, MP3, FLAC or Ogg Vorbis file");
    if (max_frames < 1) return fail(c, E_BIG, "the frame limit is below 1");

    switch (d.kind) {
    case F_WAV:
        if (wav_cut_short(p, n)) return fail(c, E_BAD, "the WAV data is cut short: the file ends before its data chunk does");
        d.wav = (ma_dr_wav*)calloc(1, sizeof(ma_dr_wav));
        if (!d.wav) return fail(c, E_BIG, "out of memory");
        if (!ma_dr_wav_init_memory(d.wav, p, (size_t)n, NULL)) { free(d.wav); d.wav = NULL; return fail(c, E_BAD, "not a readable WAV file"); }
        ch = d.wav->channels; rate = d.wav->sampleRate; declared = (int64_t)d.wav->totalPCMFrameCount;
        break;
    case F_FLAC:
        d.flac = ma_dr_flac_open_memory(p, (size_t)n, NULL);
        if (!d.flac) return fail(c, E_BAD, "not a readable FLAC file");
        ch = d.flac->channels; rate = d.flac->sampleRate; declared = (int64_t)d.flac->totalPCMFrameCount;
        break;
    case F_MP3:
        d.mp3 = (ma_dr_mp3*)calloc(1, sizeof(ma_dr_mp3));
        if (!d.mp3) return fail(c, E_BIG, "out of memory");
        if (!ma_dr_mp3_init_memory(d.mp3, p, (size_t)n, NULL)) { free(d.mp3); d.mp3 = NULL; return fail(c, E_BAD, "not a readable MP3 file"); }
        ch = d.mp3->channels; rate = d.mp3->sampleRate;
        break;
    default: {
        const char* what = "";
        if (ogg_not_vorbis(p, n, &what)) return fail(c, E_UNS, what);
        if (n > INT_MAX) return fail(c, E_BIG, "the data is larger than 2 GiB");
        int err = 0;
        d.ogg = stb_vorbis_open_memory(p, (int)n, &err, NULL);
        if (!d.ogg) {
            vorbis_release();
            if (err == VORBIS_outofmem) return fail(c, E_BIG, "out of memory");
            if (err == VORBIS_feature_not_supported || err == VORBIS_too_many_channels) return fail(c, E_UNS, "this Vorbis stream uses a feature that is not supported");
            return fail(c, E_BAD, "not a readable Ogg Vorbis file");
        }
        stb_vorbis_info vi = stb_vorbis_get_info(d.ogg);
        ch = vi.channels; rate = vi.sample_rate;
        break;
    }
    }
    if (ch < 1 || rate < 1) { dec_close(&d); return fail(c, E_BAD, "the file has no channels or no sample rate"); }
    if (ch > MAX_CHANNELS) { dec_close(&d); return fail(c, E_UNS, "more than 8 channels is not supported"); }
    if (rate > MAX_RATE) { dec_close(&d); return fail(c, E_UNS, "a sample rate above 768000 Hz is not supported"); }
    if (declared > max_frames) { dec_close(&d); return fail(c, E_BIG, "the file holds more frames than the limit"); }

    s.ch = ch;
    s.limit = max_frames;
    if (s.limit > MAX_BYTES / (ch * 2)) s.limit = MAX_BYTES / (ch * 2);
    if (declared > 0 && declared <= s.limit && !sink_room(&s, declared)) { dec_close(&d); return fail(c, E_BIG, "out of memory"); }
    for (;;) {
        int64_t want = CHUNK;
        if (s.frames + want > s.limit + 1) want = s.limit + 1 - s.frames;   /* one frame past the limit proves there is more */
        if (want < 1) want = 1;
        if (!sink_room(&s, want)) { free(s.buf); dec_close(&d); return fail(c, E_BIG, "out of memory"); }
        int64_t got = step(&d, s.buf + s.frames * ch, want, ch);
        if (got <= 0) break;
        s.frames += got;
        if (s.frames > s.limit) { free(s.buf); dec_close(&d); return fail(c, E_BIG, "the file holds more frames than the limit"); }
    }
    int ogg_err = d.ogg ? stb_vorbis_get_error(d.ogg) : 0;
    int kind = d.kind;
    dec_close(&d);
    if (declared > 0 && s.frames < declared) { free(s.buf); return fail(c, E_BAD, "the data ends before the frames its header promises"); }
    if (s.frames == 0 && !(declared == 0 && kind == F_WAV)) { free(s.buf); return fail(c, E_BAD, "the file holds no audio"); }
    if (ogg_err == VORBIS_outofmem) { free(s.buf); return fail(c, E_BIG, "out of memory"); }
    if (kind == F_OGG) vorbis_to_wav_order(s.buf, s.frames, ch);
    return finish(c, &s, rate, out);
}

int32_t hp_audio_pcm_channels(HpCall* c, void* h, int64_t* out) { (void)c; *out = ((Pcm*)h)->channels; return 0; }
int32_t hp_audio_pcm_rate(HpCall* c, void* h, int64_t* out) { (void)c; *out = ((Pcm*)h)->rate; return 0; }
int32_t hp_audio_pcm_frames(HpCall* c, void* h, int64_t* out) { (void)c; *out = ((Pcm*)h)->frames; return 0; }
int32_t hp_audio_pcm_samples(HpCall* c, void* h) { Pcm* p = (Pcm*)h; hp_bytes(c, p->data, p->frames * p->channels * 2); return 0; }
void hp_audio_Pcm_close(void* h) { Pcm* p = (Pcm*)h; if (p) { free(p->data); free(p); } }

/* ---- helpers on a block of samples: 16-bit little-endian interleaved ---- */

static int16_t rd(const uint8_t* p, int64_t i) { return (int16_t)(uint16_t)(p[2 * i] | (p[2 * i + 1] << 8)); }
static void wr(uint8_t* p, int64_t i, int v) {
    if (v > 32767) v = 32767;
    if (v < -32768) v = -32768;
    p[2 * i] = (uint8_t)(v & 0xFF); p[2 * i + 1] = (uint8_t)((v >> 8) & 0xFF);
}
static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static int32_t check_shape(HpCall* c, int64_t ch, int64_t n) {
    if (ch < 1 || ch > MAX_CHANNELS) return fail(c, E_BAD, "channels must be 1 to 8");
    if (n % (2 * ch) != 0) return fail(c, E_BAD, "the samples are not a whole number of frames");
    return 0;
}

int32_t hp_audio_encode_wav(HpCall* c, int64_t ch, int64_t rate, const uint8_t* p, int64_t n) {
    if (check_shape(c, ch, n)) return 1;
    if (rate < 1 || rate > MAX_RATE) return fail(c, E_BAD, "the sample rate must be 1 to 768000");
    if (n > (int64_t)0xFFFFFFFF - 36) return fail(c, E_BIG, "too much audio for one WAV file");
    uint8_t* o = (uint8_t*)malloc((size_t)n + 44);
    if (!o) return fail(c, E_BIG, "out of memory");
    memcpy(o, "RIFF", 4); put32(o + 4, (uint32_t)(n + 36)); memcpy(o + 8, "WAVEfmt ", 8);
    put32(o + 16, 16); o[20] = 1; o[21] = 0; o[22] = (uint8_t)ch; o[23] = 0;
    put32(o + 24, (uint32_t)rate); put32(o + 28, (uint32_t)(rate * ch * 2)); o[32] = (uint8_t)(ch * 2); o[33] = 0; o[34] = 16; o[35] = 0;
    memcpy(o + 36, "data", 4); put32(o + 40, (uint32_t)n);
    if (n) memcpy(o + 44, p, (size_t)n);
    hp_bytes(c, o, n + 44);
    free(o);
    return 0;
}

int32_t hp_audio_to_mono(HpCall* c, int64_t ch, const uint8_t* p, int64_t n) {
    if (check_shape(c, ch, n)) return 1;
    int64_t frames = n / (2 * ch);
    uint8_t* o = (uint8_t*)malloc((size_t)(frames * 2) + 1);
    if (!o) return fail(c, E_BIG, "out of memory");
    for (int64_t f = 0; f < frames; f++) {
        int64_t sum = 0;
        for (int64_t k = 0; k < ch; k++) sum += rd(p, f * ch + k);
        int64_t half = ch / 2;
        int64_t v = (sum >= 0 ? sum + half : sum - half) / ch;   /* the average, halves away from zero */
        wr(o, f, (int)v);
    }
    hp_bytes(c, o, frames * 2);
    free(o);
    return 0;
}

int32_t hp_audio_gain(HpCall* c, const uint8_t* p, int64_t n, double factor) {
    if (n % 2 != 0) return fail(c, E_BAD, "the samples are not whole 16-bit values");
    if (!(factor >= -1000000.0 && factor <= 1000000.0)) return fail(c, E_BAD, "the gain factor is out of range");
    uint8_t* o = (uint8_t*)malloc((size_t)n + 1);
    if (!o) return fail(c, E_BIG, "out of memory");
    for (int64_t i = 0; i < n / 2; i++) {
        double v = (double)rd(p, i) * factor;
        v = v >= 0 ? floor(v + 0.5) : -floor(-v + 0.5);
        if (v > 32767.0) v = 32767.0;
        if (v < -32768.0) v = -32768.0;
        wr(o, i, (int)v);
    }
    hp_bytes(c, o, n);
    free(o);
    return 0;
}

int32_t hp_audio_resample(HpCall* c, int64_t ch, int64_t rin, int64_t rout, const uint8_t* p, int64_t n) {
    if (check_shape(c, ch, n)) return 1;
    if (rin < 1 || rin > MAX_RATE || rout < 1 || rout > MAX_RATE) return fail(c, E_BAD, "the sample rates must be 1 to 768000");
    int64_t frames = n / (2 * ch);
    if (frames == 0) { hp_bytes(c, p, 0); return 0; }
    /* frames <= 2^29 (MAX_BYTES), rates <= 768000 < 2^20, so frames * rout fits in 64 bits */
    int64_t of = (frames * rout + rin / 2) / rin;
    if (of < 1) of = 1;
    if (of > MAX_BYTES / (ch * 2)) return fail(c, E_BIG, "the resampled audio would be too large");
    uint8_t* o = (uint8_t*)malloc((size_t)(of * ch * 2) + 1);
    if (!o) return fail(c, E_BIG, "out of memory");
    for (int64_t i = 0; i < of; i++) {
        int64_t num = i * rin;               /* position in input frames = num / rout */
        int64_t i0 = num / rout;
        double fr = (double)(num % rout) / (double)rout;
        if (i0 >= frames) { i0 = frames - 1; fr = 0.0; }
        int64_t i1 = i0 + 1 < frames ? i0 + 1 : i0;
        for (int64_t k = 0; k < ch; k++) {
            double a = rd(p, i0 * ch + k), b = rd(p, i1 * ch + k);
            double v = a + (b - a) * fr;
            v = v >= 0 ? floor(v + 0.5) : -floor(-v + 0.5);
            wr(o, i * ch + k, (int)v);
        }
    }
    hp_bytes(c, o, of * ch * 2);
    free(o);
    return 0;
}

int32_t hp_audio_zeros(HpCall* c, int64_t n) {
    if (n < 0 || n > MAX_BYTES) return fail(c, E_BIG, "too many zero bytes");
    uint8_t* o = (uint8_t*)calloc((size_t)n + 1, 1);
    if (!o) return fail(c, E_BIG, "out of memory");
    hp_bytes(c, o, n);
    free(o);
    return 0;
}
