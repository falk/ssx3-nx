#pragma once
#include <stdint.h>

// SSX3NX private non-incrementing method. All payload is owned by the
// pushbuffer until GET advances, including the variable-length index tail.
enum { SSX_PATCH_METHOD = 0x1ffc, SSX_PATCH_TAG = 0x53530000, SSX_PATCH_MAX = 1000 };
typedef struct {
    uint32_t tag_count, program, texture, format;
    uint32_t immediate[8][4];  // slots 7..10 and 12..15
    uint32_t offsets[16], formats[16];
    uint16_t indices[];
} SsxPatch;
