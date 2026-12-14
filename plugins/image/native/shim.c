/* shim.c: the C half of the image plugin. Only hua_plugin.h, the C library and the two vendored single-file libraries
   (../vendor/stb_image.h 2.29 and ../vendor/stb_image_write.h 1.16, both public domain); every function a native rule needs is
   hp_image_<rule>, the prototypes come from image.gen.h (force-included by the driver). Everything else here is static.

   Pixels are always RGBA8: 4 bytes per pixel (red, green, blue, alpha, straight alpha, 0 to 255), rows from the top, left to right,
   no padding, so an image of w x h pixels is exactly w*h*4 bytes. Every function is pure: it reads the Bytes it was lent and gives
   back a new buffer (the runtime copies it), it keeps no state between calls.

   What this file adds to stb:
   - only PNG, JPEG, BMP and GIF are compiled in (no TGA, PSD, HDR, PIC, PNM), no file access, no thread locals, no SIMD (so the
     result of a decode is the same on every CPU), no assert (a failed check is an error code, never an abort);
   - the format is sniffed first (a prefix of a signature is "truncated", not "unknown"), the size is read from the header and checked
     against the caller's limits BEFORE any pixel buffer is made, so a small file that claims a huge image is TooBig and costs nothing;
   - the error codes are 1 BadData, 2 TooBig, 3 Unsupported, 4 Invalid (a bad argument); stb's own message is kept as the text;
   - width and height are at most 65535 and the pixels at most 67108864 (256 MB) whatever the caller asks for. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "hua_plugin.h"

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_ASSERT(x) ((void)0)
#define STBI_MAX_DIMENSIONS (1 << 30)
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STBI_WRITE_NO_STDIO
#define STBIW_ASSERT(x) ((void)0)
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#define E_BAD 1
#define E_BIG 2
#define E_UNSUP 3
#define E_ARG 4

#define HARD_SIDE 65535
#define HARD_PIXELS 67108864LL

static int32_t fail(HpCall* c, int32_t code, const char* msg) {
    hp_fail(c, code, msg, -1);
    return code;
}

/* stb's short message to one of our codes (stb is built with its default short messages: "too large", "no IDAT", "bad zlib header") */
static int32_t classify(const char* why) {
    if (!why) return E_BAD;
    if (strstr(why, "too large") || strstr(why, "Very large") || strstr(why, "outofmem")) return E_BIG;
    if (strstr(why, "only 8-bit") || strstr(why, "1/2/4/8/16-bit only") || strstr(why, "bits_per_channel") || strstr(why, "BMP JPEG/PNG") ||
        strstr(why, "BMP RLE") || strstr(why, "unknown BMP") || strstr(why, "no header height") || strstr(why, "can't merge dc and ac")) return E_UNSUP;
    return E_BAD;
}

static uint32_t be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint32_t le32(const uint8_t* p) { return ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0]; }

