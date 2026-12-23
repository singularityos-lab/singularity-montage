#define _GNU_SOURCE

#include "pixels.h"
#include "master_pack.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TABLE_SIZE 4096
#define REFERENCE_WHITE 203.0

static float encode_table[TABLE_SIZE + 1];
static float decode8[256];
static float decode16[65536];
static float pq16[65536];
static float hlg16[65536];
static pthread_once_t tables_once = PTHREAD_ONCE_INIT;
static pthread_once_t pq_once = PTHREAD_ONCE_INIT;
static pthread_once_t hlg_once = PTHREAD_ONCE_INIT;

static inline float limit (float value, float low, float high) {
    return value > high ? high : (value < low ? low : value);
}

static inline double limit_real (double value, double low, double high) {
    return value > high ? high : (value < low ? low : value);
}

static inline float least (float a, float b) { return a < b ? a : b; }

static inline float most (float a, float b) { return a > b ? a : b; }

static float srgb_to_linear (float value) {
    float size = fabsf (value);
    float result = size <= 0.04045f ? size / 12.92f : (float) pow ((size + 0.055) / 1.055, 2.4);
    return value < 0 ? -result : result;
}

static float linear_to_srgb (float value) {
    float size = fabsf (value);
    float result = size <= 0.0031308f ? size * 12.92f : (float) (1.055 * pow (size, 1.0 / 2.4) - 0.055);
    return value < 0 ? -result : result;
}

static void fill_tables (void) {
    for (int i = 0; i <= TABLE_SIZE; i++) encode_table[i] = linear_to_srgb ((float) i / TABLE_SIZE);
    for (int i = 0; i < 256; i++) decode8[i] = srgb_to_linear (i / 255.0f);
    for (int i = 0; i < 65536; i++) decode16[i] = srgb_to_linear (i / 65535.0f);
}

static void ready (void) { pthread_once (&tables_once, fill_tables); }

static double pq_to_nits (double value) {
    const double m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    double p = pow (limit_real (value, 0, 1), 1 / m2);
    return 10000 * pow (fmax (p - c1, 0) / (c2 - c3 * p), 1 / m1);
}

static double nits_to_pq (double nits) {
    const double m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    double y = pow (limit_real (nits / 10000, 0, 1), m1);
    return pow ((c1 + c2 * y) / (1 + c3 * y), m2);
}

static double hlg_to_scene (double value) {
    const double a = 0.17883277, b = 0.28466892, c = 0.55991073;
    value = limit_real (value, 0, 1);
    return value <= 0.5 ? value * value / 3 : (exp ((value - c) / a) + b) / 12;
}

static double scene_to_hlg (double value) {
    const double a = 0.17883277, b = 0.28466892, c = 0.55991073;
    value = limit_real (value, 0, 1);
    return value <= 1.0 / 12 ? sqrt (3 * value) : a * log (12 * value - b) + c;
}

static void fill_pq (void) {
    for (int i = 0; i < 65536; i++) pq16[i] = (float) (pq_to_nits (i / 65535.0) / REFERENCE_WHITE);
}

static void fill_hlg (void) {
    for (int i = 0; i < 65536; i++) hlg16[i] = (float) (hlg_to_scene (i / 65535.0) * 1000.0 / REFERENCE_WHITE);
}

static inline float encode (float value) {
    if (value <= 0) return value < 0 ? -linear_to_srgb (-value) : 0;
    if (value >= 1) return linear_to_srgb (value);
    float x = value * TABLE_SIZE;
    int i = (int) x;
    float f = x - i;
    return encode_table[i] * (1 - f) + encode_table[i + 1] * f;
}

double montage_encode (double value) {
    ready ();
    return encode ((float) value);
}

double montage_decode (double value) { return srgb_to_linear ((float) value); }

const float *montage_table8 (void) {
    ready ();
    return decode8;
}

/* Work spread over the processors, in runs of at least a given length. */

typedef void (*range_work) (const void *job, int start, int end);

typedef struct {
    range_work work;
    const void *job;
    int start;
    int end;
} range_part;

static void *run_part (void *data) {
    range_part *part = data;
    if (part->start < part->end) part->work (part->job, part->start, part->end);
    return NULL;
}

static int thread_count (void) {
    static int known;
    int count = __atomic_load_n (&known, __ATOMIC_RELAXED);
    if (count <= 0) {
        const char *forced = getenv ("SINGULARITY_IMAGING_THREADS");
        count = forced != NULL ? atoi (forced) : (int) sysconf (_SC_NPROCESSORS_ONLN);
        count = count < 1 ? 1 : (count > 64 ? 64 : count);
        __atomic_store_n (&known, count, __ATOMIC_RELAXED);
    }
    return count;
}

static void spread (int count, int least_run, range_work work, const void *job) {
    if (count <= 0) return;
    ready ();
    int runs = (count + least_run - 1) / least_run;
    int parts = thread_count () < runs ? thread_count () : runs;
    if (parts <= 1) {
        work (job, 0, count);
        return;
    }
    range_part part[64];
    pthread_t threads[64];
    int started[64];
    int chunk = (count + parts - 1) / parts;
    for (int i = 0; i < parts; i++) {
        int start = i * chunk;
        int end = start + chunk < count ? start + chunk : count;
        part[i] = (range_part) { work, job, start, end };
        started[i] = i > 0 && pthread_create (&threads[i], NULL, run_part, &part[i]) == 0;
    }
    for (int i = 0; i < parts; i++) if (!started[i]) run_part (&part[i]);
    for (int i = 0; i < parts; i++) if (started[i]) pthread_join (threads[i], NULL);
}

/* What the pixel loops need; each uses the fields it knows. */
typedef struct {
    float *pixels;
    const float *other;
    const float *third;
    const float *settings;
    const float *curve[7];
    const double *reals;
    const uint8_t *bytes;
    uint8_t *output;
    int width;
    int height;
    int other_width;
    int other_height;
    int stride;
    int flag;
    int mode;
    float amount;
    float low;
    float high;
    float soft;
    float color[3];
} pixel_job;

static inline float luma (float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }

