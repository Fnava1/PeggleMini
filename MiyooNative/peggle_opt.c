#define _GNU_SOURCE
#include "mtex_format.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_PSD
#define STBI_NO_TGA
#include "third_party/stb_image.h"

/* ============================================================================
 * Minimal /dev/fb0 progress bar renderer (180-deg rotated for Miyoo Mini/Plus)
 * ============================================================================ */
static int s_fb_fd = -1;
static uint8_t* s_fb_map = NULL;
static size_t s_fb_size = 0;
static int s_fb_w = 640, s_fb_h = 480, s_fb_stride = 640;

static void fb_init(void) {
    s_fb_fd = open("/dev/fb0", O_RDWR);
    if (s_fb_fd < 0) return;
    struct fb_fix_screeninfo fi;
    struct fb_var_screeninfo vi;
    if (ioctl(s_fb_fd, FBIOGET_FSCREENINFO, &fi) < 0 || ioctl(s_fb_fd, FBIOGET_VSCREENINFO, &vi) < 0) {
        close(s_fb_fd); s_fb_fd = -1; return;
    }
    s_fb_w = (int)vi.xres;
    s_fb_h = (int)vi.yres;
    s_fb_stride = (int)(fi.line_length / 4);
    s_fb_size = fi.smem_len;
    s_fb_map = (uint8_t*)mmap(NULL, s_fb_size, PROT_READ | PROT_WRITE, MAP_SHARED, s_fb_fd, 0);
    if (s_fb_map == MAP_FAILED) { s_fb_map = NULL; close(s_fb_fd); s_fb_fd = -1; return; }
    vi.xoffset = 0;
    vi.yoffset = 0;
    ioctl(s_fb_fd, FBIOPAN_DISPLAY, &vi);
}

static void fb_shutdown(void) {
    if (s_fb_map) {
        memset(s_fb_map, 0, s_fb_size);
        munmap(s_fb_map, s_fb_size);
        s_fb_map = NULL;
    }
    if (s_fb_fd >= 0) { close(s_fb_fd); s_fb_fd = -1; }
}

static void fb_fill_rect(int x, int y, int w, int h, uint32_t bgra) {
    if (!s_fb_map) return;
    uint32_t* px = (uint32_t*)s_fb_map;
    for (int yy = y; yy < y + h; yy++) {
        if (yy < 0 || yy >= s_fb_h) continue;
        int ry = (s_fb_h - 1) - yy;
        uint32_t* row = px + ry * s_fb_stride;
        for (int xx = x; xx < x + w; xx++) {
            if (xx < 0 || xx >= s_fb_w) continue;
            row[(s_fb_w - 1) - xx] = bgra;
        }
    }
}

