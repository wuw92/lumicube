#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define PRISM_MAGIC_0 'P'
#define PRISM_MAGIC_1 'R'
#define PRISM_MAGIC_2 'S'
#define PRISM_MAGIC_3 'M'

#define PRISM_VERSION_1    1
#define PRISM_CODEC_MJPEG  1
#define PRISM_HEADER_SIZE  34

typedef struct __attribute__((packed)) {
    char     magic[4];      /* "PRSM" */
    uint8_t  version;       /* 1 */
    uint8_t  codec;         /* 1 = MJPEG baseline 4:2:0 */
    uint8_t  flags;         /* 0 */
    uint8_t  fps;           /* 1..60 */
    uint16_t width;         /* 480 */
    uint16_t height;        /* 480 */
    uint32_t frame_count;
    uint32_t loop_start;
    uint32_t loop_end;
    uint32_t index_offset;
    uint16_t title_len;
    uint16_t author_len;
    uint16_t license_len;
} prism_header_t;

typedef struct __attribute__((packed)) {
    uint32_t offset;
    uint32_t size;
} prism_index_entry_t;

_Static_assert(sizeof(prism_header_t) == PRISM_HEADER_SIZE, "prism_header_t must be 34 bytes");
_Static_assert(sizeof(prism_index_entry_t) == 8, "prism_index_entry_t must be 8 bytes");

static inline bool prism_header_valid(const prism_header_t *h, uint32_t file_size) {
    if (!h) return false;
    if (h->magic[0] != PRISM_MAGIC_0 || h->magic[1] != PRISM_MAGIC_1 ||
        h->magic[2] != PRISM_MAGIC_2 || h->magic[3] != PRISM_MAGIC_3) {
        return false;
    }
    if (h->version != PRISM_VERSION_1 || h->codec != PRISM_CODEC_MJPEG) return false;
    if (h->fps == 0 || h->fps > 60) return false;
    if (h->width == 0 || h->height == 0 || h->width > 480 || h->height > 480) return false;
    if (h->frame_count == 0 || h->frame_count > 10000) return false;
    uint64_t idx_end = (uint64_t)h->index_offset + (uint64_t)h->frame_count * sizeof(prism_index_entry_t);
    if (h->index_offset < PRISM_HEADER_SIZE || idx_end > file_size) return false;
    return true;
}