static void primary_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const float *s = job->settings;
    const float exposure = s[0], contrast = s[1], sat = s[2], vib = s[3], hi = s[4], sh = s[5], wh = s[6], bl = s[7], gr = s[8], gg = s[9], gb = s[10];
    const float pivot = 0.18f;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        float r = d[0] * exposure * gr, g = d[1] * exposure * gg, b = d[2] * exposure * gb;
        if (contrast != 1) {
            r = r > 0 ? pivot * powf (r / pivot, contrast) : r;
            g = g > 0 ? pivot * powf (g / pivot, contrast) : g;
            b = b > 0 ? pivot * powf (b / pivot, contrast) : b;
        }
        if (hi != 0 || sh != 0 || wh != 0 || bl != 0) {
            float y = luma (r, g, b);
            float py = encode (limit (y, 0, 1));
            float hw = py * py;
            float sw = (1 - py) * (1 - py);
            float ny = py + hi * 0.25f * hw * (1 - py) * 4 + sh * 0.25f * sw * py * 4 + wh * 0.15f * py + bl * 0.15f * (1 - py);
            float target = srgb_to_linear (limit (ny, 0, 1.5f));
            float k = y > 1e-5f ? target / y : 1;
            r *= k; g *= k; b *= k;
        }
        if (sat != 1 || vib != 0) {
            float y = luma (r, g, b);
            float amount = sat;
            if (vib != 0) {
                float mx = most (r, most (g, b)), mn = least (r, least (g, b));
                float current = mx > 1e-5f ? (mx - mn) / mx : 0;
                amount *= 1 + vib * (1 - current);
            }
            r = y + (r - y) * amount;
            g = y + (g - y) * amount;
            b = y + (b - y) * amount;
        }
        d[0] = r; d[1] = g; d[2] = b;
    }
}

void montage_primary (float *pixels, int count, const float *settings) {
    pixel_job job = { .pixels = pixels, .settings = settings };
    spread (count, 4096, primary_part, &job);
}

static void wheels_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const float *lift = job->settings, *gamma = lift + 3, *gain = lift + 6, *offset = lift + 9;
    for (int i = start; i < end; i++) {
        float *d = job->pixels + (size_t) i * 4;
        for (int c = 0; c < 3; c++) {
            float p = encode (d[c]);
            p = p * gain[c] + lift[c] * (1 - p) + offset[c];
            p = p > 0 ? powf (p, gamma[c]) : p;
            d[c] = srgb_to_linear (p);
        }
    }
}

void montage_wheels (float *pixels, int count, const float *settings) {
    pixel_job job = { .pixels = pixels, .settings = settings };
    spread (count, 4096, wheels_part, &job);
}

static inline float curve (const float *table, float v) {
    if (v <= 0) return table[0] + v;
    if (v >= 1) return table[1024] + (v - 1);
    float x = v * 1024;
    int i = (int) x;
    float f = x - i;
    return table[i] * (1 - f) + table[i + 1] * f;
}

static inline float curve_around (const float *table, float v) { return curve (table, v - floorf (v)); }

static void to_hsv (float r, float g, float b, float *h, float *s, float *v) {
    float mx = most (r, most (g, b)), mn = least (r, least (g, b));
    *v = mx;
    float d = mx - mn;
    *s = mx > 1e-6f ? d / mx : 0;
    if (d <= 1e-6f) {
        *h = 0;
        return;
    }
    if (mx == r) *h = ((g - b) / d) / 6;
    else if (mx == g) *h = (2 + (b - r) / d) / 6;
    else *h = (4 + (r - g) / d) / 6;
    if (*h < 0) *h += 1;
}

static void from_hsv (float h, float s, float v, float *r, float *g, float *b) {
    h = (h - floorf (h)) * 6;
    int i = (int) h;
    float f = h - i, p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i % 6) {
        case 0: *r = v; *g = t; *b = p; break;
        case 1: *r = q; *g = v; *b = p; break;
        case 2: *r = p; *g = v; *b = t; break;
        case 3: *r = p; *g = q; *b = v; break;
        case 4: *r = t; *g = p; *b = v; break;
        default: *r = v; *g = p; *b = q; break;
    }
}

static void curves_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const float *master = job->curve[0], *red = job->curve[1], *green = job->curve[2], *blue = job->curve[3];
    const float *hue_sat = job->curve[4], *hue_hue = job->curve[5], *luma_sat = job->curve[6];
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        float r = encode (d[0]), g = encode (d[1]), b = encode (d[2]);
        if (job->flag) {
            r = curve (red, curve (master, r));
            g = curve (green, curve (master, g));
            b = curve (blue, curve (master, b));
        }
        if (hue_sat != NULL || hue_hue != NULL || luma_sat != NULL) {
            float h, s, value;
            to_hsv (r, g, b, &h, &s, &value);
            float y = luma (r, g, b);
            if (hue_sat != NULL) s *= curve_around (hue_sat, h) * 2;
            if (luma_sat != NULL) s *= curve (luma_sat, limit (y, 0, 1)) * 2;
            if (hue_hue != NULL) h += curve_around (hue_hue, h) - 0.5f;
            from_hsv (h, limit (s, 0, 4), value, &r, &g, &b);
        }
        d[0] = srgb_to_linear (r); d[1] = srgb_to_linear (g); d[2] = srgb_to_linear (b);
    }
}

void montage_curves (float *pixels, int count, const float *master, const float *red, const float *green, const float *blue, const float *hue_sat, const float *hue_hue, const float *luma_sat, int rgb) {
    pixel_job job = { .pixels = pixels, .curve = { master, red, green, blue, hue_sat, hue_hue, luma_sat }, .flag = rgb };
    spread (count, 4096, curves_part, &job);
}

static inline float shape (const float *shaper, int length, float v, int c) {
    if (shaper == NULL) return v;
    int n = length / 3;
    float x = limit (v, 0, 1) * (n - 1);
    int i = (int) x < n - 2 ? (int) x : n - 2;
    float f = x - i;
    return shaper[i * 3 + c] * (1 - f) + shaper[(i + 1) * 3 + c] * f;
}

static inline float corner (const float *table, int size, int r, int g, int b, int c) { return table[((b * size + g) * size + r) * 3 + c]; }

static inline float trilinear (const float *table, int size, int r0, int g0, int b0, float dr, float dg, float db, int c) {
    float c000 = corner (table, size, r0, g0, b0, c), c100 = corner (table, size, r0 + 1, g0, b0, c), c010 = corner (table, size, r0, g0 + 1, b0, c), c110 = corner (table, size, r0 + 1, g0 + 1, b0, c);
    float c001 = corner (table, size, r0, g0, b0 + 1, c), c101 = corner (table, size, r0 + 1, g0, b0 + 1, c), c011 = corner (table, size, r0, g0 + 1, b0 + 1, c), c111 = corner (table, size, r0 + 1, g0 + 1, b0 + 1, c);
    float c00 = c000 + (c100 - c000) * dr, c10 = c010 + (c110 - c010) * dr;
    float c01 = c001 + (c101 - c001) * dr, c11 = c011 + (c111 - c011) * dr;
    float c0 = c00 + (c10 - c00) * dg, c1 = c01 + (c11 - c01) * dg;
    return c0 + (c1 - c0) * db;
}