/* 1 PNG, 2 JPEG, 3 BMP, 4 GIF; 0 not a known format; -1 the start of a known signature that ends too soon (n >= 1) */
static int sig_match(const uint8_t* b, int64_t n, int kind, int64_t* need) {
    static const uint8_t png[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    int64_t i, len = kind == 1 ? 8 : kind == 2 ? 2 : kind == 3 ? 2 : 6;
    *need = len;
    for (i = 0; i < n && i < len; i++) {
        uint8_t v = b[i];
        int ok;
        if (kind == 1) ok = v == png[i];
        else if (kind == 2) ok = v == (i == 0 ? 0xFF : 0xD8);
        else if (kind == 3) ok = v == (i == 0 ? 'B' : 'M');
        else ok = i < 4 ? v == "GIF8"[i] : i == 4 ? (v == '7' || v == '9') : v == 'a';
        if (!ok) return 0;
    }
    return 1;
}

static int sniff(const uint8_t* b, int64_t n) {
    int kind;
    for (kind = 1; kind <= 4; kind++) {
        int64_t need;
        if (sig_match(b, n, kind, &need)) return n >= need ? kind : -1;
    }
    return 0;
}

/* the checks every function shares: sizes in range and the buffer exactly w*h*4 bytes */
static int32_t check_img(HpCall* c, int64_t w, int64_t h, int64_t n) {
    if (w < 1 || h < 1) return fail(c, E_ARG, "the width and the height must be at least 1");
    if (w > HARD_SIDE || h > HARD_SIDE || w * h > HARD_PIXELS) return fail(c, E_BIG, "the image is larger than 65535 on a side or 67108864 pixels");
    if (n != w * h * 4) return fail(c, E_ARG, "the pixel bytes are not width * height * 4 long");
    return 0;
}

/* ---- decode ---- */

/* what the header says, with the sniffed format: [width, height, format]. stb's own info call answers "unknown image type" for every header
   it cannot take, so the two cases that need a better answer are read here first: an RLE or embedded-image BMP is Unsupported, and a PNG whose
   header claims more than 65535 on a side or 67108864 pixels (stb refuses those above its own limit, 268 million) is TooBig. */
static int32_t read_header(HpCall* c, const uint8_t* b, int64_t n, int* w, int* h, int* kind) {
    int comp = 0;
    if (n == 0) return fail(c, E_BAD, "the data is empty");
    *kind = sniff(b, n);
    if (*kind < 0) return fail(c, E_BAD, "the data ends inside the start of an image");
    if (*kind == 0) return fail(c, E_UNSUP, "not a PNG, JPEG, BMP or GIF image");
    if (n > 2147483647LL) return fail(c, E_BIG, "the data is larger than 2 GB");
    if (*kind == 3 && n >= 34 && le32(b + 14) >= 40) {
        uint32_t comp_id = le32(b + 30);
        if (comp_id == 1 || comp_id == 2 || comp_id == 4 || comp_id == 5) return fail(c, E_UNSUP, "BMP type not supported: run-length or embedded image compression");
    }
    if (*kind == 1 && n >= 24 && memcmp(b + 12, "IHDR", 4) == 0) {
        uint32_t pw = be32(b + 16), ph = be32(b + 20);
        if (pw > HARD_SIDE || ph > HARD_SIDE || ((uint64_t)pw * ph) > (uint64_t)HARD_PIXELS) return fail(c, E_BIG, "the image is larger than 65535 on a side or 67108864 pixels");
    }
    stbi__g_failure_reason = NULL;
    if (!stbi_info_from_memory(b, (int)n, w, h, &comp)) {
        const char* why = stbi_failure_reason();
        if (!why || strstr(why, "unknown image type")) return fail(c, E_BAD, "the header of the image is not valid");
        return fail(c, classify(why), why);
    }
    if (*kind == 3 && *h < 0 && *h > -2147483647) *h = -*h;   /* a BMP stored from the top down has a negative height */
    if (*w < 1 || *h < 1) return fail(c, E_BAD, "the image has no pixels");
    return 0;
}

int32_t hp_image_info(HpCall* c, const uint8_t* b, int64_t n) {
    int w = 0, h = 0, kind = 0;
    int32_t r = read_header(c, b, n, &w, &h, &kind);
    if (r) return r;
    hp_push_int(c, w);
    hp_push_int(c, h);
    hp_push_int(c, kind);
    return 0;
}

int32_t hp_image_decode(HpCall* c, const uint8_t* b, int64_t n, int64_t max_w, int64_t max_h, int64_t max_px) {
    int w = 0, h = 0, kind = 0, comp = 0, hw, hh;
    int32_t r = read_header(c, b, n, &w, &h, &kind);
    unsigned char* px;
    if (r) return r;
    hw = w; hh = h;
    if (max_w < 1 || max_h < 1 || max_px < 1) return fail(c, E_ARG, "the limits must be at least 1");
    if (w > max_w || h > max_h || (int64_t)w * (int64_t)h > max_px) return fail(c, E_BIG, "the image is larger than the limits");
    if (w > HARD_SIDE || h > HARD_SIDE || (int64_t)w * (int64_t)h > HARD_PIXELS) return fail(c, E_BIG, "the image is larger than 65535 on a side or 67108864 pixels");
    stbi__g_failure_reason = NULL;   /* some stb paths fail without a reason: do not report an old one */
    px = stbi_load_from_memory(b, (int)n, &w, &h, &comp, 4);
    if (!px) return fail(c, classify(stbi_failure_reason()), stbi_failure_reason() ? stbi_failure_reason() : "the image data is corrupt");
    if (w != hw || h != hh) { stbi_image_free(px); return fail(c, E_BAD, "the image size differs from its header"); }
    hp_bytes(c, px, (int64_t)w * (int64_t)h * 4);
    stbi_image_free(px);
    return 0;
}

/* ---- encode ---- */

typedef struct { uint8_t* p; size_t n, cap; int bad; } Out;

static void out_write(void* ctx, void* data, int len) {
    Out* o = (Out*)ctx;
    if (o->bad || len <= 0) return;
    if (o->n + (size_t)len > o->cap) {
        size_t nc = o->cap ? o->cap : 4096;
        uint8_t* np;
        while (nc < o->n + (size_t)len) nc *= 2;
        np = (uint8_t*)realloc(o->p, nc);
        if (!np) { o->bad = 1; return; }
        o->p = np; o->cap = nc;
    }
    memcpy(o->p + o->n, data, (size_t)len);
    o->n += (size_t)len;
}

static int32_t give(HpCall* c, Out* o, int ok) {
    if (!ok || o->bad || !o->p) { free(o->p); return fail(c, E_BIG, "out of memory while encoding"); }
    hp_bytes(c, o->p, (int64_t)o->n);
    free(o->p);
    return 0;
}

int32_t hp_image_encode_png(HpCall* c, int64_t w, int64_t h, const uint8_t* px, int64_t n) {
    Out o = {0, 0, 0, 0};
    int32_t r = check_img(c, w, h, n);
    int ok;
    if (r) return r;
    stbi_write_png_compression_level = 8;
    ok = stbi_write_png_to_func(out_write, &o, (int)w, (int)h, 4, px, (int)(w * 4));
    return give(c, &o, ok);
}

int32_t hp_image_encode_jpeg(HpCall* c, int64_t w, int64_t h, const uint8_t* px, int64_t n, int64_t quality) {
    Out o = {0, 0, 0, 0};
    int32_t r = check_img(c, w, h, n);
    uint8_t* rgb;
    int64_t i, total;
    int ok;
    if (r) return r;
    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;
    /* JPEG has no alpha: flatten over white (a fully transparent pixel is white), straight alpha */
    total = w * h;
    rgb = (uint8_t*)malloc((size_t)total * 3);
    if (!rgb) return fail(c, E_BIG, "out of memory while encoding");
    for (i = 0; i < total; i++) {
        int a = px[i * 4 + 3], k;
        for (k = 0; k < 3; k++) rgb[i * 3 + k] = (uint8_t)((px[i * 4 + k] * a + 255 * (255 - a) + 127) / 255);
    }
    ok = stbi_write_jpg_to_func(out_write, &o, (int)w, (int)h, 3, rgb, (int)quality);
    free(rgb);
    return give(c, &o, ok);
}

/* ---- pixel work ---- */

int32_t hp_image_fill(HpCall* c, int64_t w, int64_t h, int64_t r, int64_t g, int64_t b, int64_t a) {
    uint8_t* out;
    int64_t i, total;
    if (w < 1 || h < 1) return fail(c, E_ARG, "the width and the height must be at least 1");
    if (w > HARD_SIDE || h > HARD_SIDE || w * h > HARD_PIXELS) return fail(c, E_BIG, "the image is larger than 65535 on a side or 67108864 pixels");
    if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255 || a < 0 || a > 255) return fail(c, E_ARG, "a colour part must be 0 to 255");
    total = w * h;
    out = (uint8_t*)malloc((size_t)total * 4);
    if (!out) return fail(c, E_BIG, "out of memory");
    for (i = 0; i < total; i++) { out[i * 4] = (uint8_t)r; out[i * 4 + 1] = (uint8_t)g; out[i * 4 + 2] = (uint8_t)b; out[i * 4 + 3] = (uint8_t)a; }
    hp_bytes(c, out, total * 4);
    free(out);
    return 0;
}

