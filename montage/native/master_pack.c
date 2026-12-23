#include "master_pack.h"

#define CLAMP(value, low, high) ((value) > (high) ? (high) : ((value) < (low) ? (low) : (value)))

static uint16_t little (uint16_t value) {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return (uint16_t) (value >> 8 | value << 8);
#else
    return value;
#endif
}

void montage_master_pack (const uint16_t *rgba, int width, int height, int layout, uint8_t *out, const size_t *offsets, const int *strides) {
    const double kr = 0.2126, kb = 0.0722, kg = 1 - kr - kb;
    int chroma444 = layout != 0;
    int alpha = layout == 2;
    for (int y = 0; y < height; y++) {
        uint16_t *py = (uint16_t *) (out + offsets[0] + (size_t) y * strides[0]);
        uint16_t *pu = (uint16_t *) (out + offsets[1] + (size_t) y * strides[1]);
        uint16_t *pv = (uint16_t *) (out + offsets[2] + (size_t) y * strides[2]);
        uint16_t *pa = alpha ? (uint16_t *) (out + offsets[3] + (size_t) y * strides[3]) : NULL;
        for (int x = 0; x < width; x++) {
            const uint16_t *s = rgba + ((size_t) y * width + x) * 4;
            double r = s[0] / 65535.0, g = s[1] / 65535.0, b = s[2] / 65535.0;
            double yy = kr * r + kg * g + kb * b;
            double cb = (b - yy) / (2 * (1 - kb));
            double cr = (r - yy) / (2 * (1 - kr));
            py[x] = little ((uint16_t) CLAMP (64 + 876 * yy + 0.5, 0, 1023));
            if (chroma444) {
                pu[x] = little ((uint16_t) CLAMP (512 + 896 * cb + 0.5, 0, 1023));
                pv[x] = little ((uint16_t) CLAMP (512 + 896 * cr + 0.5, 0, 1023));
            } else if ((x & 1) == 0) {
                const uint16_t *s2 = x + 1 < width ? s + 4 : s;
                double r2 = s2[0] / 65535.0, g2 = s2[1] / 65535.0, b2 = s2[2] / 65535.0;
                double y2 = kr * r2 + kg * g2 + kb * b2;
                double cb2 = (b2 - y2) / (2 * (1 - kb)), cr2 = (r2 - y2) / (2 * (1 - kr));
                pu[x / 2] = little ((uint16_t) CLAMP (512 + 896 * (cb + cb2) / 2 + 0.5, 0, 1023));
                pv[x / 2] = little ((uint16_t) CLAMP (512 + 896 * (cr + cr2) / 2 + 0.5, 0, 1023));
            }
            if (pa) pa[x] = little ((uint16_t) (s[3] >> 6));
        }
    }
}