static void lut_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const float *table = job->other, *shaper = job->third;
    const int size = job->mode, length = job->stride;
    const float span = job->high - job->low;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        float r = encode (d[0]), g = encode (d[1]), b = encode (d[2]);
        float to[3];
        float sr = shape (shaper, length, limit ((r - job->low) / span, 0, 1), 0);
        float sg = shape (shaper, length, limit ((g - job->low) / span, 0, 1), 1);
        float sb = shape (shaper, length, limit ((b - job->low) / span, 0, 1), 2);
        if (shaper != NULL) {
            to[0] = sr; to[1] = sg; to[2] = sb;
        } else {
            float n = size - 1;
            float fr = sr * n, fg = sg * n, fb = sb * n;
            int r0 = (int) fr < size - 2 ? (int) fr : size - 2, g0 = (int) fg < size - 2 ? (int) fg : size - 2, b0 = (int) fb < size - 2 ? (int) fb : size - 2;
            for (int c = 0; c < 3; c++) to[c] = trilinear (table, size, r0, g0, b0, fr - r0, fg - g0, fb - b0, c);
        }
        d[0] = srgb_to_linear (r + (to[0] - r) * job->amount);
        d[1] = srgb_to_linear (g + (to[1] - g) * job->amount);
        d[2] = srgb_to_linear (b + (to[2] - b) * job->amount);
    }
}

void montage_lut (float *pixels, int count, const float *table, int size, const float *shaper, int shaper_size, double low, double high, double mix) {
    pixel_job job = { .pixels = pixels, .other = table, .third = shaper, .mode = size, .stride = shaper_size, .low = (float) low, .high = (float) high, .amount = (float) mix };
    spread (count, 4096, lut_part, &job);
}

static void match_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const float *gain = job->settings, *offset = gain + 3;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        for (int c = 0; c < 3; c++) d[c] = srgb_to_linear (encode (d[c]) * gain[c] + offset[c]);
    }
}

void montage_match (float *pixels, int count, const float *settings) {
    pixel_job job = { .pixels = pixels, .settings = settings };
    spread (count, 4096, match_part, &job);
}

static void desaturate_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        float y = luma (d[0], d[1], d[2]);
        for (int c = 0; c < 3; c++) d[c] += (y - d[c]) * job->amount;
    }
}

void montage_desaturate (float *pixels, int count, double amount) {
    pixel_job job = { .pixels = pixels, .amount = (float) amount };
    spread (count, 4096, desaturate_part, &job);
}

static void chroma_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const float *s = job->settings;
    const float kcb = s[0], kcr = s[1], tol = s[2], soft = s[3], spill = s[4];
    const float klen = sqrtf (kcb * kcb + kcr * kcr);
    const int key = job->mode, first = (key + 1) % 3, second = (key + 2) % 3;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        float r = encode (d[0]), g = encode (d[1]), b = encode (d[2]);
        float cb = -0.1146f * r - 0.3854f * g + 0.5f * b;
        float cr = 0.5f * r - 0.4542f * g - 0.0458f * b;
        float dcb = cb - kcb, dcr = cr - kcr;
        float dist = sqrtf (dcb * dcb + dcr * dcr);
        d[3] *= limit ((dist - tol) / soft, 0, 1);
        if (spill > 0 && klen > 1e-5f) {
            float k0 = d[key];
            float o1 = d[first], o2 = d[second];
            float excess = k0 - (o1 + o2) / 2;
            if (excess > 0) {
                d[key] = k0 - excess * spill;
                float lift = excess * spill * 0.15f;
                d[first] = o1 + lift;
                d[second] = o2 + lift;
            }
        }
    }
}

void montage_chroma (float *pixels, int count, const float *settings, int key_channel) {
    pixel_job job = { .pixels = pixels, .settings = settings, .mode = key_channel };
    spread (count, 4096, chroma_part, &job);
}

static void matte_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        d[0] = d[1] = d[2] = d[3];
        d[3] = 1;
    }
}

void montage_matte (float *pixels, int count) {
    pixel_job job = { .pixels = pixels };
    spread (count, 4096, matte_part, &job);
}

static void luma_key_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        float y = encode (luma (d[0], d[1], d[2]));
        float inside = least (limit ((y - job->low) / job->soft + 1, 0, 1), limit ((job->high - y) / job->soft + 1, 0, 1));
        d[3] *= job->flag ? inside : 1 - inside;
    }
}

void montage_luma_key (float *pixels, int count, double low, double high, double soft, int invert) {
    pixel_job job = { .pixels = pixels, .low = (float) low, .high = (float) high, .soft = (float) soft, .flag = invert };
    spread (count, 4096, luma_key_part, &job);
}

static void morph_rows (const void *data, int start, int end) {
    const pixel_job *job = data;
    float *plane = (float *) job->output;
    const int w = job->width, r = job->mode;
    for (int y = start; y < end; y++) for (int x = 0; x < w; x++) {
        float m = job->flag ? 1 : 0;
        int last = x + r < w - 1 ? x + r : w - 1;
        for (int k = x - r > 0 ? x - r : 0; k <= last; k++) {
            float a = job->pixels[((size_t) y * w + k) * 4 + 3];
            m = job->flag ? least (m, a) : most (m, a);
        }
        plane[(size_t) y * w + x] = m;
    }
}

static void morph_columns (const void *data, int start, int end) {
    const pixel_job *job = data;
    const float *plane = (const float *) job->output;
    const int w = job->width, h = job->height, r = job->mode;
    for (int y = start; y < end; y++) for (int x = 0; x < w; x++) {
        float m = job->flag ? 1 : 0;
        int last = y + r < h - 1 ? y + r : h - 1;
        for (int k = y - r > 0 ? y - r : 0; k <= last; k++) {
            float a = plane[(size_t) k * w + x];
            m = job->flag ? least (m, a) : most (m, a);
        }
        job->pixels[((size_t) y * w + x) * 4 + 3] = m;
    }
}

void montage_morph_alpha (float *pixels, int width, int height, int radius) {
    float *plane = malloc ((size_t) width * height * sizeof (float));
    if (plane == NULL) return;
    pixel_job job = { .pixels = pixels, .output = (uint8_t *) plane, .width = width, .height = height, .mode = abs (radius), .flag = radius > 0 };
    spread (height, 8, morph_rows, &job);
    spread (height, 8, morph_columns, &job);
    free (plane);
}

static void mask_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int y = start; y < end; y++) for (int x = 0; x < job->width; x++) {
        size_t at = (size_t) y * job->width + x;
        float m = job->other[at];
        if (job->flag) m = 1 - m;
        m *= job->amount;
        job->pixels[at * 4 + 3] *= job->mode ? 1 - m : m;
    }
}

void montage_mask (float *pixels, const float *plane, int width, int height, double opacity, int invert, int subtract) {
    pixel_job job = { .pixels = pixels, .other = plane, .width = width, .amount = (float) opacity, .flag = invert, .mode = subtract };
    spread (height, 8, mask_part, &job);
}

