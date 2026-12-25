#ifndef PEGGLE_MTEX_FORMAT_H
#define PEGGLE_MTEX_FORMAT_H

#include <stdint.h>

/* Pre-baked Miyoo native 16-bit texture format (MTX1)
 * Shared between libpeggle_miyoo.so (reader), peggle_opt (on-console converter),
 * and tools/optimize_peggle_assets.py (offline PC pre-baker). */
#define MTEX_MAGIC           0x3158544Du /* "MTX1" little-endian */
#define MTEX_FMT_RGB565      0u
#define MTEX_FMT_ARGB4444    1u
#define MTEX_FLAG_ROW_BOUNDS 0x01u
#define MTEX_FLAG_RLE16      0x02u

typedef struct {
    uint32_t magic;
    uint16_t log_w;
    uint16_t log_h;
    uint16_t phys_w;
    uint16_t phys_h;
    uint8_t  fmt;        /* 0 = RGB565, 1 = ARGB4444 */
    uint8_t  flags;      /* bit 0 = row_lo/row_hi appended, bit 1 = RLE16 pixel stream */
    uint16_t reserved;
    uint32_t data_bytes; /* byte size of pixel payload */
} MtexHeader;

/* Decode RLE16 stream into dst[total_px]. Returns 0 on success, -1 on corrupt stream. */
static inline int mtex_rle16_decode(const uint16_t* src, uint32_t src_words, uint16_t* dst, uint32_t total_px) {
    uint32_t si = 0, di = 0;
    while (di < total_px) {
        if (si >= src_words) return -1;
        uint16_t tok = src[si++];
        uint32_t cnt = (uint32_t)(tok & 0x7FFFu) + 1u;
        if (di + cnt > total_px) return -1;
        if (tok & 0x8000u) {
            if (si >= src_words) return -1;
            uint16_t val = src[si++];
            if (val == 0u) {
                /* Fast zero-fill for transparent atlas gaps */
                uint32_t end = di + cnt;
                while (di < end) dst[di++] = 0u;
            } else {
                uint32_t end = di + cnt;
                while (di < end) dst[di++] = val;
            }
        } else {
            if (si + cnt > src_words) return -1;
            for (uint32_t k = 0; k < cnt; k++) dst[di++] = src[si++];
        }
    }
    return 0;
}

/* Encode src[total_px] into RLE16 buffer dst (must have capacity >= total_px + total_px/16 + 16 words).
 * Returns encoded uint16_t word count. */
static inline uint32_t mtex_rle16_encode(const uint16_t* src, uint32_t total_px, uint16_t* dst) {
    uint32_t si = 0, di = 0;
    while (si < total_px) {
        /* Check for run of >= 3 identical pixels */
        uint16_t v = src[si];
        uint32_t run = 1;
        while (si + run < total_px && run < 32768u && src[si + run] == v) run++;
        if (run >= 3u) {
            dst[di++] = (uint16_t)(0x8000u | (run - 1u));
            dst[di++] = v;
            si += run;
        } else {
            uint32_t lit_start = si;
            uint32_t lit_len = 0;
            while (si < total_px && lit_len < 32768u) {
                if (si + 2 < total_px && src[si] == src[si + 1] && src[si] == src[si + 2]) break;
                si++;
                lit_len++;
            }
            dst[di++] = (uint16_t)(lit_len - 1u);
            for (uint32_t k = 0; k < lit_len; k++) dst[di++] = src[lit_start + k];
        }
    }
    return di;
}

#endif /* PEGGLE_MTEX_FORMAT_H */
