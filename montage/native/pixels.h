#pragma once

#include <stddef.h>
#include <stdint.h>

double montage_encode (double value);
double montage_decode (double value);
const float *montage_table8 (void);
void montage_primary (float *pixels, int count, const float *settings);
void montage_wheels (float *pixels, int count, const float *settings);
void montage_curves (float *pixels, int count, const float *master, const float *red, const float *green, const float *blue, const float *hue_sat, const float *hue_hue, const float *luma_sat, int rgb);
void montage_lut (float *pixels, int count, const float *table, int size, const float *shaper, int shaper_size, double low, double high, double mix);
void montage_match (float *pixels, int count, const float *settings);
void montage_desaturate (float *pixels, int count, double amount);
void montage_chroma (float *pixels, int count, const float *settings, int key_channel);
void montage_matte (float *pixels, int count);
void montage_luma_key (float *pixels, int count, double low, double high, double soft, int invert);
void montage_morph_alpha (float *pixels, int width, int height, int radius);
void montage_mask (float *pixels, const float *plane, int width, int height, double opacity, int invert, int subtract);
void montage_stabilize (float *pixels, const float *source, int width, int height, double x, double y, double angle, double zoom);
void montage_sharpen (float *pixels, const float *blurred, int count, double amount);
void montage_vignette (float *pixels, int width, int height, double amount, double size, double soft);
void montage_mosaic (float *pixels, int width, int height, int cell);
void montage_invert (float *pixels, int count, double amount);
void montage_bright (float *pixels, int count, double threshold);
void montage_add_scaled (float *pixels, const float *other, int count, double amount);
void montage_place (float *canvas, int canvas_width, int canvas_height, const float *layer, int layer_width, int layer_height, const double *placement, int mode);
void montage_mix (float *pixels, const float *other, int count, double amount, int alpha);
void montage_transition (float *result, const float *from, const float *to, int width, int height, int kind, int direction, double progress, double soft, double red, double green, double blue);
void montage_from_argb (float *pixels, const uint8_t *data, int stride, int width, int height);
void montage_to_argb (uint8_t *data, int stride, const float *pixels, int width, int height);
void montage_from_bytes (float *pixels, const uint8_t *source, int count);
void montage_from_words (float *pixels, const uint8_t *source, int count, int transfer);
void montage_matrix (float *pixels, int count, const double *matrix);
void montage_tone_map (float *pixels, int count);
void montage_encode_bytes (uint8_t *result, const float *pixels, int count, int premultiply_black);
void montage_encode_words (uint8_t *result, const float *pixels, int count, int transfer);
void montage_alpha_words (uint8_t *words, const float *pixels, int count, double rounding);
void montage_scopes (const float *pixels, int width, int height, float *waveform, float *parade, float *vector, float *histogram, int scope_width, int scope_height);
void montage_color_stats (const float *pixels, int count, double *mean, double *deviation);
uint16_t montage_half (double value);
void montage_half_rows (uint8_t *result, const float *pixels, int width, const int *channels);
void montage_plane (float *plane, const uint8_t *data, int count);
void montage_rows (uint8_t *result, const uint8_t *source, int row, int stride, int rows);
void montage_bytes_of_floats (uint8_t *result, const float *source, int count);
void montage_floats_of_bytes (float *result, const uint8_t *source, int count);
uint32_t montage_float_bits (double value);
void montage_pack_frame (const uint8_t *words, int width, int height, int layout, int padded, uint8_t *result);
int64_t montage_frame_size (int width, int height, int layout, int padded);
void montage_straight (uint8_t *result, const uint8_t *source, int count);