static inline void sample (const float *data, int width, int height, double x, double y, float *to) {
    double fx = limit_real (x - 0.5, 0.0, width - 1);
    double fy = limit_real (y - 0.5, 0.0, height - 1);
    int x0 = (int) fx, y0 = (int) fy;
    int x1 = x0 + 1 < width - 1 ? x0 + 1 : width - 1, y1 = y0 + 1 < height - 1 ? y0 + 1 : height - 1;
    float tx = (float) (fx - x0), ty = (float) (fy - y0);
    const float *a = data + ((size_t) y0 * width + x0) * 4, *b = data + ((size_t) y0 * width + x1) * 4;
    const float *c = data + ((size_t) y1 * width + x0) * 4, *d = data + ((size_t) y1 * width + x1) * 4;
    float w00 = (1 - tx) * (1 - ty), w10 = tx * (1 - ty), w01 = (1 - tx) * ty, w11 = tx * ty;
    for (int k = 0; k < 4; k++) to[k] = a[k] * w00 + b[k] * w10 + c[k] * w01 + d[k] * w11;
}

static void stabilize_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const int w = job->width, h = job->height;
    const double x = job->reals[0], y = job->reals[1], a = job->reals[2], zoom = job->reals[3];
    const double cx = w / 2.0, cy = h / 2.0, ca = cos (-a), sa = sin (-a);
    for (int py = start; py < end; py++) for (int px = 0; px < w; px++) {
        double ux = (px + 0.5 - cx) / zoom, uy = (py + 0.5 - cy) / zoom;
        double sx = ca * ux - sa * uy + cx - x;
        double sy = sa * ux + ca * uy + cy - y;
        float *to = job->pixels + ((size_t) py * w + px) * 4;
        if (sx < 0 || sy < 0 || sx >= w || sy >= h) to[0] = to[1] = to[2] = to[3] = 0;
        else sample (job->other, w, h, sx, sy, to);
    }
}

void montage_stabilize (float *pixels, const float *source, int width, int height, double x, double y, double angle, double zoom) {
    const double reals[4] = { x, y, angle, zoom };
    pixel_job job = { .pixels = pixels, .other = source, .width = width, .height = height, .reals = reals };
    spread (height, 8, stabilize_part, &job);
}

static void sharpen_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        const float *o = job->other + (size_t) p * 4;
        for (int c = 0; c < 3; c++) d[c] = d[c] + (d[c] - o[c]) * job->amount;
    }
}

void montage_sharpen (float *pixels, const float *blurred, int count, double amount) {
    pixel_job job = { .pixels = pixels, .other = blurred, .amount = (float) amount };
    spread (count, 4096, sharpen_part, &job);
}

static void vignette_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const int w = job->width, h = job->height;
    for (int y = start; y < end; y++) for (int x = 0; x < w; x++) {
        float nx = (x + 0.5f) / w * 2 - 1, ny = (y + 0.5f) / h * 2 - 1;
        float dist = sqrtf (nx * nx + ny * ny) / 1.4142f;
        float t = limit ((dist - job->low * 0.7f) / job->soft, 0, 1);
        t = t * t * (3 - 2 * t);
        float k = 1 - job->amount * t;
        float *d = job->pixels + ((size_t) y * w + x) * 4;
        d[0] *= k; d[1] *= k; d[2] *= k;
    }
}

void montage_vignette (float *pixels, int width, int height, double amount, double size, double soft) {
    pixel_job job = { .pixels = pixels, .width = width, .height = height, .amount = (float) amount, .low = (float) size, .soft = (float) soft };
    spread (height, 8, vignette_part, &job);
}

void montage_mosaic (float *pixels, int width, int height, int cell) {
    for (int cy = 0; cy < height; cy += cell) for (int cx = 0; cx < width; cx += cell) {
        int bottom = cy + cell < height ? cy + cell : height, right = cx + cell < width ? cx + cell : width;
        float sum[4] = { 0, 0, 0, 0 };
        int n = 0;
        for (int y = cy; y < bottom; y++) for (int x = cx; x < right; x++) {
            const float *d = pixels + ((size_t) y * width + x) * 4;
            for (int c = 0; c < 4; c++) sum[c] += d[c];
            n++;
        }
        for (int c = 0; c < 4; c++) sum[c] /= n;
        for (int y = cy; y < bottom; y++) for (int x = cx; x < right; x++) memcpy (pixels + ((size_t) y * width + x) * 4, sum, sizeof (sum));
    }
}

static void invert_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int i = start; i < end; i++) {
        float *d = job->pixels + (size_t) i * 4;
        for (int c = 0; c < 3; c++) {
            float p = encode (d[c]);
            d[c] = srgb_to_linear (p + (1 - 2 * p) * job->amount);
        }
    }
}

void montage_invert (float *pixels, int count, double amount) {
    pixel_job job = { .pixels = pixels, .amount = (float) amount };
    spread (count, 4096, invert_part, &job);
}

static void bright_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        float y = encode (luma (d[0], d[1], d[2]));
        float k = limit ((y - job->low) / most (0.01f, 1 - job->low), 0, 1);
        d[0] *= k; d[1] *= k; d[2] *= k;
    }
}

void montage_bright (float *pixels, int count, double threshold) {
    pixel_job job = { .pixels = pixels, .low = (float) threshold };
    spread (count, 4096, bright_part, &job);
}

static void add_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        const float *o = job->other + (size_t) p * 4;
        for (int c = 0; c < 3; c++) d[c] += o[c] * job->amount;
    }
}

void montage_add_scaled (float *pixels, const float *other, int count, double amount) {
    pixel_job job = { .pixels = pixels, .other = other, .amount = (float) amount };
    spread (count, 4096, add_part, &job);
}

/* Blend modes, numbered as in the shared imaging library. */

enum {
    NORMAL, DISSOLVE, DARKEN, MULTIPLY, COLOR_BURN, LINEAR_BURN, DARKER_COLOR, LIGHTEN, SCREEN, COLOR_DODGE, LINEAR_DODGE, LIGHTER_COLOR,
    OVERLAY, SOFT_LIGHT, HARD_LIGHT, VIVID_LIGHT, LINEAR_LIGHT, PIN_LIGHT, HARD_MIX, DIFFERENCE, EXCLUSION, SUBTRACT, DIVIDE, HUE, SATURATION, COLOR, LUMINOSITY
};

static float blend_luma (const float *c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }

static float blend_saturation (const float *c) { return most (c[0], most (c[1], c[2])) - least (c[0], least (c[1], c[2])); }

static void set_luma (float *c, float wanted) {
    float d = wanted - blend_luma (c);
    for (int i = 0; i < 3; i++) c[i] += d;
    float l = blend_luma (c);
    float n = least (c[0], least (c[1], c[2])), x = most (c[0], most (c[1], c[2]));
    if (n < 0) for (int i = 0; i < 3; i++) c[i] = l + (c[i] - l) * l / (l - n);
    if (x > 1) for (int i = 0; i < 3; i++) c[i] = l + (c[i] - l) * (1 - l) / (x - l);
}

static void set_saturation (float *c, float wanted) {
    float mx = most (c[0], most (c[1], c[2])), mn = least (c[0], least (c[1], c[2]));
    float range = mx - mn;
    for (int i = 0; i < 3; i++) c[i] = range <= 1e-6f ? 0 : (c[i] - mn) * wanted / range;
}

