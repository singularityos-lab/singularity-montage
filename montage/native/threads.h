#pragma once

#include <stdint.h>

/* A mutex with a condition, shared by counted owners. */
uint64_t montage_gate_new (void);
uint64_t montage_gate_retain (uint64_t gate);
void montage_gate_release (uint64_t gate);
void montage_gate_enter (uint64_t gate);
void montage_gate_leave (uint64_t gate);
void montage_gate_wait (uint64_t gate, int64_t microseconds);
void montage_gate_wake (uint64_t gate);
int montage_open_readers (int change);
void montage_lower_priority (int nice);
void montage_rest (int64_t microseconds);
void montage_ignore_closed_pipes (void);
