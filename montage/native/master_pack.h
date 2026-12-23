#pragma once

#include <stddef.h>
#include <stdint.h>

void montage_master_pack (const uint16_t *rgba, int width, int height, int layout, uint8_t *out, const size_t *offsets, const int *strides);