static float blend_channel (int mode, float cb, float cs) {
    switch (mode) {
        case DARKEN: return least (cb, cs);
        case MULTIPLY: return cb * cs;
        case COLOR_BURN:
            if (cb >= 1) return 1;
            if (cs <= 0) return 0;
            return 1 - least (1, (1 - cb) / cs);
        case LINEAR_BURN: return most (0, cb + cs - 1);
        case LIGHTEN: return most (cb, cs);
        case SCREEN: return cb + cs - cb * cs;
        case COLOR_DODGE:
            if (cb <= 0) return 0;
            if (cs >= 1) return 1;
            return least (1, cb / (1 - cs));
        case LINEAR_DODGE: return least (1, cb + cs);
        case OVERLAY: return blend_channel (HARD_LIGHT, cs, cb);
        case SOFT_LIGHT: {
            if (cs <= 0.5f) return cb - (1 - 2 * cs) * cb * (1 - cb);
            float d = cb <= 0.25f ? ((16 * cb - 12) * cb + 4) * cb : sqrtf (cb);
            return cb + (2 * cs - 1) * (d - cb);
        }
        case HARD_LIGHT: return cs <= 0.5f ? cb * 2 * cs : blend_channel (SCREEN, cb, 2 * cs - 1);
        case VIVID_LIGHT: return cs <= 0.5f ? blend_channel (COLOR_BURN, cb, 2 * cs) : blend_channel (COLOR_DODGE, cb, 2 * cs - 1);
        case LINEAR_LIGHT: return limit (cb + 2 * cs - 1, 0, 1);
        case PIN_LIGHT: return cs <= 0.5f ? least (cb, 2 * cs) : most (cb, 2 * cs - 1);
        case HARD_MIX: return cb + cs >= 1 ? 1 : 0;
        case DIFFERENCE: return fabsf (cb - cs);
        case EXCLUSION: return cb + cs - 2 * cb * cs;
        case SUBTRACT: return most (0, cb - cs);
        case DIVIDE:
            if (cs <= 0) return cb > 0 ? 1 : 0;
            return least (1, cb / cs);
        default: return cs;
    }
}

static void blend (int mode, const float *back, const float *front, float *to) {
    switch (mode) {
        case HUE:
            memcpy (to, front, 12);
            set_saturation (to, blend_saturation (back));
            set_luma (to, blend_luma (back));
            return;
        case SATURATION:
            memcpy (to, back, 12);
            set_saturation (to, blend_saturation (front));
            set_luma (to, blend_luma (back));
            return;
        case COLOR:
            memcpy (to, front, 12);
            set_luma (to, blend_luma (back));
            return;
        case LUMINOSITY:
            memcpy (to, back, 12);
            set_luma (to, blend_luma (front));
            return;
        case DARKER_COLOR:
            memcpy (to, blend_luma (front) < blend_luma (back) ? front : back, 12);
            return;
        case LIGHTER_COLOR:
            memcpy (to, blend_luma (front) > blend_luma (back) ? front : back, 12);
            return;
        default:
            for (int c = 0; c < 3; c++) to[c] = blend_channel (mode, back[c], front[c]);
            return;
    }
}

typedef struct {
    float *canvas;
    const float *layer;
    int cw, lw, lh, bx0, bx1, by0, ox, oy, integral, mode;
    double cx, cy, sx, sy, cos_r, sin_r, x0, x1, y0, y1, anchor_x, anchor_y;
    float opacity;
} place_job;

static void place_part (const void *data, int start, int end) {
    const place_job *j = data;
    for (int py = j->by0 + start; py < j->by0 + end; py++) for (int px = j->bx0; px < j->bx1; px++) {
        float c[4];
        if (j->integral) {
            int ix = px - j->ox, iy = py - j->oy;
            if (ix < j->x0 || iy < j->y0 || ix >= j->x1 || iy >= j->y1 || ix >= j->lw || iy >= j->lh || ix < 0 || iy < 0) continue;
            memcpy (c, j->layer + ((size_t) iy * j->lw + ix) * 4, sizeof (c));
        } else {
            double dx = px + 0.5 - j->cx, dy = py + 0.5 - j->cy;
            double qx = (j->cos_r * dx + j->sin_r * dy) / j->sx;
            double qy = (-j->sin_r * dx + j->cos_r * dy) / j->sy;
            double lx = qx + j->anchor_x + j->lw / 2.0;
            double ly = qy + j->anchor_y + j->lh / 2.0;
            if (lx < j->x0 - 0.5 || ly < j->y0 - 0.5 || lx > j->x1 + 0.5 || ly > j->y1 + 0.5) continue;
            sample (j->layer, j->lw, j->lh, lx, ly, c);
            double edge = fmin (fmin (lx - j->x0 + 0.5, j->x1 + 0.5 - lx), fmin (ly - j->y0 + 0.5, j->y1 + 0.5 - ly));
            if (edge < 1) c[3] *= (float) limit_real (edge, 0, 1);
        }
        float a = c[3] * j->opacity;
        if (a <= 0) continue;
        float *under = j->canvas + ((size_t) py * j->cw + px) * 4;
        float ba = under[3];
        if (j->mode != NORMAL) {
            float back[3], front[3], mixed[3];
            for (int k = 0; k < 3; k++) {
                back[k] = encode (limit (under[k], 0, 1));
                front[k] = encode (limit (c[k], 0, 1));
            }
            blend (j->mode, back, front, mixed);
            for (int k = 0; k < 3; k++) c[k] = c[k] + (srgb_to_linear (mixed[k]) - c[k]) * ba;
        }
        float oa = a + ba * (1 - a);
        if (oa <= 1e-6f) continue;
        for (int k = 0; k < 3; k++) under[k] = (c[k] * a + under[k] * ba * (1 - a)) / oa;
        under[3] = oa;
    }
}