int32_t hp_image_crop(HpCall* c, const uint8_t* px, int64_t n, int64_t w, int64_t h, int64_t x, int64_t y, int64_t cw, int64_t ch) {
    uint8_t* out;
    int64_t row;
    int32_t r = check_img(c, w, h, n);
    if (r) return r;
    if (cw < 1 || ch < 1) return fail(c, E_ARG, "the crop must be at least 1 by 1");
    if (x < 0 || y < 0 || x > w || y > h || cw > w - x || ch > h - y) return fail(c, E_ARG, "the crop is not inside the image");
    out = (uint8_t*)malloc((size_t)(cw * ch * 4));
    if (!out) return fail(c, E_BIG, "out of memory");
    for (row = 0; row < ch; row++) memcpy(out + row * cw * 4, px + ((y + row) * w + x) * 4, (size_t)(cw * 4));
    hp_bytes(c, out, cw * ch * 4);
    free(out);
    return 0;
}

/* vertical 0: left to right; 1: top to bottom */
int32_t hp_image_flip(HpCall* c, const uint8_t* px, int64_t n, int64_t w, int64_t h, int64_t vertical) {
    uint8_t* out;
    int64_t x, y;
    int32_t r = check_img(c, w, h, n);
    if (r) return r;
    out = (uint8_t*)malloc((size_t)n);
    if (!out) return fail(c, E_BIG, "out of memory");
    if (vertical) {
        for (y = 0; y < h; y++) memcpy(out + y * w * 4, px + (h - 1 - y) * w * 4, (size_t)(w * 4));
    } else {
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) memcpy(out + (y * w + x) * 4, px + (y * w + (w - 1 - x)) * 4, 4);
    }
    hp_bytes(c, out, n);
    free(out);
    return 0;
}