/* Tiny 5x7 uppercase + digit bitmap font for status text */
static const uint8_t* glyph5x7(char c) {
    static const uint8_t blank[7] = {0,0,0,0,0,0,0};
    static const uint8_t digits[10][7] = {
        {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
        {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F},{0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
        {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
        {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},{0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
        {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}
    };
    static const uint8_t letters[26][7] = {
        {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
        {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},{0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},
        {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
        {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},{0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
        {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},{0x07,0x02,0x02,0x02,0x02,0x12,0x0C},
        {0x11,0x12,0x14,0x18,0x14,0x12,0x11},{0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
        {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},{0x11,0x19,0x15,0x13,0x11,0x11,0x11},
        {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
        {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
        {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},{0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
        {0x11,0x11,0x11,0x11,0x11,0x11,0x0E},{0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
        {0x11,0x11,0x11,0x15,0x15,0x1B,0x11},{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
        {0x11,0x11,0x0A,0x04,0x04,0x04,0x04},{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}
    };
    static const uint8_t pct[7] = {0x18,0x19,0x02,0x04,0x08,0x13,0x03};
    static const uint8_t dot[7] = {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C};
    static const uint8_t dash[7] = {0x00,0x00,0x00,0x1F,0x00,0x00,0x00};
    static const uint8_t slash[7] = {0x01,0x02,0x02,0x04,0x08,0x08,0x10};
    if (c >= '0' && c <= '9') return digits[c - '0'];
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    if (c >= 'a' && c <= 'z') return letters[c - 'a'];
    if (c == '%') return pct;
    if (c == '.') return dot;
    if (c == '-') return dash;
    if (c == '/') return slash;
    return blank;
}

static void fb_draw_text_centered(int y, int scale, const char* s, uint32_t bgra) {
    int len = (int)strlen(s);
    int tw = len * 6 * scale;
    int x = (s_fb_w - tw) / 2;
    for (int i = 0; i < len; i++) {
        const uint8_t* g = glyph5x7(s[i]);
        for (int row = 0; row < 7; row++) {
            uint8_t bits = g[row];
            for (int col = 0; col < 5; col++) {
                if (bits & (1u << (4 - col))) {
                    fb_fill_rect(x + col * scale, y + row * scale, scale, scale, bgra);
                }
            }
        }
        x += 6 * scale;
    }
}

static void fb_draw_progress(int cur, int total, const char* subtitle) {
    if (!s_fb_map) return;
    fb_fill_rect(0, 0, s_fb_w, s_fb_h, 0xFF281008u); /* Deep Peggle navy */
    fb_fill_rect(36, 130, s_fb_w - 72, 220, 0xFF441C0Eu);
    fb_fill_rect(36, 130, s_fb_w - 72, 4, 0xFF30C8FFu); /* Golden top border */
    fb_fill_rect(36, 346, s_fb_w - 72, 4, 0xFF30C8FFu);
    fb_draw_text_centered(160, 3, "PEGGLE MIYOO", 0xFF40D8FFu);
    fb_draw_text_centered(200, 2, subtitle, 0xFFFFFFFFu);

    int bx = 80, by = 248, bw = s_fb_w - 160, bh = 28;
    fb_fill_rect(bx - 2, by - 2, bw + 4, bh + 4, 0xFF30C8FFu);
    fb_fill_rect(bx, by, bw, bh, 0xFF180A04u);
    int pct = (total > 0) ? ((cur * 100) / total) : 0;
    if (pct > 100) pct = 100;
    int fw = (bw * pct) / 100;
    if (fw > 0) fb_fill_rect(bx, by, fw, bh, 0xFF20B8FFu);

    char buf[64];
    snprintf(buf, sizeof(buf), "%d%%  %d/%d", pct, cur, total);
    fb_draw_text_centered(292, 2, buf, 0xFF88EEFFu);
    fb_draw_text_centered(324, 1, "SOLO LA PRIMERA VEZ - NO APAGUES LA CONSOLA", 0xFFCCCCCCu);
}

/* ============================================================================
 * Premultiplied list + 2x2 bilinear 16-bit MTEX packer
 * ============================================================================ */
static char** s_premul = NULL;
static int s_premul_cnt = 0, s_premul_cap = 0;

static void load_premultiplied_list(const char* content_root) {
    char p[1024];
    snprintf(p, sizeof(p), "%s/premultiplied.txt", content_root);
    FILE* f = fopen(p, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n' || line[n - 1] == ' ')) line[--n] = '\0';
        if (n == 0 || line[0] == '#') continue;
        if (s_premul_cnt == s_premul_cap) {
            s_premul_cap = s_premul_cap ? s_premul_cap * 2 : 128;
            s_premul = (char**)realloc(s_premul, (size_t)s_premul_cap * sizeof(char*));
        }
        s_premul[s_premul_cnt++] = strdup(line);
    }
    fclose(f);
}

static int is_premul_rel(const char* rel) {
    for (int i = 0; i < s_premul_cnt; i++) {
        if (strcasecmp(s_premul[i], rel) == 0) return 1;
    }
    return 0;
}

static inline uint16_t pack_rgb565(uint32_t r, uint32_t g, uint32_t b) {
    return (uint16_t)((((r * 31u + 127u) / 255u) << 11) | (((g * 63u + 127u) / 255u) << 5) | ((b * 31u + 127u) / 255u));
}

static inline uint16_t pack_argb4444(uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    return (uint16_t)((((a * 15u + 127u) / 255u) << 12) | (((r * 15u + 127u) / 255u) << 8) | (((g * 15u + 127u) / 255u) << 4) | ((b * 15u + 127u) / 255u));
}

static int write_mtex_from_rgba(const char* out_path, int log_w, int log_h, const uint32_t* rgba, int is_premul, int allow_downscale) {
    int phys_w = log_w, phys_h = log_h;
    if (allow_downscale && log_w >= 16 && log_h >= 16) {
        phys_w = (log_w * 5 + 4) / 8;
        phys_h = (log_h * 5 + 4) / 8;
    }
    if (phys_w < 1) phys_w = 1;
    if (phys_h < 1) phys_h = 1;

    int opaque = 1;
    int total_src = log_w * log_h;
    for (int i = 0; i < total_src; i++) {
        if ((rgba[i] >> 24) < 252u) { opaque = 0; break; }
    }

    uint32_t total_px = (uint32_t)phys_w * (uint32_t)phys_h;
    uint16_t* dst = (uint16_t*)malloc((size_t)total_px * sizeof(uint16_t));
    if (!dst) return -1;

    if (phys_w == log_w && phys_h == log_h) {
        if (opaque) {
            for (int i = 0; i < total_src; i++) {
                uint32_t c = rgba[i];
                dst[i] = pack_rgb565(c & 0xFFu, (c >> 8) & 0xFFu, (c >> 16) & 0xFFu);
            }
        } else if (is_premul) {
            for (int i = 0; i < total_src; i++) {
                uint32_t c = rgba[i];
                dst[i] = pack_argb4444(c & 0xFFu, (c >> 8) & 0xFFu, (c >> 16) & 0xFFu, (c >> 24) & 0xFFu);
            }
        } else {
            for (int i = 0; i < total_src; i++) {
                uint32_t c = rgba[i];
                uint32_t a = (c >> 24) & 0xFFu;
                if (a < 8u) { dst[i] = 0; continue; }
                dst[i] = pack_argb4444(((c & 0xFFu) * a + 128u) >> 8, (((c >> 8) & 0xFFu) * a + 128u) >> 8, (((c >> 16) & 0xFFu) * a + 128u) >> 8, a);
            }
        }
    } else {
        int* x0_lut = (int*)malloc((size_t)phys_w * sizeof(int));
        int* x1_lut = (int*)malloc((size_t)phys_w * sizeof(int));
        uint16_t* fx_lut = (uint16_t*)malloc((size_t)phys_w * sizeof(uint16_t));
        if (!x0_lut || !x1_lut || !fx_lut) { free(x0_lut); free(x1_lut); free(fx_lut); free(dst); return -1; }
        float scale_x = (float)log_w / (float)phys_w;
        float scale_y = (float)log_h / (float)phys_h;
        for (int x = 0; x < phys_w; x++) {
            float fx_pos = ((float)x + 0.5f) * scale_x - 0.5f;
            if (fx_pos < 0.0f) fx_pos = 0.0f;
            int sx0 = (int)fx_pos;
            if (sx0 >= log_w - 1) { x0_lut[x] = log_w - 1; x1_lut[x] = log_w - 1; fx_lut[x] = 0; }
            else {
                x0_lut[x] = sx0; x1_lut[x] = sx0 + 1;
                uint16_t f = (uint16_t)((fx_pos - (float)sx0) * 256.0f + 0.5f);
                fx_lut[x] = f > 256u ? 256u : f;
            }
        }
        for (int y = 0; y < phys_h; y++) {
            float fy_pos = ((float)y + 0.5f) * scale_y - 0.5f;
            if (fy_pos < 0.0f) fy_pos = 0.0f;
            int sy0 = (int)fy_pos, sy1;
            uint32_t fy;
            if (sy0 >= log_h - 1) { sy0 = log_h - 1; sy1 = sy0; fy = 0; }
            else {
                sy1 = sy0 + 1;
                fy = (uint32_t)((fy_pos - (float)sy0) * 256.0f + 0.5f);
                if (fy > 256u) fy = 256u;
            }
            uint32_t iy = 256u - fy;
            const uint32_t* r0 = rgba + sy0 * log_w;
            const uint32_t* r1 = rgba + sy1 * log_w;
            uint16_t* drow = dst + y * phys_w;
            if (opaque) {
                for (int x = 0; x < phys_w; x++) {
                    int sx0 = x0_lut[x], sx1 = x1_lut[x];
                    uint32_t fx = fx_lut[x], ix = 256u - fx;
                    uint32_t w00 = (ix * iy) >> 8, w10 = (fx * iy) >> 8;
                    uint32_t w01 = (ix * fy) >> 8, w11 = 256u - w00 - w10 - w01;
                    uint32_t c00 = r0[sx0], c10 = r0[sx1], c01 = r1[sx0], c11 = r1[sx1];
                    uint32_t r = ((c00 & 0xFFu)*w00 + (c10 & 0xFFu)*w10 + (c01 & 0xFFu)*w01 + (c11 & 0xFFu)*w11 + 128u) >> 8;
                    uint32_t g = (((c00>>8)&0xFFu)*w00 + ((c10>>8)&0xFFu)*w10 + ((c01>>8)&0xFFu)*w01 + ((c11>>8)&0xFFu)*w11 + 128u) >> 8;
                    uint32_t b = (((c00>>16)&0xFFu)*w00 + ((c10>>16)&0xFFu)*w10 + ((c01>>16)&0xFFu)*w01 + ((c11>>16)&0xFFu)*w11 + 128u) >> 8;
                    drow[x] = pack_rgb565(r, g, b);
                }
            } else if (is_premul) {
                for (int x = 0; x < phys_w; x++) {
                    int sx0 = x0_lut[x], sx1 = x1_lut[x];
                    uint32_t c00 = r0[sx0], c10 = r0[sx1], c01 = r1[sx0], c11 = r1[sx1];
                    if ((c00 | c10 | c01 | c11) == 0u) { drow[x] = 0; continue; }
                    uint32_t fx = fx_lut[x], ix = 256u - fx;
                    uint32_t w00 = (ix * iy) >> 8, w10 = (fx * iy) >> 8;
                    uint32_t w01 = (ix * fy) >> 8, w11 = 256u - w00 - w10 - w01;
                    uint32_t r = ((c00 & 0xFFu)*w00 + (c10 & 0xFFu)*w10 + (c01 & 0xFFu)*w01 + (c11 & 0xFFu)*w11 + 128u) >> 8;
                    uint32_t g = (((c00>>8)&0xFFu)*w00 + ((c10>>8)&0xFFu)*w10 + ((c01>>8)&0xFFu)*w01 + ((c11>>8)&0xFFu)*w11 + 128u) >> 8;
                    uint32_t b = (((c00>>16)&0xFFu)*w00 + ((c10>>16)&0xFFu)*w10 + ((c01>>16)&0xFFu)*w01 + ((c11>>16)&0xFFu)*w11 + 128u) >> 8;
                    uint32_t a = (((c00>>24)&0xFFu)*w00 + ((c10>>24)&0xFFu)*w10 + ((c01>>24)&0xFFu)*w01 + ((c11>>24)&0xFFu)*w11 + 128u) >> 8;
                    drow[x] = pack_argb4444(r, g, b, a);
                }
            } else {
                for (int x = 0; x < phys_w; x++) {
                    int sx0 = x0_lut[x], sx1 = x1_lut[x];
                    uint32_t c00 = r0[sx0], c10 = r0[sx1], c01 = r1[sx0], c11 = r1[sx1];
                    uint32_t a00 = (c00>>24)&0xFFu, a10 = (c10>>24)&0xFFu, a01 = (c01>>24)&0xFFu, a11 = (c11>>24)&0xFFu;
                    if ((a00 | a10 | a01 | a11) == 0u) { drow[x] = 0; continue; }
                    uint32_t fx = fx_lut[x], ix = 256u - fx;
                    uint32_t w00 = (ix * iy) >> 8, w10 = (fx * iy) >> 8;
                    uint32_t w01 = (ix * fy) >> 8, w11 = 256u - w00 - w10 - w01;
                    uint32_t wa00 = w00*a00, wa10 = w10*a10, wa01 = w01*a01, wa11 = w11*a11;
                    uint32_t r = ((c00&0xFFu)*wa00 + (c10&0xFFu)*wa10 + (c01&0xFFu)*wa01 + (c11&0xFFu)*wa11 + 32768u) >> 16;
                    uint32_t g = (((c00>>8)&0xFFu)*wa00 + ((c10>>8)&0xFFu)*wa10 + ((c01>>8)&0xFFu)*wa01 + ((c11>>8)&0xFFu)*wa11 + 32768u) >> 16;
                    uint32_t b = (((c00>>16)&0xFFu)*wa00 + ((c10>>16)&0xFFu)*wa10 + ((c01>>16)&0xFFu)*wa01 + ((c11>>16)&0xFFu)*wa11 + 32768u) >> 16;
                    uint32_t a = (wa00 + wa10 + wa01 + wa11 + 128u) >> 8;
                    drow[x] = pack_argb4444(r, g, b, a);
                }
            }
        }
        free(x0_lut); free(x1_lut); free(fx_lut);
    }

    uint16_t* row_lo = NULL;
    uint16_t* row_hi = NULL;
    if (!opaque) {
        row_lo = (uint16_t*)malloc((size_t)phys_h * sizeof(uint16_t));
        row_hi = (uint16_t*)malloc((size_t)phys_h * sizeof(uint16_t));
        if (row_lo && row_hi) {
            for (int y = 0; y < phys_h; y++) {
                const uint16_t* row = dst + y * phys_w;
                int lo = 0; while (lo < phys_w && row[lo] == 0) lo++;
                int hi = phys_w; while (hi > lo && row[hi - 1] == 0) hi--;
                row_lo[y] = (uint16_t)lo;
                row_hi[y] = (uint16_t)hi;
            }
        }
    }

    uint16_t* rle = (uint16_t*)malloc((size_t)(total_px + total_px / 8u + 32u) * sizeof(uint16_t));
    int use_rle = 0;
    uint32_t rle_words = 0;
    if (rle) {
        rle_words = mtex_rle16_encode(dst, total_px, rle);
        if (rle_words * 10u < total_px * 9u) use_rle = 1;
    }

    MtexHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = MTEX_MAGIC;
    hdr.log_w = (uint16_t)log_w;
    hdr.log_h = (uint16_t)log_h;
    hdr.phys_w = (uint16_t)phys_w;
    hdr.phys_h = (uint16_t)phys_h;
    hdr.fmt = opaque ? MTEX_FMT_RGB565 : MTEX_FMT_ARGB4444;
    hdr.flags = (uint8_t)(((!opaque && row_lo && row_hi) ? MTEX_FLAG_ROW_BOUNDS : 0u) | (use_rle ? MTEX_FLAG_RLE16 : 0u));
    hdr.data_bytes = use_rle ? (rle_words * 2u) : (total_px * 2u);

    char tmp_path[1100];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", out_path);
    FILE* f = fopen(tmp_path, "wb");
    int ok = 0;
    if (f) {
        ok = (fwrite(&hdr, sizeof(hdr), 1, f) == 1);
        if (ok) {
            const void* payload = use_rle ? (const void*)rle : (const void*)dst;
            ok = (fwrite(payload, 1, hdr.data_bytes, f) == hdr.data_bytes);
        }
        if (ok && (hdr.flags & MTEX_FLAG_ROW_BOUNDS)) {
            ok = (fwrite(row_lo, sizeof(uint16_t), (size_t)phys_h, f) == (size_t)phys_h) &&
                 (fwrite(row_hi, sizeof(uint16_t), (size_t)phys_h, f) == (size_t)phys_h);
        }
        fclose(f);
        if (ok && rename(tmp_path, out_path) != 0) ok = 0;
        if (!ok) unlink(tmp_path);
    }

    free(rle); free(row_lo); free(row_hi); free(dst);
    return ok ? 0 : -1;
}

/* ============================================================================
 * WAV 22.05 kHz mono in-place optimizer
 * ============================================================================ */
static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24); }
static void wr16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t* p, uint32_t v) { p[0]=v&0xFF; p[1]=(v>>8)&0xFF; p[2]=(v>>16)&0xFF; p[3]=(v>>24)&0xFF; }

static void optimize_wav(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 44 || sz > 16 * 1024 * 1024) { fclose(f); return; }
    fseek(f, 0, SEEK_SET);
    uint8_t* buf = (uint8_t*)malloc((size_t)sz);
    if (!buf) { fclose(f); return; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return; }
    fclose(f);

    if (memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) { free(buf); return; }
    int ch = 0, sr = 0, bps = 0, fmt_ok = 0;
    const uint8_t* data_ptr = NULL;
    uint32_t data_sz = 0;
    long pos = 12;
    while (pos + 8 <= sz) {
        uint32_t csz = rd32(buf + pos + 4);
        if (pos + 8 + (long)csz > sz) break;
        if (memcmp(buf + pos, "fmt ", 4) == 0 && csz >= 16) {
            if (rd16(buf + pos + 8) == 1) {
                ch = rd16(buf + pos + 10);
                sr = (int)rd32(buf + pos + 12);
                bps = rd16(buf + pos + 22);
                fmt_ok = 1;
            }
        } else if (memcmp(buf + pos, "data", 4) == 0) {
            data_ptr = buf + pos + 8;
            data_sz = csz;
            break;
        }
        pos += 8 + (long)csz + (csz & 1);
    }
    if (!fmt_ok || !data_ptr || data_sz == 0 || (ch != 1 && ch != 2) || (bps != 8 && bps != 16)) { free(buf); return; }
    if (ch == 1 && sr <= 22050 && bps == 16) { free(buf); return; } /* already optimal */

    int total_samples = (bps == 8) ? (int)data_sz : (int)(data_sz / 2);
    int frames = total_samples / ch;
    int16_t* pcm = (int16_t*)malloc((size_t)total_samples * sizeof(int16_t));
    if (!pcm) { free(buf); return; }
    if (bps == 8) {
        for (int i = 0; i < total_samples; i++) pcm[i] = (int16_t)(((int)data_ptr[i] - 128) << 8);
    } else {
        memcpy(pcm, data_ptr, (size_t)total_samples * sizeof(int16_t));
    }

    int out_sr = (sr > 22050) ? 22050 : sr;
    int out_frames;
    int16_t* out_pcm = NULL;
    if (sr == 44100 && out_sr == 22050) {
        out_frames = (frames + 1) >> 1;
        out_pcm = (int16_t*)malloc((size_t)out_frames * sizeof(int16_t));
        if (out_pcm) {
            for (int i = 0; i < out_frames; i++) {
                int s0 = i * 2, s1 = (s0 + 1 < frames) ? (s0 + 1) : s0;
                if (ch == 2) {
                    int32_t sum = pcm[s0*2] + pcm[s0*2+1] + pcm[s1*2] + pcm[s1*2+1];
                    out_pcm[i] = (int16_t)((sum + 2) >> 2);
                } else {
                    out_pcm[i] = (int16_t)((pcm[s0] + pcm[s1] + 1) >> 1);
                }
            }
        }
    } else {
        out_frames = (int)(((int64_t)frames * out_sr + (sr >> 1)) / sr);
        if (out_frames < 1) out_frames = 1;
        out_pcm = (int16_t*)malloc((size_t)out_frames * sizeof(int16_t));
        if (out_pcm) {
            double ratio = (double)sr / (double)out_sr;
            for (int i = 0; i < out_frames; i++) {
                double p0 = i * ratio;
                int i0 = (int)p0; if (i0 >= frames) i0 = frames - 1;
                int i1 = (i0 + 1 < frames) ? (i0 + 1) : i0;
                double fr = p0 - i0;
                int32_t v0 = (ch == 2) ? ((pcm[i0*2] + pcm[i0*2+1]) >> 1) : pcm[i0];
                int32_t v1 = (ch == 2) ? ((pcm[i1*2] + pcm[i1*2+1]) >> 1) : pcm[i1];
                out_pcm[i] = (int16_t)(v0 + (int32_t)((v1 - v0) * fr));
            }
        }
    }
    free(pcm);
    free(buf);
    if (!out_pcm) return;

    uint32_t out_data_sz = (uint32_t)out_frames * 2u;
    uint8_t hdr[44];
    memcpy(hdr + 0, "RIFF", 4); wr32(hdr + 4, 36u + out_data_sz);
    memcpy(hdr + 8, "WAVEfmt ", 8); wr32(hdr + 16, 16u);
    wr16(hdr + 20, 1u); wr16(hdr + 22, 1u); wr32(hdr + 24, (uint32_t)out_sr);
    wr32(hdr + 28, (uint32_t)out_sr * 2u); wr16(hdr + 32, 2u); wr16(hdr + 34, 16u);
    memcpy(hdr + 36, "data", 4); wr32(hdr + 40, out_data_sz);

    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE* wf = fopen(tmp, "wb");
    if (wf) {
        if (fwrite(hdr, 1, 44, wf) == 44 && fwrite(out_pcm, 1, out_data_sz, wf) == out_data_sz) {
            fclose(wf);
            rename(tmp, path);
        } else {
            fclose(wf);
            unlink(tmp);
        }
    }
    free(out_pcm);
}

/* ============================================================================
 * Recursive file collector & task executor
 * ============================================================================ */
typedef struct {
    char* path;
    char* rel;
    int is_wav;
    int consumed;
} FileItem;

static FileItem* s_files = NULL;
static int s_file_cnt = 0, s_file_cap = 0;

static int has_ext(const char* s, const char* ext) {
    size_t ls = strlen(s), le = strlen(ext);
    return ls >= le && strcasecmp(s + ls - le, ext) == 0;
}

static void add_file(const char* full, const char* rel, int is_wav) {
    if (s_file_cnt == s_file_cap) {
        s_file_cap = s_file_cap ? s_file_cap * 2 : 512;
        s_files = (FileItem*)realloc(s_files, (size_t)s_file_cap * sizeof(FileItem));
    }
    s_files[s_file_cnt].path = strdup(full);
    s_files[s_file_cnt].rel = strdup(rel);
    s_files[s_file_cnt].is_wav = is_wav;
    s_files[s_file_cnt].consumed = 0;
    s_file_cnt++;
}

static void scan_dir(const char* root, const char* rel_prefix) {
    char dir_path[1024];
    if (rel_prefix[0]) snprintf(dir_path, sizeof(dir_path), "%s/%s", root, rel_prefix);
    else snprintf(dir_path, sizeof(dir_path), "%s", root);

    DIR* d = opendir(dir_path);
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.' && (e->d_name[1] == '\0' || (e->d_name[1] == '.' && e->d_name[2] == '\0'))) continue;
        char full[1024], rel[1024];
        snprintf(full, sizeof(full), "%s/%s", dir_path, e->d_name);
        if (rel_prefix[0]) snprintf(rel, sizeof(rel), "%s/%s", rel_prefix, e->d_name);
        else snprintf(rel, sizeof(rel), "%s", e->d_name);

        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            /* Keep images/pc/, levels/pc/, and levels/ds/ untouched (LoadPCImage / LoadDSBackground custom scaling) */
            if (strcasestr(rel, "images/pc") != NULL ||
                strcasestr(rel, "levels/pc") != NULL ||
                strcasestr(rel, "levels/ds") != NULL) continue;
            scan_dir(root, rel);
        } else if (S_ISREG(st.st_mode)) {
            if (has_ext(e->d_name, ".wav")) {
                add_file(full, rel, 1);
            } else if (has_ext(e->d_name, ".png") || has_ext(e->d_name, ".jpg") || has_ext(e->d_name, ".jpeg") || has_ext(e->d_name, ".gif")) {
                add_file(full, rel, 0);
            }
        }
    }
    closedir(d);
}

static int find_alpha_index(int color_idx) {
    const char* rel = s_files[color_idx].rel;
    const char* slash = strrchr(rel, '/');
    const char* base = slash ? (slash + 1) : rel;
    size_t dir_len = slash ? (size_t)(slash - rel + 1) : 0;
    const char* dot = strrchr(base, '.');
    if (!dot) return -1;
    size_t stem_len = (size_t)(dot - base);
    if (stem_len == 0 || base[0] == '_' || base[stem_len - 1] == '_') return -1;

    char cand1[512], cand2[512];
    snprintf(cand1, sizeof(cand1), "%.*s_%.*s.", (int)dir_len, rel, (int)stem_len, base);
    snprintf(cand2, sizeof(cand2), "%.*s%.*s_.", (int)dir_len, rel, (int)stem_len, base);
    size_t l1 = strlen(cand1), l2 = strlen(cand2);
    for (int j = 0; j < s_file_cnt; j++) {
        if (j == color_idx || s_files[j].is_wav || s_files[j].consumed) continue;
        if (strncasecmp(s_files[j].rel, cand1, l1) == 0 || strncasecmp(s_files[j].rel, cand2, l2) == 0) {
            return j;
        }
    }
    return -1;
}

static int is_mask_only_name(const char* rel) {
    const char* slash = strrchr(rel, '/');
    const char* base = slash ? (slash + 1) : rel;
    const char* dot = strrchr(base, '.');
    if (!dot || dot == base) return 0;
    return (base[0] == '_' || dot[-1] == '_');
}

static void make_mtex_path(const char* src, char* out, size_t out_sz) {
    const char* dot = strrchr(src, '.');
    size_t stem = dot ? (size_t)(dot - src) : strlen(src);
    if (stem + 6 > out_sz) stem = out_sz - 6;
    memcpy(out, src, stem);
    memcpy(out + stem, ".mtex", 6);
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "Usage: %s <ContentDir>\n", argv[0]); return 1; }
    const char* root = argv[1];

    fb_init();
    fb_draw_progress(0, 1, "ANALIZANDO ASSETS...");

    load_premultiplied_list(root);
    scan_dir(root, "");

    /* Pass 1: convert all WAVs and color (+ paired alpha) images */
    int done = 0;
    int total = s_file_cnt;
    if (total < 1) total = 1;

    for (int i = 0; i < s_file_cnt; i++) {
        if (s_files[i].consumed) continue;
        if (s_files[i].is_wav) {
            optimize_wav(s_files[i].path);
            s_files[i].consumed = 1;
            done++;
            if ((done & 7) == 0 || done == total) fb_draw_progress(done, total, "OPTIMIZANDO SONIDOS...");
            continue;
        }
        /* Skip mask-named files in pass 1 so their color partner can pair with them first */
        if (is_mask_only_name(s_files[i].rel)) continue;

        int alpha_idx = find_alpha_index(i);
        int w = 0, h = 0, comp = 0;
        unsigned char* img = stbi_load(s_files[i].path, &w, &h, &comp, 4);
        if (img && w > 0 && h > 0) {
            uint32_t* rgba = (uint32_t*)img;
            int is_premul = is_premul_rel(s_files[i].rel);
            int paired_ok = 0;
            if (alpha_idx >= 0) {
                int aw = 0, ah = 0, ac = 0;
                unsigned char* mask = stbi_load(s_files[alpha_idx].path, &aw, &ah, &ac, 1);
                if (mask) {
                    if (aw == w && ah == h) {
                        int n = w * h;
                        for (int k = 0; k < n; k++) rgba[k] = (rgba[k] & 0x00FFFFFFu) | ((uint32_t)mask[k] << 24);
                        is_premul = 0;
                        paired_ok = 1;
                    }
                    stbi_image_free(mask);
                }
            }
            int is_font = (strcasestr(s_files[i].rel, "fonts/") != NULL || strcasestr(s_files[i].rel, "/fonts/") != NULL);
            char out_path[1100];
            make_mtex_path(s_files[i].path, out_path, sizeof(out_path));
            if (write_mtex_from_rgba(out_path, w, h, rgba, is_premul, !is_font) == 0) {
                unlink(s_files[i].path);
                if (paired_ok && alpha_idx >= 0) {
                    unlink(s_files[alpha_idx].path);
                    s_files[alpha_idx].consumed = 1;
                    done++;
                }
            }
            stbi_image_free(img);
        }
        s_files[i].consumed = 1;
        done++;
        if ((done & 3) == 0 || done == total) fb_draw_progress(done, total, "OPTIMIZANDO TEXTURAS...");
    }

    /* Pass 2: remaining mask-only files (bitmap fonts & standalone masks, full native res!) */
    for (int i = 0; i < s_file_cnt; i++) {
        if (s_files[i].consumed || s_files[i].is_wav) continue;
        int w = 0, h = 0, comp = 0;
        unsigned char* mask = stbi_load(s_files[i].path, &w, &h, &comp, 1);
        if (mask && w > 0 && h > 0) {
            int n = w * h;
            uint32_t* rgba = (uint32_t*)malloc((size_t)n * sizeof(uint32_t));
            if (rgba) {
                for (int k = 0; k < n; k++) rgba[k] = ((uint32_t)mask[k] << 24) | 0x00FFFFFFu;
                char out_path[1100];
                make_mtex_path(s_files[i].path, out_path, sizeof(out_path));
                if (write_mtex_from_rgba(out_path, w, h, rgba, 0, 0) == 0) {
                    unlink(s_files[i].path);
                }
                free(rgba);
            }
            stbi_image_free(mask);
        }
        s_files[i].consumed = 1;
        done++;
        if ((done & 3) == 0 || done == total) fb_draw_progress(done, total, "OPTIMIZANDO FUENTES...");
    }

    /* Write completion marker */
    char marker[1100];
    snprintf(marker, sizeof(marker), "%s/.miyoo_opt_v1", root);
    FILE* mf = fopen(marker, "w");
    if (mf) { fputs("MTX1_OPT_V1\n", mf); fclose(mf); }
    sync();

    fb_draw_progress(total, total, "LISTO - INICIANDO PEGGLE...");
    usleep(300000);
    fb_shutdown();
    return 0;
}