/* placement: x, y, scale x, scale y, rotation, anchor x, anchor y, opacity, then the left, right, top and bottom crop. */
void montage_place (float *canvas, int canvas_width, int canvas_height, const float *layer, int layer_width, int layer_height, const double *placement, int mode) {
    const double *p = placement;
    const int cw = canvas_width, ch = canvas_height, lw = layer_width, lh = layer_height;
    const double cx = cw / 2.0 + p[0], cy = ch / 2.0 + p[1], sx = p[2], sy = p[3];
    if (fabs (sx) < 1e-6 || fabs (sy) < 1e-6 || p[7] <= 0) return;
    const double cos_r = cos (p[4]), sin_r = sin (p[4]);
    const double x0 = lw * p[8], x1 = lw * (1 - p[9]), y0 = lh * p[10], y1 = lh * (1 - p[11]);
    if (x1 <= x0 || y1 <= y0) return;
    const int axis = p[4] == 0 && sx == 1 && sy == 1 && p[5] == 0 && p[6] == 0;
    double min_x = INFINITY, min_y = INFINITY, max_x = -INFINITY, max_y = -INFINITY;
    const double corners[8] = { x0, y0, x1, y0, x0, y1, x1, y1 };
    for (int k = 0; k < 4; k++) {
        double qx = corners[k * 2] - lw / 2.0 - p[5], qy = corners[k * 2 + 1] - lh / 2.0 - p[6];
        double px = cx + cos_r * qx * sx - sin_r * qy * sy;
        double py = cy + sin_r * qx * sx + cos_r * qy * sy;
        min_x = fmin (min_x, px); max_x = fmax (max_x, px);
        min_y = fmin (min_y, py); max_y = fmax (max_y, py);
    }
    const int bx0 = (int) limit_real (floor (min_x), 0, cw), bx1 = (int) limit_real (ceil (max_x) + 1, 0, cw);
    const int by0 = (int) limit_real (floor (min_y), 0, ch), by1 = (int) limit_real (ceil (max_y) + 1, 0, ch);
    if (bx0 >= bx1 || by0 >= by1) return;
    const int ox = (int) round (cx - lw / 2.0), oy = (int) round (cy - lh / 2.0);
    const place_job job = {
        .canvas = canvas, .layer = layer, .cw = cw, .lw = lw, .lh = lh, .bx0 = bx0, .bx1 = bx1, .by0 = by0, .ox = ox, .oy = oy,
        .integral = axis && fabs (cx - lw / 2.0 - ox) < 1e-6 && fabs (cy - lh / 2.0 - oy) < 1e-6, .mode = mode,
        .cx = cx, .cy = cy, .sx = sx, .sy = sy, .cos_r = cos_r, .sin_r = sin_r, .x0 = x0, .x1 = x1, .y0 = y0, .y1 = y1,
        .anchor_x = p[5], .anchor_y = p[6], .opacity = (float) p[7]
    };
    spread (by1 - by0, 4, place_part, &job);
}

static void mix_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const int channels = job->flag ? 4 : 3;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        const float *o = job->other + (size_t) p * 4;
        for (int c = 0; c < channels; c++) d[c] += (o[c] - d[c]) * job->amount;
    }
}

void montage_mix (float *pixels, const float *other, int count, double amount, int alpha) {
    pixel_job job = { .pixels = pixels, .other = other, .amount = (float) amount, .flag = alpha };
    spread (count, 4096, mix_part, &job);
}

static float smooth (float e0, float e1, float x) {
    if (e1 <= e0) return x < e0 ? 0 : 1;
    float t = limit ((x - e0) / (e1 - e0), 0, 1);
    return t * t * (3 - 2 * t);
}

static void premultiplied (const float *data, int width, int height, double x, double y, float *to) {
    if (x < 0 || y < 0 || x >= width || y >= height) {
        memset (to, 0, 16);
        return;
    }
    const float *from = data + ((size_t) (int) y * width + (int) x) * 4;
    to[3] = from[3];
    for (int c = 0; c < 3; c++) to[c] = from[c] * from[3];
}

enum { WIPE = 1, PUSH, SLIDE, IRIS, CLOCK, BARN, ZOOM, DIP, ADDITIVE };
enum { TO_LEFT, TO_RIGHT, TO_UP, TO_DOWN };

static void transition_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const int w = job->width, h = job->height, kind = job->mode, dir = job->flag;
    const float p = job->amount, soft = job->soft;
    const float edge0 = p * (1 + soft) - soft, edge1 = p * (1 + soft);
    for (int y = start; y < end; y++) for (int x = 0; x < w; x++) {
        float a[4], b[4], to[4];
        float wa = 1 - p, wb = p;
        double ax = x, ay = y, bx = x, by = y;
        float u = (x + 0.5f) / w, v = (y + 0.5f) / h;
        switch (kind) {
            case WIPE:
                wb = 1 - smooth (edge0, edge1, dir == TO_RIGHT ? 1 - u : (dir == TO_UP ? v : (dir == TO_DOWN ? 1 - v : u)));
                wa = 1 - wb;
                break;
            case PUSH:
                if (dir == TO_LEFT) { ax = x + p * w; bx = x - (1 - p) * w; }
                else if (dir == TO_RIGHT) { ax = x - p * w; bx = x + (1 - p) * w; }
                else if (dir == TO_UP) { ay = y + p * h; by = y - (1 - p) * h; }
                else { ay = y - p * h; by = y + (1 - p) * h; }
                break;
            case SLIDE:
                if (dir == TO_LEFT) bx = x - (1 - p) * w;
                else if (dir == TO_RIGHT) bx = x + (1 - p) * w;
                else if (dir == TO_UP) by = y - (1 - p) * h;
                else by = y + (1 - p) * h;
                break;
            case IRIS: {
                float dx = u - 0.5f, dy = (v - 0.5f) * h / w;
                wb = 1 - smooth (edge0, edge1, sqrtf (dx * dx + dy * dy) / 0.7072f);
                wa = 1 - wb;
                break;
            }
            case CLOCK:
                wb = 1 - smooth (edge0, edge1, fmodf (atan2f (u - 0.5f, -(v - 0.5f)) / (2 * (float) M_PI) + 1, 1.0f));
                wa = 1 - wb;
                break;
            case BARN:
                wb = 1 - smooth (edge0, edge1, fabsf (u - 0.5f) * 2);
                wa = 1 - wb;
                break;
            case ZOOM: {
                double za = 1 + p * 0.5, zb = 1.5 - p * 0.5;
                ax = (x - w / 2.0) / za + w / 2.0; ay = (y - h / 2.0) / za + h / 2.0;
                bx = (x - w / 2.0) / zb + w / 2.0; by = (y - h / 2.0) / zb + h / 2.0;
                break;
            }
            default:
                break;
        }
        premultiplied (job->other, w, h, ax, ay, a);
        premultiplied (job->third, w, h, bx, by, b);
        if (kind == DIP) {
            float k = p < 0.5f ? p * 2 : (p - 0.5f) * 2;
            for (int c = 0; c < 3; c++) to[c] = p < 0.5f ? a[c] * (1 - k) + job->color[c] * k : job->color[c] * (1 - k) + b[c] * k;
            to[3] = p < 0.5f ? a[3] * (1 - k) + k : (1 - k) + b[3] * k;
        } else if (kind == ADDITIVE) {
            float ka = least (1, 2 * (1 - p)), kb = least (1, 2 * p);
            for (int c = 0; c < 4; c++) to[c] = a[c] * ka + b[c] * kb;
            to[3] = least (1, to[3]);
        } else if (kind == PUSH || kind == SLIDE) {
            for (int c = 0; c < 4; c++) to[c] = b[c] + a[c] * (1 - b[3]);
        } else {
            for (int c = 0; c < 4; c++) to[c] = a[c] * wa + b[c] * wb;
        }
        float *o = job->pixels + ((size_t) y * w + x) * 4;
        if (to[3] > 1e-6f) for (int c = 0; c < 3; c++) o[c] = to[c] / to[3];
        o[3] = limit (to[3], 0, 1);
    }
}