/* grey = (299 r + 587 g + 114 b) / 1000, rounded; r = g = b = grey, alpha unchanged (a grey pixel stays the same grey) */
int32_t hp_image_gray(HpCall* c, const uint8_t* px, int64_t n, int64_t w, int64_t h) {
    uint8_t* out;
    int64_t i, total;
    int32_t r = check_img(c, w, h, n);
    if (r) return r;
    out = (uint8_t*)malloc((size_t)n);
    if (!out) return fail(c, E_BIG, "out of memory");
    total = w * h;
    for (i = 0; i < total; i++) {
        int g = (299 * px[i * 4] + 587 * px[i * 4 + 1] + 114 * px[i * 4 + 2] + 500) / 1000;
        out[i * 4] = out[i * 4 + 1] = out[i * 4 + 2] = (uint8_t)g;
        out[i * 4 + 3] = px[i * 4 + 3];
    }
    hp_bytes(c, out, n);
    free(out);
    return 0;
}

/* Colours are averaged weighted by alpha (so a transparent pixel adds no colour); all arithmetic is in integers, so the result is
   the same on every machine. A solid colour stays exactly that colour. */
typedef struct { int64_t a, r, g, b; } Acc;

static void acc_add(Acc* s, const uint8_t* p, int64_t wt) {
    int64_t a = p[3] * wt;
    s->a += a;
    s->r += a * p[0];
    s->g += a * p[1];
    s->b += a * p[2];
}

/* total weight `den` (the sum of all weights added); writes the pixel */
static void acc_put(const Acc* s, int64_t den, uint8_t* o) {
    if (s->a <= 0) { o[0] = o[1] = o[2] = o[3] = 0; return; }
    o[0] = (uint8_t)((2 * s->r + s->a) / (2 * s->a));
    o[1] = (uint8_t)((2 * s->g + s->a) / (2 * s->a));
    o[2] = (uint8_t)((2 * s->b + s->a) / (2 * s->a));
    o[3] = (uint8_t)((2 * s->a + den) / (2 * den));   /* s->a is alpha * weight, so the mean alpha is s->a / den */
}