void montage_transition (float *result, const float *from, const float *to, int width, int height, int kind, int direction, double progress, double soft, double red, double green, double blue) {
    pixel_job job = { .pixels = result, .other = from, .third = to, .width = width, .height = height, .mode = kind, .flag = direction, .amount = (float) progress, .soft = (float) soft, .color = { (float) red, (float) green, (float) blue } };
    spread (height, 4, transition_part, &job);
}

static void from_argb_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int y = start; y < end; y++) for (int x = 0; x < job->width; x++) {
        const uint8_t *s = job->bytes + (size_t) y * job->stride + (size_t) x * 4;
        const int a = s[3];
        if (a == 0) continue;
        float *d = job->pixels + ((size_t) y * job->width + x) * 4;
        for (int c = 0; c < 3; c++) {
            int value = s[2 - c] * 255 / a;
            d[c] = decode8[value > 255 ? 255 : value];
        }
        d[3] = a / 255.0f;
    }
}

/* Reads premultiplied little endian ARGB into an empty image. */
void montage_from_argb (float *pixels, const uint8_t *data, int stride, int width, int height) {
    pixel_job job = { .pixels = pixels, .bytes = data, .stride = stride, .width = width };
    spread (height, 8, from_argb_part, &job);
}

static void to_argb_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int y = start; y < end; y++) for (int x = 0; x < job->width; x++) {
        const float *from = job->other + ((size_t) y * job->width + x) * 4;
        uint8_t *to = job->output + (size_t) y * job->stride + (size_t) x * 4;
        float a = limit (from[3], 0, 1);
        for (int c = 0; c < 3; c++) to[2 - c] = (uint8_t) (encode (limit (from[c], 0, 1)) * a * 255 + 0.5f);
        to[3] = (uint8_t) (a * 255 + 0.5f);
    }
}

void montage_to_argb (uint8_t *data, int stride, const float *pixels, int width, int height) {
    pixel_job job = { .other = pixels, .output = data, .stride = stride, .width = width };
    spread (height, 8, to_argb_part, &job);
}

static void from_bytes_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int p = start; p < end; p++) {
        const uint8_t *s = job->bytes + (size_t) p * 4;
        float *d = job->pixels + (size_t) p * 4;
        d[0] = decode8[s[0]];
        d[1] = decode8[s[1]];
        d[2] = decode8[s[2]];
        d[3] = s[3] / 255.0f;
    }
}

void montage_from_bytes (float *pixels, const uint8_t *source, int count) {
    pixel_job job = { .pixels = pixels, .bytes = source };
    spread (count, 4096, from_bytes_part, &job);
}

static inline uint16_t word_at (const uint8_t *data, size_t index) {
    uint16_t value;
    memcpy (&value, data + index * 2, 2);
    return value;
}

static void from_words_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int p = start; p < end; p++) {
        const size_t i = (size_t) p * 4;
        float *d = job->pixels + i;
        for (int c = 0; c < 3; c++) d[c] = job->other[word_at (job->bytes, i + c)];
        d[3] = word_at (job->bytes, i + 3) / 65535.0f;
    }
}

/* transfer: 0 for sRGB, 1 for PQ, 2 for HLG. */
void montage_from_words (float *pixels, const uint8_t *source, int count, int transfer) {
    ready ();
    if (transfer == 1) pthread_once (&pq_once, fill_pq);
    if (transfer == 2) pthread_once (&hlg_once, fill_hlg);
    pixel_job job = { .pixels = pixels, .bytes = source, .other = transfer == 1 ? pq16 : (transfer == 2 ? hlg16 : decode16) };
    spread (count, 4096, from_words_part, &job);
}

static void matrix_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const float *m = job->settings;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        float r = d[0], g = d[1], b = d[2];
        for (int c = 0; c < 3; c++) d[c] = m[c * 3] * r + m[c * 3 + 1] * g + m[c * 3 + 2] * b;
    }
}

void montage_matrix (float *pixels, int count, const double *matrix) {
    float m[9];
    for (int i = 0; i < 9; i++) m[i] = (float) matrix[i];
    pixel_job job = { .pixels = pixels, .settings = m };
    spread (count, 4096, matrix_part, &job);
}

static void tone_map_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    const float knee = 0.8f;
    for (int p = start; p < end; p++) {
        float *d = job->pixels + (size_t) p * 4;
        float mx = most (d[0], most (d[1], d[2]));
        if (mx <= knee) continue;
        float over = mx - knee;
        float s = (knee + (1 - knee) * over / (over + (1 - knee))) / mx;
        d[0] *= s; d[1] *= s; d[2] *= s;
    }
}

void montage_tone_map (float *pixels, int count) {
    pixel_job job = { .pixels = pixels };
    spread (count, 4096, tone_map_part, &job);
}

static void encode_bytes_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int p = start; p < end; p++) {
        const float *from = job->other + (size_t) p * 4;
        uint8_t *to = job->output + (size_t) p * 4;
        float alpha = limit (from[3], 0, 1);
        for (int c = 0; c < 3; c++) {
            float v = job->flag ? from[c] * alpha : from[c];
            to[c] = (uint8_t) (encode (limit (v, 0, 1)) * 255 + 0.5f);
        }
        to[3] = job->flag ? 255 : (uint8_t) (alpha * 255 + 0.5f);
    }
}

void montage_encode_bytes (uint8_t *result, const float *pixels, int count, int premultiply_black) {
    pixel_job job = { .other = pixels, .output = result, .flag = premultiply_black };
    spread (count, 4096, encode_bytes_part, &job);
}

static void encode_words_part (const void *data, int start, int end) {
    const pixel_job *job = data;
    for (int p = start; p < end; p++) {
        const float *from = job->other + (size_t) p * 4;
        uint16_t to[4];
        float alpha = limit (from[3], 0, 1);
        for (int c = 0; c < 3; c++) {
            double v = fmax (0, from[c] * alpha);
            double e;
            if (job->mode == 1) e = nits_to_pq (v * REFERENCE_WHITE);
            else if (job->mode == 2) e = scene_to_hlg (v * REFERENCE_WHITE / 1000.0);
            else e = encode ((float) limit_real (v, 0, 1));
            to[c] = (uint16_t) (limit_real (e, 0, 1) * 65535 + 0.5);
        }
        to[3] = 65535;
        memcpy (job->output + (size_t) p * 8, to, 8);
    }
}

void montage_encode_words (uint8_t *result, const float *pixels, int count, int transfer) {
    pixel_job job = { .other = pixels, .output = result, .mode = transfer };
    spread (count, 2048, encode_words_part, &job);
}

/* Puts the alpha of an image in its encoded words. */
void montage_alpha_words (uint8_t *words, const float *pixels, int count, double rounding) {
    for (int p = 0; p < count; p++) {
        uint16_t value = (uint16_t) (limit (pixels[(size_t) p * 4 + 3], 0, 1) * 65535 + rounding);
        memcpy (words + (size_t) p * 8 + 6, &value, 2);
    }
}