/* mode 0 box (every destination pixel is the exact area average of the source pixels it covers), 1 bilinear (centres aligned, the
   four nearest source pixels; fine for enlarging, aliases when shrinking by more than 2) */
int32_t hp_image_resize(HpCall* c, const uint8_t* px, int64_t n, int64_t w, int64_t h, int64_t nw, int64_t nh, int64_t mode) {
    uint8_t* out;
    int64_t ox, oy;
    int32_t r = check_img(c, w, h, n);
    if (r) return r;
    if (nw < 1 || nh < 1) return fail(c, E_ARG, "the new width and height must be at least 1");
    if (nw > HARD_SIDE || nh > HARD_SIDE || nw * nh > HARD_PIXELS) return fail(c, E_BIG, "the new size is larger than 65535 on a side or 67108864 pixels");
    if (mode != 0 && mode != 1) return fail(c, E_ARG, "unknown filter");
    out = (uint8_t*)malloc((size_t)(nw * nh * 4));
    if (!out) return fail(c, E_BIG, "out of memory");
    for (oy = 0; oy < nh; oy++) {
        for (ox = 0; ox < nw; ox++) {
            Acc s = {0, 0, 0, 0};
            int64_t den;
            if (mode == 0) {
                /* the source span of this pixel is [ox*w, (ox+1)*w) in units of 1/nw of a source pixel (same for y) */
                int64_t x0 = ox * w, x1 = (ox + 1) * w, y0 = oy * h, y1 = (oy + 1) * h;
                int64_t sx, sy, sx0 = x0 / nw, sx1 = (x1 + nw - 1) / nw, sy0 = y0 / nh, sy1 = (y1 + nh - 1) / nh;
                den = w * h;
                for (sy = sy0; sy < sy1; sy++) {
                    int64_t ya = sy * nh > y0 ? sy * nh : y0, yb = (sy + 1) * nh < y1 ? (sy + 1) * nh : y1, wy = yb - ya;
                    for (sx = sx0; sx < sx1; sx++) {
                        int64_t xa = sx * nw > x0 ? sx * nw : x0, xb = (sx + 1) * nw < x1 ? (sx + 1) * nw : x1, wx = xb - xa;
                        acc_add(&s, px + (sy * w + sx) * 4, wx * wy);
                    }
                }
                /* den is in units of 1/(nw*nh): the weights of one pixel add up to w*h */
            } else {
                int64_t px_num = (2 * ox + 1) * w - nw, py_num = (2 * oy + 1) * h - nh;
                int64_t dx = 2 * nw, dy = 2 * nh, ix0, iy0, ix1, iy1, fx, fy;
                if (px_num < 0) px_num = 0;
                if (py_num < 0) py_num = 0;
                ix0 = px_num / dx; fx = px_num - ix0 * dx;
                iy0 = py_num / dy; fy = py_num - iy0 * dy;
                if (ix0 >= w - 1) { ix0 = w - 1; ix1 = w - 1; } else ix1 = ix0 + 1;
                if (iy0 >= h - 1) { iy0 = h - 1; iy1 = h - 1; } else iy1 = iy0 + 1;
                acc_add(&s, px + (iy0 * w + ix0) * 4, (dx - fx) * (dy - fy));
                acc_add(&s, px + (iy0 * w + ix1) * 4, fx * (dy - fy));
                acc_add(&s, px + (iy1 * w + ix0) * 4, (dx - fx) * fy);
                acc_add(&s, px + (iy1 * w + ix1) * 4, fx * fy);
                den = dx * dy;
            }
            acc_put(&s, den, out + (oy * nw + ox) * 4);
        }
    }
    hp_bytes(c, out, nw * nh * 4);
    free(out);
    return 0;
}