void montage_scopes (const float *pixels, int width, int height, float *waveform, float *parade, float *vector, float *histogram, int scope_width, int scope_height) {
    ready ();
    const int w = scope_width, h = scope_height;
    int step = (int) sqrt ((double) width * height / 60000);
    if (step < 1) step = 1;
    for (int y = 0; y < height; y += step) for (int x = 0; x < width; x += step) {
        const float *d = pixels + ((size_t) y * width + x) * 4;
        float a = d[3];
        float r = encode (limit (d[0] * a, 0, 1)), g = encode (limit (d[1] * a, 0, 1)), b = encode (limit (d[2] * a, 0, 1));
        float l = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        waveform[(int) ((1 - l) * (h - 1)) * w + x * w / width] += 1;
        int column = x * (w / 3) / width;
        parade[(int) ((1 - r) * (h - 1)) * w * 3 + column] += 1;
        parade[(int) ((1 - g) * (h - 1)) * w * 3 + w / 3 + column] += 1;
        parade[(int) ((1 - b) * (h - 1)) * w * 3 + 2 * (w / 3) + column] += 1;
        float cb = -0.1146f * r - 0.3854f * g + 0.5f * b;
        float cr = 0.5f * r - 0.4542f * g - 0.0458f * b;
        int vx = (int) limit ((cb + 0.5f) * 255, 0, 255), vy = (int) limit ((0.5f - cr) * 255, 0, 255);
        vector[vy * 256 + vx] += 1;
        histogram[(int) (r * 255)] += 1;
        histogram[256 + (int) (g * 255)] += 1;
        histogram[512 + (int) (b * 255)] += 1;
    }
}

void montage_color_stats (const float *pixels, int count, double *mean, double *deviation) {
    ready ();
    for (int c = 0; c < 3; c++) {
        double sum = 0, squares = 0;
        int taken = 0;
        for (int p = 0; p < count; p += 3) {
            double v = encode (limit (pixels[(size_t) p * 4 + c], 0, 1));
            sum += v;
            squares += v * v;
            taken++;
        }
        mean[c] = sum / taken;
        deviation[c] = sqrt (fmax (1e-8, squares / taken - mean[c] * mean[c]));
    }
}

uint16_t montage_half (double value) {
    float single = (float) value;
    uint32_t bits;
    memcpy (&bits, &single, 4);
    uint32_t sign = (bits >> 16) & 0x8000;
    int32_t exponent = (int32_t) ((bits >> 23) & 0xff) - 127 + 15;
    uint32_t mantissa = bits & 0x7fffff;
    if (((bits >> 23) & 0xff) == 0xff) return (uint16_t) (sign | 0x7c00 | (mantissa != 0 ? 0x200 : 0));
    if (exponent >= 31) return (uint16_t) (sign | 0x7c00);
    if (exponent <= 0) {
        if (exponent < -10) return (uint16_t) sign;
        mantissa |= 0x800000;
        uint32_t shift = (uint32_t) (14 - exponent);
        uint32_t result = mantissa >> shift;
        if (((mantissa >> (shift - 1)) & 1) != 0) result++;
        return (uint16_t) (sign | result);
    }
    uint32_t result = sign | ((uint32_t) exponent << 10) | (mantissa >> 13);
    if ((mantissa & 0x1000) != 0) result++;
    return (uint16_t) result;
}

/* One row of an image as half floats, a run for each of four channels. */
void montage_half_rows (uint8_t *result, const float *pixels, int width, const int *channels) {
    for (int c = 0; c < 4; c++) for (int x = 0; x < width; x++) {
        uint16_t value = montage_half (pixels[(size_t) x * 4 + channels[c]]);
        *result++ = (uint8_t) (value & 0xff);
        *result++ = (uint8_t) (value >> 8);
    }
}

/* The alpha of packed ARGB pixels as a plane. */
void montage_plane (float *plane, const uint8_t *data, int count) {
    for (int i = 0; i < count; i++) plane[i] = data[(size_t) i * 4 + 3] / 255.0f;
}

/* Packs rows of a picture whose lines may be longer than they need to be. */
void montage_rows (uint8_t *result, const uint8_t *source, int row, int stride, int rows) {
    for (int y = 0; y < rows; y++) memcpy (result + (size_t) y * row, source + (size_t) y * stride, (size_t) row);
}

void montage_bytes_of_floats (uint8_t *result, const float *source, int count) { memcpy (result, source, (size_t) count * 4); }

void montage_floats_of_bytes (float *result, const uint8_t *source, int count) { memcpy (result, source, (size_t) count * 4); }

uint32_t montage_float_bits (double value) {
    float single = (float) value;
    uint32_t bits;
    memcpy (&bits, &single, 4);
    return bits;
}

static int row_bytes (int bytes, int padded) { return padded ? (bytes + 3) & ~3 : bytes; }

static size_t planes (int width, int height, int layout, int padded, size_t offsets[4], int strides[4]) {
    int chroma = layout == 0 ? (width + 1) / 2 : width;
    strides[0] = strides[3] = row_bytes (width * 2, padded);
    strides[1] = strides[2] = layout == 0 && padded ? row_bytes (width, 1) : row_bytes (chroma * 2, padded);
    offsets[0] = 0;
    offsets[1] = (size_t) strides[0] * height;
    offsets[2] = offsets[1] + (size_t) strides[1] * height;
    offsets[3] = offsets[2] + (size_t) strides[2] * height;
    return offsets[3] + (layout == 2 ? (size_t) strides[3] * height : 0);
}

/* The bytes of a ten bit frame: 4:2:2, 4:4:4 or 4:4:4 with alpha, its rows padded to four bytes or not. */
int64_t montage_frame_size (int width, int height, int layout, int padded) {
    size_t offsets[4];
    int strides[4];
    return (int64_t) planes (width, height, layout, padded, offsets, strides);
}

void montage_pack_frame (const uint8_t *words, int width, int height, int layout, int padded, uint8_t *result) {
    size_t offsets[4];
    int strides[4];
    planes (width, height, layout, padded, offsets, strides);
    montage_master_pack ((const uint16_t *) (const void *) words, width, height, layout, result, offsets, strides);
}

/* Turns premultiplied ARGB pixels into straight RGBA bytes. */
void montage_straight (uint8_t *result, const uint8_t *source, int count) {
    for (int i = 0; i < count; i++) {
        const uint8_t *from = source + (size_t) i * 4;
        uint8_t *to = result + (size_t) i * 4;
        int alpha = from[3];
        for (int c = 0; c < 3; c++) {
            int value = from[2 - c];
            if (alpha != 0 && alpha != 255) value = (value * 255 + alpha / 2) / alpha;
            to[c] = (uint8_t) (value > 255 ? 255 : value);
        }
        to[3] = (uint8_t) alpha;
    }
}
