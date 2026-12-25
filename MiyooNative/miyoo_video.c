#define _GNU_SOURCE
#include "peggle_miyoo.h"
#include "mtex_format.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define USE_NEON 1
#else
#define USE_NEON 0
#endif

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_PSD
#define STBI_NO_TGA
#include "third_party/stb_image.h"

#define SCREEN_W 640
#define SCREEN_H 480
#define MAX_TEXTURES 2048

typedef enum {
    TEX_FMT_NONE = 0,
    TEX_FMT_RGB565 = 1,
    TEX_FMT_ARGB4444 = 2 /* premultiplied 4:4:4:4 (A<<12 | R<<8 | G<<4 | B) */
} TexFormat;

typedef struct {
    int used;
    int log_w;
    int log_h;
    int phys_w;
    int phys_h;
    TexFormat fmt;
    uint16_t* data;
    uint16_t* row_lo; /* first non-zero pixel x per row (alpha_rows) */
    uint16_t* row_hi; /* exclusive last non-zero pixel x per row */
    int is_rt;
} MiyooTex;

static MiyooTex s_tex[MAX_TEXTURES];
static pthread_mutex_t s_tex_mtx = PTHREAD_MUTEX_INITIALIZER;

/* Framebuffer & Core 1 presenter state */
static int s_fb_fd = -1;
static struct fb_var_screeninfo s_vinfo;
static struct fb_fix_screeninfo s_finfo;
static uint8_t* s_fb_map = NULL;
static size_t s_fb_map_size = 0;
static int s_fb_w = SCREEN_W;
static int s_fb_h = SCREEN_H;
static int s_fb_stride_px = SCREEN_W;
static int s_fb_offset_x = 0;
static int s_fb_offset_y = 0;
static int s_fb_pages = 1;
static int s_fb_cur_page = 0;

/* Persistent draw backbuffer (PreserveContents) + double present copy buffers (zero stall!) */
static uint16_t* s_backbuf = NULL;
static uint16_t* s_pres_copy[2] = { NULL, NULL };
static int s_bound_rt = 0;

/* Active clip rect in current render target pixel coords */
static int s_clip_enabled = 0;
static int s_clip_x0 = 0, s_clip_y0 = 0, s_clip_x1 = SCREEN_W, s_clip_y1 = SCREEN_H;

/* Frame profiling counters (enabled only when PEGGLE_DEBUG=1) */
static int s_prof_enabled = 0;
static uint64_t s_prof_sprite_ns = 0, s_prof_tritex_ns = 0, s_prof_tricol_ns = 0, s_prof_clear_ns = 0;
static uint32_t s_prof_sprite_calls = 0, s_prof_tritex_calls = 0, s_prof_tricol_calls = 0, s_prof_quad_fast = 0;
static uint32_t s_prof_1to1_calls = 0;
static uint64_t s_prof_sprite_px = 0;
static uint32_t s_prof_frames = 0;

static inline uint64_t prof_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

/* Core 1 presenter thread (double-buffered copy queue -> near-zero Core 0 wait!) */
static pthread_t s_pres_thread;
static pthread_mutex_t s_pres_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_pres_cond = PTHREAD_COND_INITIALIZER;
static int s_pres_running = 0;
static int s_pres_latest_idx = -1;
static volatile int s_pres_active_idx = -1;
static volatile int s_pres_cpu_busy = 0;
static int s_pres_write_idx = 0;

/* Core 1 lock-free dual-core scanline worker (spin-yield + cond fallback) */
typedef struct {
    const MiyooTex* t;
    uint16_t* dst;
    int tw, is4444;
    int x0, x1, y0, y1;
    int32_t start_u, step_u, cur_v, step_v;
    uint32_t tr, tg, tb, ta, tr5, tg5, tb5, fade5, inv_fade5;
    int no_tint, additive, uniform_fade, is_1to1;
} SpriteJob;

typedef struct {
    const MiyooTex* t;
    uint16_t* dst;
    int tw, is4444;
    int cx0, cx1;
    int y0, y1;
    MiyooVert v0, v1, v2;
    float total_h, u0, v0_, du_dx, du_dy, dv_dx, dv_dy;
    int32_t step_u, step_v;
    uint32_t tr, tg, tb, ta, tr5, tg5, tb5, inv_fade5;
    int no_tint, additive, uniform_fade;
} TriTexJob;

static pthread_t s_rast_thread;
static pthread_mutex_t s_rast_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_rast_cond = PTHREAD_COND_INITIALIZER;
static SpriteJob s_rast_job;
static TriTexJob s_rast_tri_job;
static int s_rast_job_type = 0; /* 0 = sprite, 1 = tri_tex */
static volatile int s_rast_state = 0; /* 0=idle, 1=work ready, 2=sleeping, -1=exit */

static void draw_sprite_rows(const SpriteJob* j, int y_start, int y_end, int32_t v_start);
static void rasterize_tri_tex_rows(const TriTexJob* j, int y_start, int y_end);

static void* raster_worker_main(void* arg) {
    (void)arg;
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(1, &cpuset);
    pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuset);

    for (;;) {
        int spins = 0;
        int st;
        while ((st = __atomic_load_n(&s_rast_state, __ATOMIC_ACQUIRE)) == 0 || st == 2) {
            if (st == 0 && ++spins < 3000) {
                __asm__ __volatile__("yield" ::: "memory");
            } else {
                pthread_mutex_lock(&s_rast_mtx);
                int expected = 0;
                if (__atomic_load_n(&s_rast_state, __ATOMIC_ACQUIRE) == 2 ||
                    __atomic_compare_exchange_n(&s_rast_state, &expected, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                    while (__atomic_load_n(&s_rast_state, __ATOMIC_ACQUIRE) == 2) {
                        pthread_cond_wait(&s_rast_cond, &s_rast_mtx);
                    }
                }
                pthread_mutex_unlock(&s_rast_mtx);
                spins = 0;
            }
        }
        if (st < 0) break;
        if (st == 1) {
            if (s_rast_job_type == 0) {
                draw_sprite_rows(&s_rast_job, s_rast_job.y0, s_rast_job.y1, s_rast_job.cur_v);
            } else {
                rasterize_tri_tex_rows(&s_rast_tri_job, s_rast_tri_job.y0, s_rast_tri_job.y1);
            }
            __atomic_store_n(&s_rast_state, 0, __ATOMIC_RELEASE);
        }
    }
    return NULL;
}

static inline uint16_t pack_rgb565(uint32_t r, uint32_t g, uint32_t b) {
    uint32_t r5 = (r * 31u + 127u) / 255u;
    uint32_t g6 = (g * 63u + 127u) / 255u;
    uint32_t b5 = (b * 31u + 127u) / 255u;
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

static inline uint16_t pack_argb4444(uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    uint32_t a4 = (a * 15u + 127u) / 255u;
    uint32_t r4 = (r * 15u + 127u) / 255u;
    uint32_t g4 = (g * 15u + 127u) / 255u;
    uint32_t b4 = (b * 15u + 127u) / 255u;
    return (uint16_t)((a4 << 12) | (r4 << 8) | (g4 << 4) | b4);
}

/* Convert 12-bit RGB (from ARGB4444) to expanded 0x07E0F81F in registers (ZERO LUT!) */
static inline uint32_t argb4444_to_exp565(uint16_t px) {
    uint32_t r5 = ((px >> 7) & 0x1Eu) | ((px >> 11) & 1u);
    uint32_t g6 = ((px >> 2) & 0x3Cu) | ((px >> 6) & 3u);
    uint32_t b5 = ((px << 1) & 0x1Eu) | ((px >> 3) & 1u);
    return (g6 << 21) | (r5 << 11) | b5;
}

static inline uint16_t argb4444_to_rgb565(uint16_t px) {
    uint32_t r5 = ((px >> 7) & 0x1Eu) | ((px >> 11) & 1u);
    uint32_t g6 = ((px >> 2) & 0x3Cu) | ((px >> 6) & 3u);
    uint32_t b5 = ((px << 1) & 0x1Eu) | ((px >> 3) & 1u);
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

static const uint32_t s_inv5_lut[16] = { 32, 30, 28, 26, 24, 21, 19, 17, 15, 13, 11, 9, 6, 4, 2, 0 };

static inline uint16_t pack_exp565_nosat(uint32_t r) {
    r &= 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

static inline uint16_t sat_pack_exp565(uint32_t r) {
    if (r & 0x08010020u) {
        if (r & 0x00000020u) r = (r & ~0x0000003Fu) | 0x0000001Fu;
        if (r & 0x00010000u) r = (r & ~0x0001F800u) | 0x0000F800u;
        if (r & 0x08000000u) r = (r & ~0x0FE00000u) | 0x07E00000u;
    }
    return (uint16_t)(r | (r >> 16));
}

/* Present RGB565 640x480 backbuffer to /dev/fb0 with 180-deg rotation in pure NEON */
static void present_buffer_to_fb(const uint16_t* src) {
    if (!s_fb_map) return;

    int page = (s_fb_pages > 1) ? ((s_fb_cur_page + 1) % s_fb_pages) : 0;
    uint32_t* fb_base = (uint32_t*)(s_fb_map + (size_t)page * (size_t)s_fb_h * (size_t)s_finfo.line_length);

#if USE_NEON
    const uint8x8_t v_ff = vdup_n_u8(0xFF);
    const uint16x8_t v_m6 = vdupq_n_u16(0x3F);
    const uint16x8_t v_m5 = vdupq_n_u16(0x1F);
#endif
    for (int dy = 0; dy < SCREEN_H; dy++) {
        int dst_y = s_fb_offset_y + dy;
        int src_y = (SCREEN_H - 1) - dy;
        const uint16_t* srow = src + src_y * SCREEN_W;
        uint32_t* drow = fb_base + dst_y * s_fb_stride_px + s_fb_offset_x;

        int x = 0;
#if USE_NEON
        for (; x <= SCREEN_W - 8; x += 8) {
            uint16x8_t v = vld1q_u16(srow + (SCREEN_W - 8 - x));
            uint16x4_t lo = vrev64_u16(vget_high_u16(v));
            uint16x4_t hi = vrev64_u16(vget_low_u16(v));
            uint16x8_t rev = vcombine_u16(lo, hi);

            uint8x8_t r8 = vshl_n_u8(vmovn_u16(vshrq_n_u16(rev, 11)), 3);
            uint8x8_t g8 = vshl_n_u8(vmovn_u16(vandq_u16(vshrq_n_u16(rev, 5), v_m6)), 2);
            uint8x8_t b8 = vshl_n_u8(vmovn_u16(vandq_u16(rev, v_m5)), 3);

            uint8x8x4_t bgra;
            bgra.val[0] = b8;
            bgra.val[1] = g8;
            bgra.val[2] = r8;
            bgra.val[3] = v_ff;
            vst4_u8((uint8_t*)(drow + x), bgra);
        }
#endif
        for (; x < SCREEN_W; x++) {
            uint16_t px = srow[(SCREEN_W - 1) - x];
            uint32_t r = ((px >> 11) & 0x1Fu) << 3;
            uint32_t g = ((px >> 5) & 0x3Fu) << 2;
            uint32_t b = (px & 0x1Fu) << 3;
            drow[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }

    /* Release Core 1 and copy buffer BEFORE ioctl(FBIOPAN_DISPLAY) VSync sleep! */
    __atomic_store_n(&s_pres_cpu_busy, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_pres_active_idx, -1, __ATOMIC_RELEASE);

    if (s_fb_pages > 1) {
        s_vinfo.xoffset = 0;
        s_vinfo.yoffset = (uint32_t)(page * s_fb_h);
        ioctl(s_fb_fd, FBIOPAN_DISPLAY, &s_vinfo);
        s_fb_cur_page = page;
    }
}

static void* presenter_thread_main(void* arg) {
    (void)arg;
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(1, &cpuset);
    pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuset);

    for (;;) {
        pthread_mutex_lock(&s_pres_mtx);
        while (s_pres_running && s_pres_latest_idx < 0) {
            pthread_cond_wait(&s_pres_cond, &s_pres_mtx);
        }
        if (!s_pres_running) {
            pthread_mutex_unlock(&s_pres_mtx);
            break;
        }
        int idx = s_pres_latest_idx;
        s_pres_latest_idx = -1;
        __atomic_store_n(&s_pres_active_idx, idx, __ATOMIC_RELEASE);
        __atomic_store_n(&s_pres_cpu_busy, 1, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&s_pres_mtx);

        present_buffer_to_fb(s_pres_copy[idx]);

        /* Ensure cleared even if s_fb_map was NULL */
        __atomic_store_n(&s_pres_cpu_busy, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&s_pres_active_idx, -1, __ATOMIC_RELEASE);
    }
    return NULL;
}

int miyoo_video_init(void) {
    memset(s_tex, 0, sizeof(s_tex));
    s_prof_enabled = (getenv("PEGGLE_DEBUG") != NULL && strcmp(getenv("PEGGLE_DEBUG"), "1") == 0);

    s_backbuf = (uint16_t*)calloc(SCREEN_W * SCREEN_H, sizeof(uint16_t));
    s_pres_copy[0] = (uint16_t*)calloc(SCREEN_W * SCREEN_H, sizeof(uint16_t));
    s_pres_copy[1] = (uint16_t*)calloc(SCREEN_W * SCREEN_H, sizeof(uint16_t));
    if (!s_backbuf || !s_pres_copy[0] || !s_pres_copy[1]) return -1;

    s_fb_fd = open("/dev/fb0", O_RDWR);
    if (s_fb_fd >= 0) {
        if (ioctl(s_fb_fd, FBIOGET_VSCREENINFO, &s_vinfo) == 0 &&
            ioctl(s_fb_fd, FBIOGET_FSCREENINFO, &s_finfo) == 0) {
            s_fb_w = (int)s_vinfo.xres;
            s_fb_h = (int)s_vinfo.yres;
            s_fb_stride_px = (int)(s_finfo.line_length / 4);
            s_fb_offset_x = (s_fb_w > SCREEN_W) ? ((s_fb_w - SCREEN_W) / 2) : 0;
            s_fb_offset_y = (s_fb_h > SCREEN_H) ? ((s_fb_h - SCREEN_H) / 2) : 0;
            s_fb_pages = (s_fb_h > 0) ? ((int)s_vinfo.yres_virtual / s_fb_h) : 1;
            if (s_fb_pages < 1) s_fb_pages = 1;
            if (s_fb_pages > 3) s_fb_pages = 3;
            s_fb_map_size = (size_t)s_finfo.smem_len;
            s_fb_map = (uint8_t*)mmap(NULL, s_fb_map_size, PROT_READ | PROT_WRITE, MAP_SHARED, s_fb_fd, 0);
            if (s_fb_map == MAP_FAILED) {
                s_fb_map = NULL;
            } else {
                memset(s_fb_map, 0, s_fb_map_size);
            }
        }
    }

    s_pres_running = 1;
    s_pres_latest_idx = -1;
    s_pres_active_idx = -1;
    pthread_create(&s_pres_thread, NULL, presenter_thread_main, NULL);
    __atomic_store_n(&s_rast_state, 0, __ATOMIC_RELEASE);
    pthread_create(&s_rast_thread, NULL, raster_worker_main, NULL);
    return 0;
}

void miyoo_video_shutdown(void) {
    if (s_pres_running) {
        pthread_mutex_lock(&s_rast_mtx);
        __atomic_store_n(&s_rast_state, -1, __ATOMIC_RELEASE);
        pthread_cond_signal(&s_rast_cond);
        pthread_mutex_unlock(&s_rast_mtx);
        pthread_join(s_rast_thread, NULL);

        pthread_mutex_lock(&s_pres_mtx);
        s_pres_running = 0;
        pthread_cond_signal(&s_pres_cond);
        pthread_mutex_unlock(&s_pres_mtx);
        pthread_join(s_pres_thread, NULL);
    }

    for (int i = 1; i < MAX_TEXTURES; i++) {
        if (s_tex[i].used) {
            free(s_tex[i].data);
            free(s_tex[i].row_lo);
            free(s_tex[i].row_hi);
            memset(&s_tex[i], 0, sizeof(MiyooTex));
        }
    }

    free(s_backbuf); s_backbuf = NULL;
    free(s_pres_copy[0]); s_pres_copy[0] = NULL;
    free(s_pres_copy[1]); s_pres_copy[1] = NULL;

    if (s_fb_map) {
        /* Clear all framebuffer pages on exit to prevent ghosting when returning to OnionOS */
        memset(s_fb_map, 0, s_fb_map_size);
        s_vinfo.xoffset = 0;
        s_vinfo.yoffset = 0;
        ioctl(s_fb_fd, FBIOPAN_DISPLAY, &s_vinfo);
        munmap(s_fb_map, s_fb_map_size);
        s_fb_map = NULL;
    }
    if (s_fb_fd >= 0) {
        close(s_fb_fd);
        s_fb_fd = -1;
    }
}

uint32_t* miyoo_decode_image(const uint8_t* data, int len, int* out_w, int* out_h) {
    if (!data || len <= 0 || !out_w || !out_h) return NULL;

    /* Support decoding pre-baked MTX1 (.mtex) blobs to logical-size RGBA32 (e.g. CharacterMgr eye masks) */
    if (len >= (int)sizeof(MtexHeader)) {
        MtexHeader hdr;
        memcpy(&hdr, data, sizeof(hdr));
        if (hdr.magic == MTEX_MAGIC && hdr.log_w > 0 && hdr.log_h > 0 && hdr.phys_w > 0 && hdr.phys_h > 0) {
            if ((int)(sizeof(MtexHeader) + hdr.data_bytes) <= len) {
                uint32_t phys_px = (uint32_t)hdr.phys_w * (uint32_t)hdr.phys_h;
                uint16_t* p16 = (uint16_t*)malloc((size_t)phys_px * sizeof(uint16_t));
                if (!p16) return NULL;
                int ok = 0;
                const uint8_t* payload = data + sizeof(MtexHeader);
                if (hdr.flags & MTEX_FLAG_RLE16) {
                    if (hdr.data_bytes >= 2u && (hdr.data_bytes & 1u) == 0u) {
                        ok = (mtex_rle16_decode((const uint16_t*)payload, hdr.data_bytes >> 1, p16, phys_px) == 0);
                    }
                } else if (hdr.data_bytes == phys_px * 2u) {
                    memcpy(p16, payload, phys_px * 2u);
                    ok = 1;
                }
                if (!ok) { free(p16); return NULL; }

                int lw = hdr.log_w, lh = hdr.log_h, pw = hdr.phys_w, ph = hdr.phys_h;
                uint32_t* out = (uint32_t*)malloc((size_t)lw * (size_t)lh * sizeof(uint32_t));
                if (!out) { free(p16); return NULL; }

                int is565 = (hdr.fmt == MTEX_FMT_RGB565);
                for (int y = 0; y < lh; y++) {
                    int sy = (ph == lh) ? y : ((y * ph) / lh);
                    const uint16_t* srow = p16 + sy * pw;
                    uint32_t* drow = out + y * lw;
                    for (int x = 0; x < lw; x++) {
                        int sx = (pw == lw) ? x : ((x * pw) / lw);
                        uint16_t px = srow[sx];
                        if (is565) {
                            uint32_t r = ((px >> 11) & 0x1Fu); r = (r << 3) | (r >> 2);
                            uint32_t g = ((px >> 5) & 0x3Fu);  g = (g << 2) | (g >> 4);
                            uint32_t b = (px & 0x1Fu);         b = (b << 3) | (b >> 2);
                            drow[x] = 0xFF000000u | (b << 16) | (g << 8) | r;
                        } else {
                            uint32_t a = ((px >> 12) & 0xFu) * 17u;
                            uint32_t r = ((px >> 8) & 0xFu) * 17u;
                            uint32_t g = ((px >> 4) & 0xFu) * 17u;
                            uint32_t b = (px & 0xFu) * 17u;
                            drow[x] = (a << 24) | (b << 16) | (g << 8) | r;
                        }
                    }
                }
                free(p16);
                *out_w = lw;
                *out_h = lh;
                return out;
            }
        }
    }

    int w = 0, h = 0, comp = 0;
    unsigned char* img = stbi_load_from_memory(data, len, &w, &h, &comp, 4);
    if (!img) return NULL;
    *out_w = w;
    *out_h = h;
    return (uint32_t*)img;
}

void miyoo_free_decoded(uint32_t* pixels) {
    if (pixels) stbi_image_free(pixels);
}

static void build_alpha_rows(MiyooTex* t) {
    free(t->row_lo); t->row_lo = NULL;
    free(t->row_hi); t->row_hi = NULL;
    if (t->fmt != TEX_FMT_ARGB4444 || !t->data || t->phys_h <= 0) return;

    t->row_lo = (uint16_t*)malloc((size_t)t->phys_h * sizeof(uint16_t));
    t->row_hi = (uint16_t*)malloc((size_t)t->phys_h * sizeof(uint16_t));
    if (!t->row_lo || !t->row_hi) {
        free(t->row_lo); free(t->row_hi);
        t->row_lo = t->row_hi = NULL;
        return;
    }
    for (int y = 0; y < t->phys_h; y++) {
        const uint16_t* row = t->data + y * t->phys_w;
        int lo = 0;
        while (lo < t->phys_w && row[lo] == 0) lo++;
        int hi = t->phys_w;
        while (hi > lo && row[hi - 1] == 0) hi--;
        t->row_lo[y] = (uint16_t)lo;
        t->row_hi[y] = (uint16_t)hi;
    }
}

static void upload_tex_pixels_sized(MiyooTex* t, int src_w, int src_h, int log_w, int log_h, int phys_w, int phys_h, const uint32_t* rgba, int is_premultiplied) {
    if (phys_w < 1) phys_w = 1;
    if (phys_h < 1) phys_h = 1;

    int opaque = 1;
    int total_src = src_w * src_h;
    for (int i = 0; i < total_src; i++) {
        if ((rgba[i] >> 24) < 252u) { opaque = 0; break; }
    }

    uint16_t* dst = (uint16_t*)malloc((size_t)phys_w * (size_t)phys_h * sizeof(uint16_t));
    if (!dst) return;

    if (phys_w == src_w && phys_h == src_h) {
        if (opaque) {
            for (int i = 0; i < total_src; i++) {
                uint32_t c = rgba[i];
                dst[i] = pack_rgb565(c & 0xFFu, (c >> 8) & 0xFFu, (c >> 16) & 0xFFu);
            }
        } else if (is_premultiplied) {
            for (int i = 0; i < total_src; i++) {
                uint32_t c = rgba[i];
                dst[i] = pack_argb4444(c & 0xFFu, (c >> 8) & 0xFFu, (c >> 16) & 0xFFu, (c >> 24) & 0xFFu);
            }
        } else {
            for (int i = 0; i < total_src; i++) {
                uint32_t c = rgba[i];
                uint32_t a = (c >> 24) & 0xFFu;
                if (a < 8u) { dst[i] = 0; continue; }
                uint32_t r = ((c & 0xFFu) * a + 128u) >> 8;
                uint32_t g = (((c >> 8) & 0xFFu) * a + 128u) >> 8;
                uint32_t b = (((c >> 16) & 0xFFu) * a + 128u) >> 8;
                dst[i] = pack_argb4444(r, g, b, a);
            }
        }
    } else {
        /* Smooth 2D 2x2 premultiplied bilinear downscaler (zero runtime FPS cost).
         * Eliminates jagged horizontal/edge aliasing on pegs, bricks, balls, and backgrounds. */
        int* x0_lut = (int*)malloc((size_t)phys_w * sizeof(int));
        int* x1_lut = (int*)malloc((size_t)phys_w * sizeof(int));
        uint16_t* fx_lut = (uint16_t*)malloc((size_t)phys_w * sizeof(uint16_t));
        if (!x0_lut || !x1_lut || !fx_lut) {
            free(x0_lut); free(x1_lut); free(fx_lut); free(dst);
            return;
        }
        float scale_x = (float)src_w / (float)phys_w;
        float scale_y = (float)src_h / (float)phys_h;
        for (int x = 0; x < phys_w; x++) {
            float fx_pos = ((float)x + 0.5f) * scale_x - 0.5f;
            if (fx_pos < 0.0f) fx_pos = 0.0f;
            int sx0 = (int)fx_pos;
            if (sx0 >= src_w - 1) { sx0 = src_w - 1; x0_lut[x] = sx0; x1_lut[x] = sx0; fx_lut[x] = 0; }
            else {
                x0_lut[x] = sx0;
                x1_lut[x] = sx0 + 1;
                fx_lut[x] = (uint16_t)((fx_pos - (float)sx0) * 256.0f + 0.5f);
                if (fx_lut[x] > 256u) fx_lut[x] = 256u;
            }
        }
        for (int y = 0; y < phys_h; y++) {
            float fy_pos = ((float)y + 0.5f) * scale_y - 0.5f;
            if (fy_pos < 0.0f) fy_pos = 0.0f;
            int sy0 = (int)fy_pos;
            int sy1;
            uint32_t fy;
            if (sy0 >= src_h - 1) { sy0 = src_h - 1; sy1 = sy0; fy = 0; }
            else {
                sy1 = sy0 + 1;
                fy = (uint32_t)((fy_pos - (float)sy0) * 256.0f + 0.5f);
                if (fy > 256u) fy = 256u;
            }
            uint32_t iy = 256u - fy;
            const uint32_t* r0 = rgba + sy0 * src_w;
            const uint32_t* r1 = rgba + sy1 * src_w;
            uint16_t* drow = dst + y * phys_w;

            if (opaque) {
                for (int x = 0; x < phys_w; x++) {
                    int sx0 = x0_lut[x], sx1 = x1_lut[x];
                    uint32_t fx = fx_lut[x], ix = 256u - fx;
                    uint32_t w00 = (ix * iy) >> 8, w10 = (fx * iy) >> 8;
                    uint32_t w01 = (ix * fy) >> 8, w11 = 256u - w00 - w10 - w01;
                    uint32_t c00 = r0[sx0], c10 = r0[sx1], c01 = r1[sx0], c11 = r1[sx1];
                    uint32_t r = ((c00 & 0xFFu) * w00 + (c10 & 0xFFu) * w10 + (c01 & 0xFFu) * w01 + (c11 & 0xFFu) * w11 + 128u) >> 8;
                    uint32_t g = (((c00 >> 8) & 0xFFu) * w00 + ((c10 >> 8) & 0xFFu) * w10 + ((c01 >> 8) & 0xFFu) * w01 + ((c11 >> 8) & 0xFFu) * w11 + 128u) >> 8;
                    uint32_t b = (((c00 >> 16) & 0xFFu) * w00 + ((c10 >> 16) & 0xFFu) * w10 + ((c01 >> 16) & 0xFFu) * w01 + ((c11 >> 16) & 0xFFu) * w11 + 128u) >> 8;
                    drow[x] = pack_rgb565(r, g, b);
                }
            } else if (is_premultiplied) {
                for (int x = 0; x < phys_w; x++) {
                    int sx0 = x0_lut[x], sx1 = x1_lut[x];
                    uint32_t c00 = r0[sx0], c10 = r0[sx1], c01 = r1[sx0], c11 = r1[sx1];
                    if ((c00 | c10 | c01 | c11) == 0u) { drow[x] = 0; continue; }
                    uint32_t fx = fx_lut[x], ix = 256u - fx;
                    uint32_t w00 = (ix * iy) >> 8, w10 = (fx * iy) >> 8;
                    uint32_t w01 = (ix * fy) >> 8, w11 = 256u - w00 - w10 - w01;
                    uint32_t r = ((c00 & 0xFFu) * w00 + (c10 & 0xFFu) * w10 + (c01 & 0xFFu) * w01 + (c11 & 0xFFu) * w11 + 128u) >> 8;
                    uint32_t g = (((c00 >> 8) & 0xFFu) * w00 + ((c10 >> 8) & 0xFFu) * w10 + ((c01 >> 8) & 0xFFu) * w01 + ((c11 >> 8) & 0xFFu) * w11 + 128u) >> 8;
                    uint32_t b = (((c00 >> 16) & 0xFFu) * w00 + ((c10 >> 16) & 0xFFu) * w10 + ((c01 >> 16) & 0xFFu) * w01 + ((c11 >> 16) & 0xFFu) * w11 + 128u) >> 8;
                    uint32_t a = (((c00 >> 24) & 0xFFu) * w00 + ((c10 >> 24) & 0xFFu) * w10 + ((c01 >> 24) & 0xFFu) * w01 + ((c11 >> 24) & 0xFFu) * w11 + 128u) >> 8;
                    drow[x] = pack_argb4444(r, g, b, a);
                }
            } else {
                for (int x = 0; x < phys_w; x++) {
                    int sx0 = x0_lut[x], sx1 = x1_lut[x];
                    uint32_t c00 = r0[sx0], c10 = r0[sx1], c01 = r1[sx0], c11 = r1[sx1];
                    uint32_t a00 = (c00 >> 24) & 0xFFu, a10 = (c10 >> 24) & 0xFFu;
                    uint32_t a01 = (c01 >> 24) & 0xFFu, a11 = (c11 >> 24) & 0xFFu;
                    if ((a00 | a10 | a01 | a11) == 0u) { drow[x] = 0; continue; }
                    uint32_t fx = fx_lut[x], ix = 256u - fx;
                    uint32_t w00 = (ix * iy) >> 8, w10 = (fx * iy) >> 8;
                    uint32_t w01 = (ix * fy) >> 8, w11 = 256u - w00 - w10 - w01;
                    /* Premultiply each tap before bilinear blending for halo-free anti-aliased edges */
                    uint32_t wa00 = w00 * a00, wa10 = w10 * a10, wa01 = w01 * a01, wa11 = w11 * a11;
                    uint32_t r = ((c00 & 0xFFu) * wa00 + (c10 & 0xFFu) * wa10 + (c01 & 0xFFu) * wa01 + (c11 & 0xFFu) * wa11 + 32768u) >> 16;
                    uint32_t g = (((c00 >> 8) & 0xFFu) * wa00 + ((c10 >> 8) & 0xFFu) * wa10 + ((c01 >> 8) & 0xFFu) * wa01 + ((c11 >> 8) & 0xFFu) * wa11 + 32768u) >> 16;
                    uint32_t b = (((c00 >> 16) & 0xFFu) * wa00 + ((c10 >> 16) & 0xFFu) * wa10 + ((c01 >> 16) & 0xFFu) * wa01 + ((c11 >> 16) & 0xFFu) * wa11 + 32768u) >> 16;
                    uint32_t a = (wa00 + wa10 + wa01 + wa11 + 128u) >> 8;
                    drow[x] = pack_argb4444(r, g, b, a);
                }
            }
        }
        free(x0_lut);
        free(x1_lut);
        free(fx_lut);
    }

    free(t->data);
    t->log_w = log_w;
    t->log_h = log_h;
    t->phys_w = phys_w;
    t->phys_h = phys_h;
    t->fmt = opaque ? TEX_FMT_RGB565 : TEX_FMT_ARGB4444;
    t->data = dst;
    build_alpha_rows(t);
}

static void upload_tex_pixels_ex(MiyooTex* t, int log_w, int log_h, const uint32_t* rgba, int is_premultiplied, int allow_downscale) {
    int phys_w = log_w;
    int phys_h = log_h;
    if (allow_downscale && log_w >= 16 && log_h >= 16) {
        phys_w = (log_w * 5 + 4) / 8;
        phys_h = (log_h * 5 + 4) / 8;
    }
    upload_tex_pixels_sized(t, log_w, log_h, log_w, log_h, phys_w, phys_h, rgba, is_premultiplied);
}

static void upload_tex_pixels(MiyooTex* t, int log_w, int log_h, const uint32_t* rgba, int allow_downscale) {
    upload_tex_pixels_ex(t, log_w, log_h, rgba, 1, allow_downscale);
}

int miyoo_tex_create(int log_w, int log_h, const uint32_t* rgba_premul, int allow_downscale) {
    if (log_w <= 0 || log_h <= 0) return 0;
    MiyooTex tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.used = 1;
    tmp.log_w = log_w;
    tmp.log_h = log_h;
    tmp.phys_w = log_w;
    tmp.phys_h = log_h;
    tmp.fmt = TEX_FMT_ARGB4444;
    if (rgba_premul) {
        upload_tex_pixels_ex(&tmp, log_w, log_h, rgba_premul, 1, allow_downscale);
    } else {
        tmp.data = (uint16_t*)calloc((size_t)log_w * (size_t)log_h, sizeof(uint16_t));
    }
    if (!tmp.data) return 0;

    pthread_mutex_lock(&s_tex_mtx);
    int id = 0;
    for (int i = 1; i < MAX_TEXTURES; i++) {
        if (!s_tex[i].used) {
            s_tex[i] = tmp;
            id = i;
            break;
        }
    }
    pthread_mutex_unlock(&s_tex_mtx);
    if (id == 0) {
        free(tmp.data);
        free(tmp.row_lo);
        free(tmp.row_hi);
    }
    return id;
}

/* Fast pre-baked .mtex native 16-bit texture loader (zero zlib/stb_image/downscale CPU!) */
static int load_mtex_into_tex(const char* path, MiyooTex* tmp, int* out_w, int* out_h) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    MtexHeader hdr;
    if (fread(&hdr, sizeof(hdr), 1, f) != 1 || hdr.magic != MTEX_MAGIC ||
        hdr.phys_w == 0 || hdr.phys_h == 0 || hdr.log_w == 0 || hdr.log_h == 0) {
        fclose(f);
        return 0;
    }
    uint32_t total_px = (uint32_t)hdr.phys_w * (uint32_t)hdr.phys_h;
    uint16_t* data = (uint16_t*)malloc((size_t)total_px * sizeof(uint16_t));
    if (!data) { fclose(f); return 0; }

    int ok = 0;
    if (hdr.flags & MTEX_FLAG_RLE16) {
        if (hdr.data_bytes >= 2u && (hdr.data_bytes & 1u) == 0u) {
            uint16_t* comp = (uint16_t*)malloc(hdr.data_bytes);
            if (comp) {
                if (fread(comp, 1, hdr.data_bytes, f) == hdr.data_bytes &&
                    mtex_rle16_decode(comp, hdr.data_bytes >> 1, data, total_px) == 0) {
                    ok = 1;
                }
                free(comp);
            }
        }
    } else {
        size_t need = (size_t)total_px * sizeof(uint16_t);
        if (hdr.data_bytes == need && fread(data, 1, need, f) == need) {
            ok = 1;
        }
    }
    if (!ok) { free(data); fclose(f); return 0; }

    memset(tmp, 0, sizeof(*tmp));
    tmp->used = 1;
    tmp->log_w = hdr.log_w;
    tmp->log_h = hdr.log_h;
    tmp->phys_w = hdr.phys_w;
    tmp->phys_h = hdr.phys_h;
    tmp->fmt = (hdr.fmt == MTEX_FMT_RGB565) ? TEX_FMT_RGB565 : TEX_FMT_ARGB4444;
    tmp->data = data;

    if ((hdr.flags & MTEX_FLAG_ROW_BOUNDS) && tmp->fmt == TEX_FMT_ARGB4444) {
        size_t rb_bytes = (size_t)hdr.phys_h * sizeof(uint16_t);
        tmp->row_lo = (uint16_t*)malloc(rb_bytes);
        tmp->row_hi = (uint16_t*)malloc(rb_bytes);
        if (tmp->row_lo && tmp->row_hi &&
            fread(tmp->row_lo, 1, rb_bytes, f) == rb_bytes &&
            fread(tmp->row_hi, 1, rb_bytes, f) == rb_bytes) {
            /* Pre-baked bounds loaded in 0 ms! */
        } else {
            free(tmp->row_lo); free(tmp->row_hi);
            tmp->row_lo = NULL; tmp->row_hi = NULL;
            build_alpha_rows(tmp);
        }
    } else {
        build_alpha_rows(tmp);
    }

    fclose(f);
    if (out_w) *out_w = hdr.log_w;
    if (out_h) *out_h = hdr.log_h;
    return 1;
}

static int path_is_mtex(const char* p) {
    if (!p) return 0;
    size_t len = strlen(p);
    return len >= 5 && strcasecmp(p + len - 5, ".mtex") == 0;
}

/* Direct native disk decode -> premultiply -> 5/8 downscale -> 16-bit texture (ZERO managed LOH!) */
int miyoo_tex_load_file(const char* color_path, const char* alpha_path, int is_premultiplied, int allow_downscale, int* out_w, int* out_h) {
    if ((!color_path || !color_path[0]) && (!alpha_path || !alpha_path[0])) return 0;

    /* Fast path: pre-baked .mtex native 16-bit texture (color or mask-only font) */
    const char* mtex_candidate = (color_path && color_path[0]) ? color_path : alpha_path;
    if (path_is_mtex(mtex_candidate)) {
        MiyooTex tmp;
        int mw = 0, mh = 0;
        if (load_mtex_into_tex(mtex_candidate, &tmp, &mw, &mh)) {
            pthread_mutex_lock(&s_tex_mtx);
            int id = 0;
            for (int i = 1; i < MAX_TEXTURES; i++) {
                if (!s_tex[i].used) { s_tex[i] = tmp; id = i; break; }
            }
            pthread_mutex_unlock(&s_tex_mtx);
            if (id == 0) { free(tmp.data); free(tmp.row_lo); free(tmp.row_hi); return 0; }
            if (out_w) *out_w = mw;
            if (out_h) *out_h = mh;
            return id;
        }
        return 0;
    }

    int w = 0, h = 0, comp = 0;
    uint32_t* rgba = NULL;
    int rgba_from_stbi = 0;

    if (color_path && color_path[0]) {
        unsigned char* img = stbi_load(color_path, &w, &h, &comp, 4);
        if (!img || w <= 0 || h <= 0) {
            if (img) stbi_image_free(img);
            return 0;
        }
        rgba = (uint32_t*)img;
        rgba_from_stbi = 1;
    } else {
        /* Mask-only texture (e.g. bitmap font): white RGB with mask red channel as alpha */
        unsigned char* mask = stbi_load(alpha_path, &w, &h, &comp, 1);
        if (!mask || w <= 0 || h <= 0) {
            if (mask) stbi_image_free(mask);
            return 0;
        }
        int n = w * h;
        rgba = (uint32_t*)malloc((size_t)n * sizeof(uint32_t));
        if (!rgba) { stbi_image_free(mask); return 0; }
        for (int i = 0; i < n; i++) {
            uint32_t a = mask[i];
            rgba[i] = (a << 24) | 0x00FFFFFFu;
        }
        stbi_image_free(mask);
        alpha_path = NULL;
        is_premultiplied = 0;
    }

    if (alpha_path && alpha_path[0]) {
        int aw = 0, ah = 0, acomp = 0;
        unsigned char* mask = stbi_load(alpha_path, &aw, &ah, &acomp, 1);
        if (mask) {
            if (aw == w && ah == h) {
                int n = w * h;
                for (int i = 0; i < n; i++) {
                    rgba[i] = (rgba[i] & 0x00FFFFFFu) | ((uint32_t)mask[i] << 24);
                }
            }
            stbi_image_free(mask);
        }
        is_premultiplied = 0;
    }

    MiyooTex tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.used = 1;
    upload_tex_pixels_ex(&tmp, w, h, rgba, is_premultiplied, allow_downscale);

    if (rgba_from_stbi) stbi_image_free(rgba);
    else free(rgba);

    if (!tmp.data) return 0;

    pthread_mutex_lock(&s_tex_mtx);
    int id = 0;
    for (int i = 1; i < MAX_TEXTURES; i++) {
        if (!s_tex[i].used) {
            s_tex[i] = tmp;
            id = i;
            break;
        }
    }
    pthread_mutex_unlock(&s_tex_mtx);

    if (id == 0) {
        free(tmp.data);
        free(tmp.row_lo);
        free(tmp.row_hi);
        return 0;
    }
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    return id;
}

/* Direct native disk decode -> single-pass scale to exact (phys_w, phys_h) with logical (log_w, log_h) */
int miyoo_tex_load_file_scaled(const char* color_path, const char* alpha_path, int is_premultiplied, int log_w, int log_h, int phys_w, int phys_h) {
    if ((!color_path || !color_path[0]) && (!alpha_path || !alpha_path[0])) return 0;
    int w = 0, h = 0, comp = 0;
    uint32_t* rgba = NULL;
    int rgba_from_stbi = 0;

    if (color_path && color_path[0]) {
        unsigned char* img = stbi_load(color_path, &w, &h, &comp, 4);
        if (!img || w <= 0 || h <= 0) {
            if (img) stbi_image_free(img);
            return 0;
        }
        rgba = (uint32_t*)img;
        rgba_from_stbi = 1;
    } else {
        unsigned char* mask = stbi_load(alpha_path, &w, &h, &comp, 1);
        if (!mask || w <= 0 || h <= 0) {
            if (mask) stbi_image_free(mask);
            return 0;
        }
        int n = w * h;
        rgba = (uint32_t*)malloc((size_t)n * sizeof(uint32_t));
        if (!rgba) { stbi_image_free(mask); return 0; }
        for (int i = 0; i < n; i++) rgba[i] = ((uint32_t)mask[i] << 24) | 0x00FFFFFFu;
        stbi_image_free(mask);
        alpha_path = NULL;
        is_premultiplied = 0;
    }

    if (alpha_path && alpha_path[0]) {
        int aw = 0, ah = 0, acomp = 0;
        unsigned char* mask = stbi_load(alpha_path, &aw, &ah, &acomp, 1);
        if (mask) {
            if (aw == w && ah == h) {
                int n = w * h;
                for (int i = 0; i < n; i++) rgba[i] = (rgba[i] & 0x00FFFFFFu) | ((uint32_t)mask[i] << 24);
            }
            stbi_image_free(mask);
        }
        is_premultiplied = 0;
    }

    if (log_w <= 0) log_w = w;
    if (log_h <= 0) log_h = h;
    if (phys_w <= 0) phys_w = (log_w >= 64 && log_h >= 64) ? ((log_w * 5 + 4) / 8) : log_w;
    if (phys_h <= 0) phys_h = (log_w >= 64 && log_h >= 64) ? ((log_h * 5 + 4) / 8) : log_h;

    MiyooTex tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.used = 1;
    upload_tex_pixels_sized(&tmp, w, h, log_w, log_h, phys_w, phys_h, rgba, is_premultiplied);

    if (rgba_from_stbi) stbi_image_free(rgba);
    else free(rgba);

    if (!tmp.data) return 0;

    pthread_mutex_lock(&s_tex_mtx);
    int id = 0;
    for (int i = 1; i < MAX_TEXTURES; i++) {
        if (!s_tex[i].used) {
            s_tex[i] = tmp;
            id = i;
            break;
        }
    }
    pthread_mutex_unlock(&s_tex_mtx);

    if (id == 0) {
        free(tmp.data);
        free(tmp.row_lo);
        free(tmp.row_hi);
        return 0;
    }
    return id;
}

void miyoo_tex_update(int handle, int log_w, int log_h, const uint32_t* rgba_premul) {
    if (handle <= 0 || handle >= MAX_TEXTURES || !s_tex[handle].used || !rgba_premul) return;
    upload_tex_pixels(&s_tex[handle], log_w, log_h, rgba_premul, 0);
}

void miyoo_tex_destroy(int handle) {
    if (handle <= 0 || handle >= MAX_TEXTURES) return;
    pthread_mutex_lock(&s_tex_mtx);
    if (!s_tex[handle].used) {
        pthread_mutex_unlock(&s_tex_mtx);
        return;
    }
    if (s_bound_rt == handle) s_bound_rt = 0;
    uint16_t* d = s_tex[handle].data;
    uint16_t* rl = s_tex[handle].row_lo;
    uint16_t* rh = s_tex[handle].row_hi;
    memset(&s_tex[handle], 0, sizeof(MiyooTex));
    pthread_mutex_unlock(&s_tex_mtx);
    free(d);
    free(rl);
    free(rh);
}

int miyoo_rt_create(int w, int h) {
    if (w <= 0 || h <= 0) return 0;
    uint16_t* buf = (uint16_t*)calloc((size_t)w * (size_t)h, sizeof(uint16_t));
    if (!buf) return 0;
    pthread_mutex_lock(&s_tex_mtx);
    int id = 0;
    for (int i = 1; i < MAX_TEXTURES; i++) {
        if (!s_tex[i].used) {
            s_tex[i].used = 1;
            s_tex[i].is_rt = 1;
            s_tex[i].log_w = w;
            s_tex[i].log_h = h;
            s_tex[i].phys_w = w;
            s_tex[i].phys_h = h;
            s_tex[i].fmt = TEX_FMT_ARGB4444;
            s_tex[i].data = buf;
            id = i;
            break;
        }
    }
    pthread_mutex_unlock(&s_tex_mtx);
    if (id == 0) free(buf);
    return id;
}

void miyoo_rt_destroy(int handle) { miyoo_tex_destroy(handle); }

void miyoo_rt_bind(int handle) {
    if (handle > 0 && handle < MAX_TEXTURES && s_tex[handle].used && s_tex[handle].is_rt) {
        s_bound_rt = handle;
    } else {
        s_bound_rt = 0;
    }
    s_clip_enabled = 0;
}

static inline void get_target(uint16_t** out_buf, int* out_w, int* out_h, int* out_is_argb4444) {
    if (s_bound_rt > 0 && s_tex[s_bound_rt].used && s_tex[s_bound_rt].data) {
        *out_buf = s_tex[s_bound_rt].data;
        *out_w = s_tex[s_bound_rt].phys_w;
        *out_h = s_tex[s_bound_rt].phys_h;
        *out_is_argb4444 = 1;
    } else {
        *out_buf = s_backbuf;
        *out_w = SCREEN_W;
        *out_h = SCREEN_H;
        *out_is_argb4444 = 0;
    }
}

static inline void get_clip(int tw, int th, int* cx0, int* cy0, int* cx1, int* cy1) {
    int x0 = 0, y0 = 0, x1 = tw, y1 = th;
    if (s_clip_enabled) {
        if (s_clip_x0 > x0) x0 = s_clip_x0;
        if (s_clip_y0 > y0) y0 = s_clip_y0;
        if (s_clip_x1 < x1) x1 = s_clip_x1;
        if (s_clip_y1 < y1) y1 = s_clip_y1;
    }
    *cx0 = x0; *cy0 = y0; *cx1 = x1; *cy1 = y1;
}

void miyoo_set_clip(int enabled, int x, int y, int w, int h) {
    s_clip_enabled = enabled;
    if (enabled) {
        s_clip_x0 = x; s_clip_y0 = y;
        s_clip_x1 = x + w; s_clip_y1 = y + h;
    }
}

void miyoo_clear(uint32_t rgba) {
    uint64_t t0 = s_prof_enabled ? prof_now_ns() : 0;
    uint16_t* dst; int tw, th, is4444;
    get_target(&dst, &tw, &th, &is4444);
    if (!dst) return;
    uint32_t r = rgba & 0xFFu, g = (rgba >> 8) & 0xFFu, b = (rgba >> 16) & 0xFFu, a = (rgba >> 24) & 0xFFu;
    uint16_t val = is4444 ? pack_argb4444(r, g, b, a) : pack_rgb565(r, g, b);
    int n = tw * th;
    if (val == 0) {
        memset(dst, 0, (size_t)n * 2);
    } else {
        uint32_t v32 = ((uint32_t)val << 16) | val;
        uint32_t* d32 = (uint32_t*)dst;
        int n2 = n >> 1;
        for (int i = 0; i < n2; i++) d32[i] = v32;
        if (n & 1) dst[n - 1] = val;
    }
    if (s_prof_enabled) s_prof_clear_ns += prof_now_ns() - t0;
}

static inline uint16_t blend_rgb565_premul(uint16_t dst, uint32_t sr, uint32_t sg, uint32_t sb, uint32_t sa, int additive) {
    uint32_t dr = ((dst >> 11) & 0x1Fu) << 3;
    uint32_t dg = ((dst >> 5) & 0x3Fu) << 2;
    uint32_t db = (dst & 0x1Fu) << 3;
    uint32_t rr, rg, rb;
    if (additive) {
        rr = dr + sr; if (rr > 255u) rr = 255u;
        rg = dg + sg; if (rg > 255u) rg = 255u;
        rb = db + sb; if (rb > 255u) rb = 255u;
    } else if (sa >= 250u) {
        rr = sr; rg = sg; rb = sb;
    } else {
        uint32_t inv = 255u - sa;
        rr = sr + ((dr * inv) >> 8); if (rr > 255u) rr = 255u;
        rg = sg + ((dg * inv) >> 8); if (rg > 255u) rg = 255u;
        rb = sb + ((db * inv) >> 8); if (rb > 255u) rb = 255u;
    }
    return pack_rgb565(rr, rg, rb);
}

static inline uint16_t blend_argb4444_premul(uint16_t dst, uint32_t sr, uint32_t sg, uint32_t sb, uint32_t sa, int additive) {
    uint32_t da = ((dst >> 12) & 0xFu) * 17u;
    uint32_t dr = ((dst >> 8) & 0xFu) * 17u;
    uint32_t dg = ((dst >> 4) & 0xFu) * 17u;
    uint32_t db = (dst & 0xFu) * 17u;
    uint32_t rr, rg, rb, ra;
    if (additive) {
        rr = dr + sr; if (rr > 255u) rr = 255u;
        rg = dg + sg; if (rg > 255u) rg = 255u;
        rb = db + sb; if (rb > 255u) rb = 255u;
        ra = da + sa; if (ra > 255u) ra = 255u;
    } else {
        uint32_t inv = 255u - sa;
        rr = sr + ((dr * inv) >> 8); if (rr > 255u) rr = 255u;
        rg = sg + ((dg * inv) >> 8); if (rg > 255u) rg = 255u;
        rb = sb + ((db * inv) >> 8); if (rb > 255u) rb = 255u;
        ra = sa + ((da * inv) >> 8); if (ra > 255u) ra = 255u;
    }
    return pack_argb4444(rr, rg, rb, ra);
}

static inline void plot_premul(uint16_t* dst, int is4444, uint32_t sr, uint32_t sg, uint32_t sb, uint32_t sa, int additive) {
    if (!additive && sa == 0u && sr == 0u && sg == 0u && sb == 0u) return;
    if (additive && sr == 0u && sg == 0u && sb == 0u) return;
    if (is4444) *dst = blend_argb4444_premul(*dst, sr, sg, sb, sa, additive);
    else *dst = blend_rgb565_premul(*dst, sr, sg, sb, sa, additive);
}

static inline void blend_argb4444_reg(uint16_t* dst, uint16_t px, int additive, int no_tint, uint32_t tr5, uint32_t tg5, uint32_t tb5, uint32_t ta, int uniform_tint) {
    if (no_tint) {
        if (additive) {
            uint32_t d = ((uint32_t)(*dst) | ((uint32_t)(*dst) << 16)) & 0x07E0F81Fu;
            *dst = sat_pack_exp565(d + argb4444_to_exp565(px));
        } else {
            uint32_t sa4 = px >> 12;
            if (sa4 == 15u) {
                *dst = argb4444_to_rgb565(px);
            } else {
                uint32_t d = ((uint32_t)(*dst) | ((uint32_t)(*dst) << 16)) & 0x07E0F81Fu;
                *dst = sat_pack_exp565(argb4444_to_exp565(px) + (((d * s_inv5_lut[sa4]) >> 5) & 0x07E0F81Fu));
            }
        }
        return;
    }
    if (uniform_tint) {
        uint32_t s = ((argb4444_to_exp565(px) * tr5) >> 5) & 0x07E0F81Fu;
        uint32_t d = ((uint32_t)(*dst) | ((uint32_t)(*dst) << 16)) & 0x07E0F81Fu;
        if (additive) {
            *dst = sat_pack_exp565(d + s);
        } else {
            uint32_t sa = (((px >> 12) * 17u) * ta) >> 8;
            uint32_t inv5 = (255u - sa + 4u) >> 3;
            *dst = sat_pack_exp565(s + (((d * inv5) >> 5) & 0x07E0F81Fu));
        }
        return;
    }
    uint32_t sa = (((px >> 12) & 0xFu) * 17u * ta) >> 8;
    uint32_t sr = (((px >> 8) & 0xFu) * 17u * tr5) >> 5;
    uint32_t sg = (((px >> 4) & 0xFu) * 17u * tg5) >> 5;
    uint32_t sb = ((px & 0xFu) * 17u * tb5) >> 5;
    *dst = blend_rgb565_premul(*dst, sr, sg, sb, sa, additive);
}

#if USE_NEON
/* Pure NEON 8-pixel uniform-color fill/blend onto RGB565 (1x1 stretched fade overlays!) */
static inline void neon_fill_color_rgb565_row(uint16_t* dst, int count, uint32_t sr, uint32_t sg, uint32_t sb, uint32_t sa, int additive) {
    int x = 0;
    uint16_t solid = pack_rgb565(sr, sg, sb);
    if (!additive && sa >= 250u) {
        uint32_t v32 = ((uint32_t)solid << 16) | solid;
        uint32_t* d32 = (uint32_t*)dst;
        int n2 = count >> 1;
        for (int i = 0; i < n2; i++) d32[i] = v32;
        if (count & 1) dst[count - 1] = solid;
        return;
    }
    const uint16x8_t v_m5 = vdupq_n_u16(0x1F);
    const uint16x8_t v_m6 = vdupq_n_u16(0x3F);
    const uint16x8_t v_sr = vdupq_n_u16((uint16_t)(sr >> 3));
    const uint16x8_t v_sg = vdupq_n_u16((uint16_t)(sg >> 2));
    const uint16x8_t v_sb = vdupq_n_u16((uint16_t)(sb >> 3));
    uint32_t inv5 = (255u - sa + 4u) >> 3;
    if (inv5 > 32u) inv5 = 32u;
    const uint16x8_t v_i = vdupq_n_u16((uint16_t)inv5);

    if (additive) {
        for (; x <= count - 8; x += 8) {
            uint16x8_t d = vld1q_u16(dst + x);
            uint16x8_t rr = vminq_u16(vaddq_u16(vshrq_n_u16(d, 11), v_sr), v_m5);
            uint16x8_t rg = vminq_u16(vaddq_u16(vandq_u16(vshrq_n_u16(d, 5), v_m6), v_sg), v_m6);
            uint16x8_t rb = vminq_u16(vaddq_u16(vandq_u16(d, v_m5), v_sb), v_m5);
            vst1q_u16(dst + x, vorrq_u16(vorrq_u16(vshlq_n_u16(rr, 11), vshlq_n_u16(rg, 5)), rb));
        }
    } else {
        for (; x <= count - 8; x += 8) {
            uint16x8_t d = vld1q_u16(dst + x);
            uint16x8_t rr = vminq_u16(vaddq_u16(v_sr, vshrq_n_u16(vmulq_u16(vshrq_n_u16(d, 11), v_i), 5)), v_m5);
            uint16x8_t rg = vminq_u16(vaddq_u16(v_sg, vshrq_n_u16(vmulq_u16(vandq_u16(vshrq_n_u16(d, 5), v_m6), v_i), 5)), v_m6);
            uint16x8_t rb = vminq_u16(vaddq_u16(v_sb, vshrq_n_u16(vmulq_u16(vandq_u16(d, v_m5), v_i), 5)), v_m5);
            vst1q_u16(dst + x, vorrq_u16(vorrq_u16(vshlq_n_u16(rr, 11), vshlq_n_u16(rg, 5)), rb));
        }
    }
    for (; x < count; x++) dst[x] = blend_rgb565_premul(dst[x], sr, sg, sb, sa, additive);
}

/* Pure NEON 8-pixel uniform-fade ARGB4444 -> RGB565 (Normal or Additive) with opaque & zero-skip! */
static inline void neon_fade_argb4444_1to1_row(uint16_t* dst, const uint16_t* src, int count, uint32_t tr5, uint32_t ta, int additive) {
    int x = 0;
    const uint16x8_t v_m4 = vdupq_n_u16(0x0F);
    const uint16x8_t v_m5 = vdupq_n_u16(0x1F);
    const uint16x8_t v_m6 = vdupq_n_u16(0x3F);
    const uint16x8_t v_f  = vdupq_n_u16((uint16_t)tr5);

    if (additive) {
        for (; x <= count - 8; x += 8) {
            uint64_t a0, a1;
            memcpy(&a0, src + x, 8);
            memcpy(&a1, src + x + 4, 8);
            if ((a0 | a1) == 0ULL) continue;

            uint16x8_t s = vld1q_u16(src + x);
            uint16x8_t sr4 = vandq_u16(vshrq_n_u16(s, 8), v_m4);
            uint16x8_t sg4 = vandq_u16(vshrq_n_u16(s, 4), v_m4);
            uint16x8_t sb4 = vandq_u16(s, v_m4);

            uint16x8_t sr5 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sr4, 1), vshrq_n_u16(sr4, 3)), v_f), 5);
            uint16x8_t sg6 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sg4, 2), vshrq_n_u16(sg4, 2)), v_f), 5);
            uint16x8_t sb5 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sb4, 1), vshrq_n_u16(sb4, 3)), v_f), 5);

            uint16x8_t d = vld1q_u16(dst + x);
            uint16x8_t rr = vminq_u16(vaddq_u16(vshrq_n_u16(d, 11), sr5), v_m5);
            uint16x8_t rg = vminq_u16(vaddq_u16(vandq_u16(vshrq_n_u16(d, 5), v_m6), sg6), v_m6);
            uint16x8_t rb = vminq_u16(vaddq_u16(vandq_u16(d, v_m5), sb5), v_m5);
            vst1q_u16(dst + x, vorrq_u16(vorrq_u16(vshlq_n_u16(rr, 11), vshlq_n_u16(rg, 5)), rb));
        }
    } else {
        uint32_t a5 = (ta + 4u) >> 3; if (a5 > 32u) a5 = 32u;
        const uint16x8_t v_a  = vdupq_n_u16((uint16_t)a5);
        const uint16x8_t v_32 = vdupq_n_u16(32);
        const uint16x8_t v_i_const = vdupq_n_u16((uint16_t)(32u - a5));

        for (; x <= count - 8; x += 8) {
            uint64_t a0, a1;
            memcpy(&a0, src + x, 8);
            memcpy(&a1, src + x + 4, 8);
            if ((a0 | a1) == 0ULL) continue;

            uint16x8_t s = vld1q_u16(src + x);
            uint16x8_t sr4 = vandq_u16(vshrq_n_u16(s, 8), v_m4);
            uint16x8_t sg4 = vandq_u16(vshrq_n_u16(s, 4), v_m4);
            uint16x8_t sb4 = vandq_u16(s, v_m4);

            uint16x8_t sr5 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sr4, 1), vshrq_n_u16(sr4, 3)), v_f), 5);
            uint16x8_t sg6 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sg4, 2), vshrq_n_u16(sg4, 2)), v_f), 5);
            uint16x8_t sb5 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sb4, 1), vshrq_n_u16(sb4, 3)), v_f), 5);

            uint16x8_t d = vld1q_u16(dst + x);
            uint16x8_t dr = vshrq_n_u16(d, 11);
            uint16x8_t dg = vandq_u16(vshrq_n_u16(d, 5), v_m6);
            uint16x8_t db = vandq_u16(d, v_m5);

            uint16x8_t inv5;
            if (((a0 & a1) & 0xF000F000F000F000ULL) == 0xF000F000F000F000ULL) {
                inv5 = v_i_const;
            } else {
                uint16x8_t sa4 = vshrq_n_u16(s, 12);
                uint16x8_t sa5 = vshrq_n_u16(vmulq_u16(vaddq_u16(sa4, vshrq_n_u16(sa4, 3)), v_a), 4);
                inv5 = vsubq_u16(v_32, vminq_u16(sa5, v_32));
            }
            uint16x8_t rr = vminq_u16(vaddq_u16(sr5, vshrq_n_u16(vmulq_u16(dr, inv5), 5)), v_m5);
            uint16x8_t rg = vminq_u16(vaddq_u16(sg6, vshrq_n_u16(vmulq_u16(dg, inv5), 5)), v_m6);
            uint16x8_t rb = vminq_u16(vaddq_u16(sb5, vshrq_n_u16(vmulq_u16(db, inv5), 5)), v_m5);
            vst1q_u16(dst + x, vorrq_u16(vorrq_u16(vshlq_n_u16(rr, 11), vshlq_n_u16(rg, 5)), rb));
        }
    }
    for (; x < count; x++) {
        uint16_t px = src[x];
        if (px == 0) continue;
        blend_argb4444_reg(&dst[x], px, additive, 0, tr5, tr5, tr5, ta, 1);
    }
}

/* Pure NEON 8-pixel per-channel color-tinted ARGB4444 -> RGB565 (colored fonts, pegs, UI!) */
static inline void neon_tint_argb4444_1to1_row(uint16_t* dst, const uint16_t* src, int count, uint32_t tr5, uint32_t tg5, uint32_t tb5, uint32_t ta, int additive) {
    int x = 0;
    const uint16x8_t v_m4 = vdupq_n_u16(0x0F);
    const uint16x8_t v_m5 = vdupq_n_u16(0x1F);
    const uint16x8_t v_m6 = vdupq_n_u16(0x3F);
    const uint16x8_t v_tr = vdupq_n_u16((uint16_t)tr5);
    const uint16x8_t v_tg = vdupq_n_u16((uint16_t)tg5);
    const uint16x8_t v_tb = vdupq_n_u16((uint16_t)tb5);

    if (additive) {
        for (; x <= count - 8; x += 8) {
            uint64_t a0, a1;
            memcpy(&a0, src + x, 8);
            memcpy(&a1, src + x + 4, 8);
            if ((a0 | a1) == 0ULL) continue;

            uint16x8_t s = vld1q_u16(src + x);
            uint16x8_t sr4 = vandq_u16(vshrq_n_u16(s, 8), v_m4);
            uint16x8_t sg4 = vandq_u16(vshrq_n_u16(s, 4), v_m4);
            uint16x8_t sb4 = vandq_u16(s, v_m4);

            uint16x8_t sr5 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sr4, 1), vshrq_n_u16(sr4, 3)), v_tr), 5);
            uint16x8_t sg6 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sg4, 2), vshrq_n_u16(sg4, 2)), v_tg), 5);
            uint16x8_t sb5 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sb4, 1), vshrq_n_u16(sb4, 3)), v_tb), 5);

            uint16x8_t d = vld1q_u16(dst + x);
            uint16x8_t rr = vminq_u16(vaddq_u16(vshrq_n_u16(d, 11), sr5), v_m5);
            uint16x8_t rg = vminq_u16(vaddq_u16(vandq_u16(vshrq_n_u16(d, 5), v_m6), sg6), v_m6);
            uint16x8_t rb = vminq_u16(vaddq_u16(vandq_u16(d, v_m5), sb5), v_m5);
            vst1q_u16(dst + x, vorrq_u16(vorrq_u16(vshlq_n_u16(rr, 11), vshlq_n_u16(rg, 5)), rb));
        }
    } else {
        uint32_t a5 = (ta + 4u) >> 3; if (a5 > 32u) a5 = 32u;
        const uint16x8_t v_a  = vdupq_n_u16((uint16_t)a5);
        const uint16x8_t v_32 = vdupq_n_u16(32);
        const uint16x8_t v_i_const = vdupq_n_u16((uint16_t)(32u - a5));

        for (; x <= count - 8; x += 8) {
            uint64_t a0, a1;
            memcpy(&a0, src + x, 8);
            memcpy(&a1, src + x + 4, 8);
            if ((a0 | a1) == 0ULL) continue;

            uint16x8_t s = vld1q_u16(src + x);
            uint16x8_t sr4 = vandq_u16(vshrq_n_u16(s, 8), v_m4);
            uint16x8_t sg4 = vandq_u16(vshrq_n_u16(s, 4), v_m4);
            uint16x8_t sb4 = vandq_u16(s, v_m4);

            uint16x8_t sr5 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sr4, 1), vshrq_n_u16(sr4, 3)), v_tr), 5);
            uint16x8_t sg6 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sg4, 2), vshrq_n_u16(sg4, 2)), v_tg), 5);
            uint16x8_t sb5 = vshrq_n_u16(vmulq_u16(vorrq_u16(vshlq_n_u16(sb4, 1), vshrq_n_u16(sb4, 3)), v_tb), 5);

            uint16x8_t d = vld1q_u16(dst + x);
            uint16x8_t dr = vshrq_n_u16(d, 11);
            uint16x8_t dg = vandq_u16(vshrq_n_u16(d, 5), v_m6);
            uint16x8_t db = vandq_u16(d, v_m5);

            uint16x8_t inv5;
            if (((a0 & a1) & 0xF000F000F000F000ULL) == 0xF000F000F000F000ULL) {
                inv5 = v_i_const;
            } else {
                uint16x8_t sa4 = vshrq_n_u16(s, 12);
                uint16x8_t sa5 = vshrq_n_u16(vmulq_u16(vaddq_u16(sa4, vshrq_n_u16(sa4, 3)), v_a), 4);
                inv5 = vsubq_u16(v_32, vminq_u16(sa5, v_32));
            }
            uint16x8_t rr = vminq_u16(vaddq_u16(sr5, vshrq_n_u16(vmulq_u16(dr, inv5), 5)), v_m5);
            uint16x8_t rg = vminq_u16(vaddq_u16(sg6, vshrq_n_u16(vmulq_u16(dg, inv5), 5)), v_m6);
            uint16x8_t rb = vminq_u16(vaddq_u16(sb5, vshrq_n_u16(vmulq_u16(db, inv5), 5)), v_m5);
            vst1q_u16(dst + x, vorrq_u16(vorrq_u16(vshlq_n_u16(rr, 11), vshlq_n_u16(rg, 5)), rb));
        }
    }
    for (; x < count; x++) {
        uint16_t px = src[x];
        if (px == 0) continue;
        blend_argb4444_reg(&dst[x], px, additive, 0, tr5, tg5, tb5, ta, 0);
    }
}

/* Pure NEON 8-pixel uniform-fade RGB565 -> RGB565 (SATURATED so PremultiplyColour & ZeroAlpha NEVER wrap!) */
static inline void neon_fade_rgb565_row(uint16_t* dst, const uint16_t* src, int count, uint32_t fade5, uint32_t inv5) {
    int x = 0;
    const uint16x8_t v_m5 = vdupq_n_u16(0x1F);
    const uint16x8_t v_m6 = vdupq_n_u16(0x3F);
    const uint16x8_t v_f  = vdupq_n_u16((uint16_t)fade5);
    const uint16x8_t v_i  = vdupq_n_u16((uint16_t)inv5);

    for (; x <= count - 8; x += 8) {
        uint16x8_t s = vld1q_u16(src + x);
        uint16x8_t d = vld1q_u16(dst + x);

        uint16x8_t sr = vshrq_n_u16(s, 11);
        uint16x8_t sg = vandq_u16(vshrq_n_u16(s, 5), v_m6);
        uint16x8_t sb = vandq_u16(s, v_m5);

        uint16x8_t dr = vshrq_n_u16(d, 11);
        uint16x8_t dg = vandq_u16(vshrq_n_u16(d, 5), v_m6);
        uint16x8_t db = vandq_u16(d, v_m5);

        uint16x8_t rr = vminq_u16(vshrq_n_u16(vmlaq_u16(vmulq_u16(sr, v_f), dr, v_i), 5), v_m5);
        uint16x8_t rg = vminq_u16(vshrq_n_u16(vmlaq_u16(vmulq_u16(sg, v_f), dg, v_i), 5), v_m6);
        uint16x8_t rb = vminq_u16(vshrq_n_u16(vmlaq_u16(vmulq_u16(sb, v_f), db, v_i), 5), v_m5);

        uint16x8_t out = vorrq_u16(vorrq_u16(vshlq_n_u16(rr, 11), vshlq_n_u16(rg, 5)), rb);
        vst1q_u16(dst + x, out);
    }
    for (; x < count; x++) {
        uint32_t s = ((((uint32_t)src[x] | ((uint32_t)src[x] << 16)) & 0x07E0F81Fu) * fade5) >> 5;
        uint32_t d = ((((uint32_t)dst[x] | ((uint32_t)dst[x] << 16)) & 0x07E0F81Fu) * inv5) >> 5;
        dst[x] = sat_pack_exp565((s & 0x07E0F81Fu) + (d & 0x07E0F81Fu));
    }
}

/* Pure NEON 8-pixel premultiplied ARGB4444 -> RGB565 (no tint, Normal blend) with 4-pixel zero-skip! */
static inline void neon_blit_argb4444_1to1_row(uint16_t* dst, const uint16_t* src, int count) {
    int x = 0;
    const uint16x8_t v_m4  = vdupq_n_u16(0x0F);
    const uint16x8_t v_m5  = vdupq_n_u16(0x1F);
    const uint16x8_t v_m6  = vdupq_n_u16(0x3F);
    const uint16x8_t v_15  = vdupq_n_u16(15);

    for (; x <= count - 8; x += 8) {
        /* Fast skip if all 8 pixels are transparent */
        uint64_t a0, a1;
        memcpy(&a0, src + x, 8);
        memcpy(&a1, src + x + 4, 8);
        if ((a0 | a1) == 0ULL) continue;

        uint16x8_t s = vld1q_u16(src + x);
        /* Expand 4-bit channels to 5/6/5 bits */
        uint16x8_t sr4 = vandq_u16(vshrq_n_u16(s, 8), v_m4);
        uint16x8_t sg4 = vandq_u16(vshrq_n_u16(s, 4), v_m4);
        uint16x8_t sb4 = vandq_u16(s, v_m4);
        uint16x8_t sr5 = vorrq_u16(vshlq_n_u16(sr4, 1), vshrq_n_u16(sr4, 3));
        uint16x8_t sg6 = vorrq_u16(vshlq_n_u16(sg4, 2), vshrq_n_u16(sg4, 2));
        uint16x8_t sb5 = vorrq_u16(vshlq_n_u16(sb4, 1), vshrq_n_u16(sb4, 3));

        /* Fast opaque path: all 8 pixels have alpha==15 -> ZERO dst read & ZERO blend! */
        if (((a0 & a1) & 0xF000F000F000F000ULL) == 0xF000F000F000F000ULL) {
            vst1q_u16(dst + x, vorrq_u16(vorrq_u16(vshlq_n_u16(sr5, 11), vshlq_n_u16(sg6, 5)), sb5));
            continue;
        }

        uint16x8_t sa = vshrq_n_u16(s, 12);
        uint16x8_t inv = vsubq_u16(v_15, sa);

        uint16x8_t d = vld1q_u16(dst + x);
        uint16x8_t dr = vshrq_n_u16(d, 11);
        uint16x8_t dg = vandq_u16(vshrq_n_u16(d, 5), v_m6);
        uint16x8_t db = vandq_u16(d, v_m5);

        /* Premultiplied blend: sr + (dr * (15 - sa) + 7) / 15 ≈ sr + (dr * inv * 17) >> 8 */
        uint16x8_t inv16 = vaddq_u16(inv, vshrq_n_u16(inv, 3)); /* 0..16 exact approx of inv*16/15 */
        uint16x8_t rr = vminq_u16(vaddq_u16(sr5, vshrq_n_u16(vmulq_u16(dr, inv16), 4)), v_m5);
        uint16x8_t rg = vminq_u16(vaddq_u16(sg6, vshrq_n_u16(vmulq_u16(dg, inv16), 4)), v_m6);
        uint16x8_t rb = vminq_u16(vaddq_u16(sb5, vshrq_n_u16(vmulq_u16(db, inv16), 4)), v_m5);

        uint16x8_t out = vorrq_u16(vorrq_u16(vshlq_n_u16(rr, 11), vshlq_n_u16(rg, 5)), rb);
        vst1q_u16(dst + x, out);
    }
    for (; x < count; x++) {
        uint16_t px = src[x];
        if (px == 0) continue;
        uint32_t sa4 = px >> 12;
        if (sa4 == 15u) dst[x] = argb4444_to_rgb565(px);
        else {
            uint32_t d = ((uint32_t)dst[x] | ((uint32_t)dst[x] << 16)) & 0x07E0F81Fu;
            dst[x] = sat_pack_exp565(argb4444_to_exp565(px) + (((d * s_inv5_lut[sa4]) >> 5) & 0x07E0F81Fu));
        }
    }
}

/* Pure NEON 8-pixel Additive ARGB4444 -> RGB565 with 8-pixel zero-skip! */
static inline void neon_add_argb4444_1to1_row(uint16_t* dst, const uint16_t* src, int count) {
    int x = 0;
    const uint16x8_t v_m4 = vdupq_n_u16(0x0F);
    const uint16x8_t v_m5 = vdupq_n_u16(0x1F);
    const uint16x8_t v_m6 = vdupq_n_u16(0x3F);

    for (; x <= count - 8; x += 8) {
        uint64_t a0, a1;
        memcpy(&a0, src + x, 8);
        memcpy(&a1, src + x + 4, 8);
        if ((a0 | a1) == 0ULL) continue;

        uint16x8_t s = vld1q_u16(src + x);
        uint16x8_t sr4 = vandq_u16(vshrq_n_u16(s, 8), v_m4);
        uint16x8_t sg4 = vandq_u16(vshrq_n_u16(s, 4), v_m4);
        uint16x8_t sb4 = vandq_u16(s, v_m4);
        uint16x8_t sr5 = vorrq_u16(vshlq_n_u16(sr4, 1), vshrq_n_u16(sr4, 3));
        uint16x8_t sg6 = vorrq_u16(vshlq_n_u16(sg4, 2), vshrq_n_u16(sg4, 2));
        uint16x8_t sb5 = vorrq_u16(vshlq_n_u16(sb4, 1), vshrq_n_u16(sb4, 3));

        uint16x8_t d = vld1q_u16(dst + x);
        uint16x8_t dr = vshrq_n_u16(d, 11);
        uint16x8_t dg = vandq_u16(vshrq_n_u16(d, 5), v_m6);
        uint16x8_t db = vandq_u16(d, v_m5);

        uint16x8_t rr = vminq_u16(vaddq_u16(dr, sr5), v_m5);
        uint16x8_t rg = vminq_u16(vaddq_u16(dg, sg6), v_m6);
        uint16x8_t rb = vminq_u16(vaddq_u16(db, sb5), v_m5);

        uint16x8_t out = vorrq_u16(vorrq_u16(vshlq_n_u16(rr, 11), vshlq_n_u16(rg, 5)), rb);
        vst1q_u16(dst + x, out);
    }
    for (; x < count; x++) {
        uint16_t px = src[x];
        if (px == 0) continue;
        uint32_t d = ((uint32_t)dst[x] | ((uint32_t)dst[x] << 16)) & 0x07E0F81Fu;
        dst[x] = sat_pack_exp565(d + argb4444_to_exp565(px));
    }
}
#endif

static void draw_sprite_rows(const SpriteJob* j, int y_start, int y_end, int32_t cur_v) {
    const MiyooTex* t = j->t;
    uint16_t* dst = j->dst;
    int tw = j->tw, is4444 = j->is4444;
    int x0 = j->x0, x1 = j->x1;
    int32_t start_u = j->start_u, step_u = j->step_u, step_v = j->step_v;
    uint32_t tr = j->tr, tg = j->tg, tb = j->tb, ta = j->ta;
    uint32_t tr5 = j->tr5, tg5 = j->tg5, tb5 = j->tb5, fade5 = j->fade5, inv_fade5 = j->inv_fade5;
    int no_tint = j->no_tint, additive = j->additive, uniform_fade = j->uniform_fade, is_1to1 = j->is_1to1;
    int max_tx = t->phys_w - 1;
    int max_ty = t->phys_h - 1;

    int32_t u_first = start_u >> 16;
    int32_t u_last = (start_u + (x1 - x0 - 1) * step_u) >> 16;
    int safe_u = (u_first >= 0 && u_first <= max_tx && u_last >= 0 && u_last <= max_tx);

    /* Ultra-fast 1:1 NEON paths (ZERO LUT, 8 pixels per iteration + alpha_rows skipping!) */
    if (!is4444 && is_1to1 && safe_u) {
        int u0 = u_first;
        int w_full = x1 - x0;
        for (int y = y_start; y < y_end; y++) {
            int ty = cur_v >> 16;
            cur_v += step_v;
            if ((unsigned)ty > (unsigned)max_ty) ty = (ty < 0) ? 0 : max_ty;
            const uint16_t* srow = t->data + ty * t->phys_w;
            uint16_t* drow = dst + y * tw + x0;

            if (t->fmt == TEX_FMT_RGB565) {
                if (!additive && no_tint) {
                    memcpy(drow, srow + u0, (size_t)w_full * sizeof(uint16_t));
                } else if (!additive && uniform_fade) {
#if USE_NEON
                    neon_fade_rgb565_row(drow, srow + u0, w_full, fade5, inv_fade5);
#else
                    for (int i = 0; i < w_full; i++) {
                        uint32_t s = ((((uint32_t)srow[u0 + i] | ((uint32_t)srow[u0 + i] << 16)) & 0x07E0F81Fu) * fade5) >> 5;
                        uint32_t d = ((((uint32_t)drow[i] | ((uint32_t)drow[i] << 16)) & 0x07E0F81Fu) * inv_fade5) >> 5;
                        drow[i] = sat_pack_exp565((s & 0x07E0F81Fu) + (d & 0x07E0F81Fu));
                    }
#endif
                } else if (additive && uniform_fade) {
#if USE_NEON
                    neon_fade_rgb565_row(drow, srow + u0, w_full, fade5, 32u);
#else
                    for (int i = 0; i < w_full; i++) {
                        uint16_t px = srow[u0 + i];
                        uint32_t s = ((((uint32_t)px | ((uint32_t)px << 16)) & 0x07E0F81Fu) * fade5) >> 5;
                        uint32_t d = ((uint32_t)drow[i] | ((uint32_t)drow[i] << 16)) & 0x07E0F81Fu;
                        drow[i] = sat_pack_exp565(d + (s & 0x07E0F81Fu));
                    }
#endif
                } else {
                    for (int i = 0; i < w_full; i++) {
                        uint16_t px = srow[u0 + i];
                        uint32_t sr = ((px >> 11) & 0x1Fu) << 3;
                        uint32_t sg = ((px >> 5) & 0x3Fu) << 2;
                        uint32_t sb = (px & 0x1Fu) << 3;
                        if (!no_tint) { sr = (sr * tr) >> 8; sg = (sg * tg) >> 8; sb = (sb * tb) >> 8; }
                        drow[i] = blend_rgb565_premul(drow[i], sr, sg, sb, ta, additive);
                    }
                }
            } else {
                /* Apply alpha_rows bounds to skip left/right transparent margins in 0 cycles! */
                int lo = 0, hi = w_full;
                if (t->row_lo) {
                    int rlo = (int)t->row_lo[ty] - u0;
                    int rhi = (int)t->row_hi[ty] - u0;
                    if (rlo > lo) lo = rlo;
                    if (rhi < hi) hi = rhi;
                    if (lo >= hi) continue;
                }
                int span = hi - lo;
                if (no_tint && !additive) {
#if USE_NEON
                    neon_blit_argb4444_1to1_row(drow + lo, srow + u0 + lo, span);
#else
                    for (int i = lo; i < hi; i++) {
                        uint16_t px = srow[u0 + i];
                        if (px) blend_argb4444_reg(&drow[i], px, 0, 1, 32, 32, 32, 255, 1);
                    }
#endif
                } else if (no_tint && additive) {
#if USE_NEON
                    neon_add_argb4444_1to1_row(drow + lo, srow + u0 + lo, span);
#else
                    for (int i = lo; i < hi; i++) {
                        uint16_t px = srow[u0 + i];
                        if (px) blend_argb4444_reg(&drow[i], px, 1, 1, 32, 32, 32, 255, 1);
                    }
#endif
                } else if (uniform_fade) {
#if USE_NEON
                    neon_fade_argb4444_1to1_row(drow + lo, srow + u0 + lo, span, tr5, ta, additive);
#else
                    for (int i = lo; i < hi; i++) {
                        uint16_t px = srow[u0 + i];
                        if (px == 0) continue;
                        blend_argb4444_reg(&drow[i], px, additive, 0, tr5, tg5, tb5, ta, 1);
                    }
#endif
                } else {
#if USE_NEON
                    neon_tint_argb4444_1to1_row(drow + lo, srow + u0 + lo, span, tr5, tg5, tb5, ta, additive);
#else
                    for (int i = lo; i < hi; i++) {
                        uint16_t px = srow[u0 + i];
                        if (px == 0) continue;
                        blend_argb4444_reg(&drow[i], px, additive, 0, tr5, tg5, tb5, ta, 0);
                    }
#endif
                }
            }
        }
        return;
    }

    /* General scaled blit path (NEON 8-pixel gather + scaled alpha_rows!) */
    for (int y = y_start; y < y_end; y++) {
        int ty = cur_v >> 16;
        cur_v += step_v;
        if ((unsigned)ty > (unsigned)max_ty) ty = (ty < 0) ? 0 : max_ty;
        const uint16_t* srow = t->data + ty * t->phys_w;
        uint16_t* drow = dst + y * tw;
        int32_t u = start_u;

        if (t->fmt == TEX_FMT_RGB565) {
            if (!is4444 && !additive && no_tint) {
                if (safe_u) {
                    int x = x0;
                    for (; x <= x1 - 4; x += 4) {
                        drow[x]     = srow[u >> 16]; u += step_u;
                        drow[x + 1] = srow[u >> 16]; u += step_u;
                        drow[x + 2] = srow[u >> 16]; u += step_u;
                        drow[x + 3] = srow[u >> 16]; u += step_u;
                    }
                    for (; x < x1; x++) { drow[x] = srow[u >> 16]; u += step_u; }
                } else {
                    for (int x = x0; x < x1; x++) {
                        int tx = u >> 16; u += step_u;
                        if ((unsigned)tx > (unsigned)max_tx) tx = (tx < 0) ? 0 : max_tx;
                        drow[x] = srow[tx];
                    }
                }
            } else if (!is4444 && uniform_fade) {
                uint32_t eff_inv = additive ? 32u : inv_fade5;
                if (safe_u) {
                    int x = x0;
#if USE_NEON
                    uint16_t tmp[8];
                    for (; x <= x1 - 8; x += 8) {
                        tmp[0] = srow[u >> 16]; u += step_u;
                        tmp[1] = srow[u >> 16]; u += step_u;
                        tmp[2] = srow[u >> 16]; u += step_u;
                        tmp[3] = srow[u >> 16]; u += step_u;
                        tmp[4] = srow[u >> 16]; u += step_u;
                        tmp[5] = srow[u >> 16]; u += step_u;
                        tmp[6] = srow[u >> 16]; u += step_u;
                        tmp[7] = srow[u >> 16]; u += step_u;
                        neon_fade_rgb565_row(drow + x, tmp, 8, fade5, eff_inv);
                    }
#endif
                    for (; x < x1; x++) {
                        uint16_t px = srow[u >> 16]; u += step_u;
                        uint32_t s = ((((uint32_t)px | ((uint32_t)px << 16)) & 0x07E0F81Fu) * fade5) >> 5;
                        uint32_t d = ((((uint32_t)drow[x] | ((uint32_t)drow[x] << 16)) & 0x07E0F81Fu) * eff_inv) >> 5;
                        drow[x] = sat_pack_exp565((s & 0x07E0F81Fu) + (d & 0x07E0F81Fu));
                    }
                } else {
                    for (int x = x0; x < x1; x++) {
                        int tx = u >> 16; u += step_u;
                        if ((unsigned)tx > (unsigned)max_tx) tx = (tx < 0) ? 0 : max_tx;
                        uint16_t px = srow[tx];
                        uint32_t s = ((((uint32_t)px | ((uint32_t)px << 16)) & 0x07E0F81Fu) * fade5) >> 5;
                        uint32_t d = ((((uint32_t)drow[x] | ((uint32_t)drow[x] << 16)) & 0x07E0F81Fu) * eff_inv) >> 5;
                        drow[x] = sat_pack_exp565((s & 0x07E0F81Fu) + (d & 0x07E0F81Fu));
                    }
                }
            } else {
                for (int x = x0; x < x1; x++) {
                    int tx = u >> 16; u += step_u;
                    if (!safe_u && (unsigned)tx > (unsigned)max_tx) tx = (tx < 0) ? 0 : max_tx;
                    uint16_t px = srow[tx];
                    uint32_t sr = ((px >> 11) & 0x1Fu) << 3;
                    uint32_t sg = ((px >> 5) & 0x3Fu) << 2;
                    uint32_t sb = (px & 0x1Fu) << 3;
                    if (!no_tint) { sr = (sr * tr) >> 8; sg = (sg * tg) >> 8; sb = (sb * tb) >> 8; }
                    plot_premul(&drow[x], is4444, sr, sg, sb, ta, additive);
                }
            }
        } else {
            int sx0 = x0, sx1 = x1;
            if (t->row_lo) {
                int rlo = (int)t->row_lo[ty];
                int rhi = (int)t->row_hi[ty];
                if (rlo >= rhi) continue; /* entire row transparent! */
                /* Only pay divide cost for wide sprites whose span actually extends past [rlo, rhi) */
                if (step_u > 0 && (x1 - x0) >= 48) {
                    int32_t lo_fp = rlo << 16;
                    if (u < lo_fp) {
                        int skip = (int)(((lo_fp - u) + step_u - 1) / step_u);
                        sx0 += skip;
                        if (sx0 >= sx1) continue;
                        u += skip * step_u;
                    }
                    int32_t hi_fp = (rhi << 16) - 1;
                    if (u > hi_fp) continue;
                    if ((u + (sx1 - sx0 - 1) * step_u) > hi_fp) {
                        int max_dx = (int)((hi_fp - u) / step_u) + 1;
                        if (max_dx <= 0) continue;
                        if (sx0 + max_dx < sx1) sx1 = sx0 + max_dx;
                    }
                }
            }
            if (!is4444) {
                if (safe_u) {
                    int x = sx0;
#if USE_NEON
                    {
                        uint16_t tmp[8];
                        for (; x <= sx1 - 8; x += 8) {
                            tmp[0] = srow[u >> 16]; u += step_u;
                            tmp[1] = srow[u >> 16]; u += step_u;
                            tmp[2] = srow[u >> 16]; u += step_u;
                            tmp[3] = srow[u >> 16]; u += step_u;
                            tmp[4] = srow[u >> 16]; u += step_u;
                            tmp[5] = srow[u >> 16]; u += step_u;
                            tmp[6] = srow[u >> 16]; u += step_u;
                            tmp[7] = srow[u >> 16]; u += step_u;
                            uint64_t m0, m1;
                            memcpy(&m0, tmp, 8);
                            memcpy(&m1, tmp + 4, 8);
                            if ((m0 | m1) == 0ULL) continue;
                            if (no_tint) {
                                if (!additive) neon_blit_argb4444_1to1_row(drow + x, tmp, 8);
                                else neon_add_argb4444_1to1_row(drow + x, tmp, 8);
                            } else if (uniform_fade) {
                                neon_fade_argb4444_1to1_row(drow + x, tmp, 8, tr5, ta, additive);
                            } else {
                                neon_tint_argb4444_1to1_row(drow + x, tmp, 8, tr5, tg5, tb5, ta, additive);
                            }
                        }
                    }
#endif
                    if (no_tint && !additive) {
                        for (; x < sx1; x++) {
                            uint16_t px = srow[u >> 16]; u += step_u;
                            if (px == 0) continue;
                            uint32_t sa4 = px >> 12;
                            if (sa4 == 15u) drow[x] = argb4444_to_rgb565(px);
                            else {
                                uint32_t d = ((uint32_t)drow[x] | ((uint32_t)drow[x] << 16)) & 0x07E0F81Fu;
                                drow[x] = sat_pack_exp565(argb4444_to_exp565(px) + (((d * s_inv5_lut[sa4]) >> 5) & 0x07E0F81Fu));
                            }
                        }
                    } else {
                        for (; x < sx1; x++) {
                            uint16_t px = srow[u >> 16]; u += step_u;
                            if (px == 0) continue;
                            blend_argb4444_reg(&drow[x], px, additive, no_tint, tr5, tg5, tb5, ta, uniform_fade);
                        }
                    }
                } else if (no_tint && !additive) {
                    for (int x = sx0; x < sx1; x++) {
                        int tx = u >> 16; u += step_u;
                        if ((unsigned)tx > (unsigned)max_tx) tx = (tx < 0) ? 0 : max_tx;
                        uint16_t px = srow[tx];
                        if (px == 0) continue;
                        uint32_t sa4 = px >> 12;
                        if (sa4 == 15u) drow[x] = argb4444_to_rgb565(px);
                        else {
                            uint32_t d = ((uint32_t)drow[x] | ((uint32_t)drow[x] << 16)) & 0x07E0F81Fu;
                            drow[x] = pack_exp565_nosat(argb4444_to_exp565(px) + (((d * s_inv5_lut[sa4]) >> 5) & 0x07E0F81Fu));
                        }
                    }
                } else {
                    for (int x = sx0; x < sx1; x++) {
                        int tx = u >> 16; u += step_u;
                        if ((unsigned)tx > (unsigned)max_tx) tx = (tx < 0) ? 0 : max_tx;
                        uint16_t px = srow[tx];
                        if (px == 0) continue;
                        blend_argb4444_reg(&drow[x], px, additive, no_tint, tr5, tg5, tb5, ta, uniform_fade);
                    }
                }
            } else {
                for (int x = sx0; x < sx1; x++) {
                    int tx = u >> 16; u += step_u;
                    if (!safe_u && (unsigned)tx > (unsigned)max_tx) tx = (tx < 0) ? 0 : max_tx;
                    uint16_t px = srow[tx];
                    if (px == 0) continue;
                    uint32_t sa = ((px >> 12) & 0xFu) * 17u;
                    uint32_t sr = ((px >> 8) & 0xFu) * 17u;
                    uint32_t sg = ((px >> 4) & 0xFu) * 17u;
                    uint32_t sb = (px & 0xFu) * 17u;
                    if (!no_tint) { sr = (sr * tr) >> 8; sg = (sg * tg) >> 8; sb = (sb * tb) >> 8; sa = (sa * ta) >> 8; }
                    plot_premul(&drow[x], is4444, sr, sg, sb, sa, additive);
                }
            }
        }
    }
}

void miyoo_draw_sprite(
    int tex_handle,
    float dx, float dy, float dw, float dh,
    float sx, float sy, float sw, float sh,
    uint32_t tint_rgba,
    int additive,
    int flip_flags
) {
    if (tex_handle <= 0 || tex_handle >= MAX_TEXTURES) return;
    const MiyooTex* t = &s_tex[tex_handle];
    if (!t->used || !t->data || dw <= 0.0f || dh <= 0.0f || sw <= 0.0f || sh <= 0.0f) return;

    uint16_t* dst; int tw, th, is4444;
    get_target(&dst, &tw, &th, &is4444);
    if (!dst) return;

    int cx0, cy0, cx1, cy1;
    get_clip(tw, th, &cx0, &cy0, &cx1, &cy1);

    /* Exact pixel-center top-left coverage rule: ZERO 1px overlap on 9-slice additive highlights & crisp font glyphs! */
    int x0 = (int)ceilf(dx - 0.5f);
    int y0 = (int)ceilf(dy - 0.5f);
    int x1 = (int)ceilf(dx + dw - 0.5f);
    int y1 = (int)ceilf(dy + dh - 0.5f);
    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    if (x0 >= x1 || y0 >= y1) return;

    float scale_x = (float)t->phys_w / (float)t->log_w;
    float scale_y = (float)t->phys_h / (float)t->log_h;
    float psx = sx * scale_x;
    float psy = sy * scale_y;
    float psw = sw * scale_x;
    float psh = sh * scale_y;

    float du = psw / dw;
    float dv = psh / dh;
    if (flip_flags & 1) { psx += psw; du = -du; }
    if (flip_flags & 2) { psy += psh; dv = -dv; }

    int32_t step_u = (int32_t)(du * 65536.0f);
    int32_t step_v = (int32_t)(dv * 65536.0f);
    int32_t start_u = (int32_t)((psx + ((float)x0 + 0.5f - dx) * du) * 65536.0f);
    int32_t cur_v = (int32_t)((psy + ((float)y0 + 0.5f - dy) * dv) * 65536.0f);

    /* Snap near-1:1 horizontal step (handles PrimitiveBatch float rounding like 65535/65537) */
    int is_1to1 = (step_u >= 65300 && step_u <= 65770 && !(flip_flags & 1));
    if (is_1to1) {
        step_u = 65536;
        if (step_v >= 65300 && step_v <= 65770 && !(flip_flags & 2)) step_v = 65536;
        if (s_prof_enabled) s_prof_1to1_calls++;
    }

    uint32_t tr = tint_rgba & 0xFFu;
    uint32_t tg = (tint_rgba >> 8) & 0xFFu;
    uint32_t tb = (tint_rgba >> 16) & 0xFFu;
    uint32_t ta = (tint_rgba >> 24) & 0xFFu;
    int no_tint = (tint_rgba == 0xFFFFFFFFu);

    /* Early-out completely invisible sprites */
    if (!additive && ta == 0u && tr == 0u && tg == 0u && tb == 0u) return;
    if (additive && tr == 0u && tg == 0u && tb == 0u) return;
    /* SexyFramework implements backbuffer DRAWMODE_ADDITIVE via ZeroAlpha (ta == 0, rgb > 0) */
    if (!is4444 && ta == 0u) additive = 1;

    uint64_t t0 = s_prof_enabled ? prof_now_ns() : 0;

    /* Ultra-fast 1x1 / solid-texel stretched fill path (e.g. black fade overlays, UI fills) */
    if (!is4444 && psw <= 1.5f && psh <= 1.5f) {
        int tx = (int)psx; if (tx < 0) tx = 0; else if (tx >= t->phys_w) tx = t->phys_w - 1;
        int ty = (int)psy; if (ty < 0) ty = 0; else if (ty >= t->phys_h) ty = t->phys_h - 1;
        uint16_t px = t->data[ty * t->phys_w + tx];
        uint32_t sr, sg, sb, sa;
        if (t->fmt == TEX_FMT_RGB565) {
            sr = ((px >> 11) & 0x1Fu) << 3; sg = ((px >> 5) & 0x3Fu) << 2; sb = (px & 0x1Fu) << 3; sa = 255u;
        } else {
            sa = ((px >> 12) & 0xFu) * 17u; sr = ((px >> 8) & 0xFu) * 17u; sg = ((px >> 4) & 0xFu) * 17u; sb = (px & 0xFu) * 17u;
        }
        if (!no_tint) { sr = (sr * tr) >> 8; sg = (sg * tg) >> 8; sb = (sb * tb) >> 8; sa = (sa * ta) >> 8; }
        if (sa > 0 || sr > 0 || sg > 0 || sb > 0) {
            int w = x1 - x0;
            for (int y = y0; y < y1; y++) {
#if USE_NEON
                neon_fill_color_rgb565_row(dst + y * tw + x0, w, sr, sg, sb, sa, additive);
#else
                uint16_t* row = dst + y * tw + x0;
                for (int i = 0; i < w; i++) row[i] = blend_rgb565_premul(row[i], sr, sg, sb, sa, additive);
#endif
            }
        }
        if (s_prof_enabled) { s_prof_sprite_ns += prof_now_ns() - t0; s_prof_sprite_calls++; s_prof_sprite_px += (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0); }
        return;
    }

    int uniform_fade = (tr == tg && tg == tb);
    uint32_t tr5 = (tr + 4u) >> 3; if (tr5 > 32u) tr5 = 32u;
    uint32_t tg5 = (tg + 4u) >> 3; if (tg5 > 32u) tg5 = 32u;
    uint32_t tb5 = (tb + 4u) >> 3; if (tb5 > 32u) tb5 = 32u;
    uint32_t inv_fade5 = 32u - ((ta + 4u) >> 3 > 32u ? 32u : ((ta + 4u) >> 3));

    SpriteJob job = {
        t, dst, tw, is4444, x0, x1, y0, y1,
        start_u, step_u, cur_v, step_v,
        tr, tg, tb, ta, tr5, tg5, tb5, tr5, inv_fade5,
        no_tint, additive, uniform_fade, is_1to1
    };

    int area = (x1 - x0) * (y1 - y0);
    /* Split large sprites across Core 0 + Core 1 ONLY when Core 1 isn't busy presenting the previous frame! */
    int trivial_copy = (!is4444 && is_1to1 && !additive && no_tint && t->fmt == TEX_FMT_RGB565);
    int core1_free = (__atomic_load_n(&s_pres_cpu_busy, __ATOMIC_ACQUIRE) == 0);
    if (!trivial_copy && core1_free && area >= 24000 && (y1 - y0) >= 16) {
        int ym = (y0 + y1) >> 1;
        s_rast_job = job;
        s_rast_job.y0 = ym;
        s_rast_job.y1 = y1;
        s_rast_job.cur_v = cur_v + (ym - y0) * step_v;
        s_rast_job_type = 0;
        int prev = __atomic_exchange_n(&s_rast_state, 1, __ATOMIC_ACQ_REL);
        if (prev == 2) {
            pthread_mutex_lock(&s_rast_mtx);
            pthread_cond_signal(&s_rast_cond);
            pthread_mutex_unlock(&s_rast_mtx);
        }
        draw_sprite_rows(&job, y0, ym, cur_v);
        while (__atomic_load_n(&s_rast_state, __ATOMIC_ACQUIRE) == 1) {
            __asm__ __volatile__("yield" ::: "memory");
        }
    } else {
        draw_sprite_rows(&job, y0, y1, cur_v);
    }

    if (s_prof_enabled) {
        uint64_t dt = prof_now_ns() - t0;
        s_prof_sprite_ns += dt;
        s_prof_sprite_calls++;
        s_prof_sprite_px += (uint64_t)area;
        static int heavy_logs = 0;
        if (dt > 1500000ULL && heavy_logs < 16) {
            heavy_logs++;
            fprintf(stderr, "[HEAVY_SPR] %.2fms log=%dx%d phys=%dx%d dst=%.0fx%.0f src=%.0fx%.0f fmt=%d 1to1=%d tint=0x%08x add=%d stepU=%d\n",
                dt * 1e-6, t->log_w, t->log_h, t->phys_w, t->phys_h, dw, dh, sw, sh, (int)t->fmt, is_1to1, tint_rgba, additive, step_u);
        }
    }
}

static void rasterize_tri_tex_rows(const TriTexJob* j, int y_start, int y_end) {
    const MiyooTex* t = j->t;
    uint16_t* dst = j->dst;
    int tw = j->tw, is4444 = j->is4444;
    int cx0 = j->cx0, cx1 = j->cx1;
    MiyooVert v0 = j->v0, v1 = j->v1, v2 = j->v2;
    float inv_total_h = 1.0f / j->total_h;
    float seg01 = v1.y - v0.y;
    float seg12 = v2.y - v1.y;
    float inv_seg01 = (seg01 >= 0.001f) ? (1.0f / seg01) : 0.0f;
    float inv_seg12 = (seg12 >= 0.001f) ? (1.0f / seg12) : 0.0f;
    float u0 = j->u0, v0_ = j->v0_, du_dx = j->du_dx, du_dy = j->du_dy, dv_dx = j->dv_dx, dv_dy = j->dv_dy;
    int32_t step_u = j->step_u, step_v = j->step_v;
    uint32_t tr = j->tr, tg = j->tg, tb = j->tb, ta = j->ta;
    uint32_t tr5 = j->tr5, tg5 = j->tg5, tb5 = j->tb5, inv_fade5 = j->inv_fade5;
    int no_tint = j->no_tint, additive = j->additive, uniform_fade = j->uniform_fade;

    int pw = t->phys_w;
    int max_tx = pw - 1;
    int max_ty = t->phys_h - 1;
    const uint16_t* tdata = t->data;

    for (int y = y_start; y < y_end; y++) {
        float fy = (float)y + 0.5f;
        float xl = v0.x + (v2.x - v0.x) * ((fy - v0.y) * inv_total_h);
        float xr;
        if (fy < v1.y) {
            if (inv_seg01 == 0.0f) continue;
            xr = v0.x + (v1.x - v0.x) * ((fy - v0.y) * inv_seg01);
        } else {
            if (inv_seg12 == 0.0f) continue;
            xr = v1.x + (v2.x - v1.x) * ((fy - v1.y) * inv_seg12);
        }
        if (xl > xr) { float tmp = xl; xl = xr; xr = tmp; }

        int x0 = (int)ceilf(xl - 0.5f);
        int x1 = (int)ceilf(xr - 0.5f);
        if (x0 < cx0) x0 = cx0;
        if (x1 > cx1) x1 = cx1;
        int span = x1 - x0;
        if (span <= 0) continue;

        float fx0 = (float)x0 + 0.5f;
        int32_t fu = (int32_t)((u0 + (fx0 - v0.x) * du_dx + (fy - v0.y) * du_dy) * 65536.0f);
        int32_t fv = (int32_t)((v0_ + (fx0 - v0.x) * dv_dx + (fy - v0.y) * dv_dy) * 65536.0f);

        int32_t fu_end = fu + (span - 1) * step_u;
        int32_t fv_end = fv + (span - 1) * step_v;
        int safe = ((unsigned)(fu >> 16) <= (unsigned)max_tx &&
                    (unsigned)(fu_end >> 16) <= (unsigned)max_tx &&
                    (unsigned)(fv >> 16) <= (unsigned)max_ty &&
                    (unsigned)(fv_end >> 16) <= (unsigned)max_ty);

        uint16_t* drow = dst + y * tw;
        if (t->fmt == TEX_FMT_RGB565) {
            if (!is4444 && safe) {
                int x = x0;
                if (!additive && no_tint) {
                    for (; x <= x1 - 4; x += 4) {
                        drow[x]     = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        drow[x + 1] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        drow[x + 2] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        drow[x + 3] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                    }
                    for (; x < x1; x++) {
                        drow[x] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                    }
                    continue;
                } else if (!additive && uniform_fade) {
#if USE_NEON
                    uint16_t tmp[8];
                    for (; x <= x1 - 8; x += 8) {
                        tmp[0] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        tmp[1] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        tmp[2] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        tmp[3] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        tmp[4] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        tmp[5] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        tmp[6] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        tmp[7] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        neon_fade_rgb565_row(drow + x, tmp, 8, tr5, inv_fade5);
                    }
#endif
                    for (; x < x1; x++) {
                        uint16_t px = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        uint32_t s = ((((uint32_t)px | ((uint32_t)px << 16)) & 0x07E0F81Fu) * tr5) >> 5;
                        uint32_t d = ((uint32_t)drow[x] | ((uint32_t)drow[x] << 16)) & 0x07E0F81Fu;
                        drow[x] = sat_pack_exp565((s & 0x07E0F81Fu) + (((d * inv_fade5) >> 5) & 0x07E0F81Fu));
                    }
                    continue;
                }
            }
            for (int x = x0; x < x1; x++) {
                int tx = fu >> 16; int ty = fv >> 16;
                fu += step_u; fv += step_v;
                if ((unsigned)tx > (unsigned)max_tx) tx = (tx < 0) ? 0 : max_tx;
                if ((unsigned)ty > (unsigned)max_ty) ty = (ty < 0) ? 0 : max_ty;
                uint16_t px = tdata[ty * pw + tx];
                if (!is4444 && !additive && no_tint) {
                    drow[x] = px;
                } else if (!is4444 && uniform_fade) {
                    uint32_t s = ((((uint32_t)px | ((uint32_t)px << 16)) & 0x07E0F81Fu) * tr5) >> 5;
                    s &= 0x07E0F81Fu;
                    uint32_t d = ((uint32_t)drow[x] | ((uint32_t)drow[x] << 16)) & 0x07E0F81Fu;
                    drow[x] = additive ? sat_pack_exp565(d + s) : sat_pack_exp565(s + (((d * inv_fade5) >> 5) & 0x07E0F81Fu));
                } else {
                    uint32_t sr = ((px >> 11) & 0x1Fu) << 3;
                    uint32_t sg = ((px >> 5) & 0x3Fu) << 2;
                    uint32_t sb = (px & 0x1Fu) << 3;
                    if (!no_tint) { sr = (sr * tr) >> 8; sg = (sg * tg) >> 8; sb = (sb * tb) >> 8; }
                    plot_premul(&drow[x], is4444, sr, sg, sb, ta, additive);
                }
            }
        } else {
            if (!is4444) {
                if (safe) {
                    int x = x0;
#if USE_NEON
                    if (no_tint || uniform_fade) {
                        uint16_t tmp[8];
                        for (; x <= x1 - 8; x += 8) {
                            tmp[0] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                            tmp[1] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                            tmp[2] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                            tmp[3] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                            tmp[4] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                            tmp[5] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                            tmp[6] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                            tmp[7] = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                            uint64_t m0, m1;
                            memcpy(&m0, tmp, 8);
                            memcpy(&m1, tmp + 4, 8);
                            if ((m0 | m1) == 0ULL) continue;
                            if (no_tint) {
                                if (!additive) neon_blit_argb4444_1to1_row(drow + x, tmp, 8);
                                else neon_add_argb4444_1to1_row(drow + x, tmp, 8);
                            } else {
                                neon_fade_argb4444_1to1_row(drow + x, tmp, 8, tr5, ta, additive);
                            }
                        }
                    }
#endif
                    for (; x < x1; x++) {
                        uint16_t px = tdata[(fv >> 16) * pw + (fu >> 16)]; fu += step_u; fv += step_v;
                        if (px == 0) continue;
                        blend_argb4444_reg(&drow[x], px, additive, no_tint, tr5, tg5, tb5, ta, uniform_fade);
                    }
                } else {
                    for (int x = x0; x < x1; x++) {
                        int tx = fu >> 16; int ty = fv >> 16;
                        fu += step_u; fv += step_v;
                        if ((unsigned)tx > (unsigned)max_tx) tx = (tx < 0) ? 0 : max_tx;
                        if ((unsigned)ty > (unsigned)max_ty) ty = (ty < 0) ? 0 : max_ty;
                        uint16_t px = tdata[ty * pw + tx];
                        if (px == 0) continue;
                        blend_argb4444_reg(&drow[x], px, additive, no_tint, tr5, tg5, tb5, ta, uniform_fade);
                    }
                }
            } else {
                for (int x = x0; x < x1; x++) {
                    int tx = fu >> 16; int ty = fv >> 16;
                    fu += step_u; fv += step_v;
                    if ((unsigned)tx > (unsigned)max_tx) tx = (tx < 0) ? 0 : max_tx;
                    if ((unsigned)ty > (unsigned)max_ty) ty = (ty < 0) ? 0 : max_ty;
                    uint16_t px = tdata[ty * pw + tx];
                    if (px == 0) continue;
                    uint32_t sa = ((px >> 12) & 0xFu) * 17u;
                    uint32_t sr = ((px >> 8) & 0xFu) * 17u;
                    uint32_t sg = ((px >> 4) & 0xFu) * 17u;
                    uint32_t sb = (px & 0xFu) * 17u;
                    if (!no_tint) { sr = (sr * tr) >> 8; sg = (sg * tg) >> 8; sb = (sb * tb) >> 8; sa = (sa * ta) >> 8; }
                    plot_premul(&drow[x], is4444, sr, sg, sb, sa, additive);
                }
            }
        }
    }
}

static void rasterize_tri_tex(
    uint16_t* dst, int tw, int is4444,
    int cx0, int cy0, int cx1, int cy1,
    const MiyooTex* t,
    MiyooVert v0, MiyooVert v1, MiyooVert v2,
    int additive
) {
    if (v1.y < v0.y) { MiyooVert tmp = v0; v0 = v1; v1 = tmp; }
    if (v2.y < v0.y) { MiyooVert tmp = v0; v0 = v2; v2 = tmp; }
    if (v2.y < v1.y) { MiyooVert tmp = v1; v1 = v2; v2 = tmp; }

    float total_h = v2.y - v0.y;
    if (total_h < 0.001f) return;

    float dx1 = v1.x - v0.x, dy1 = v1.y - v0.y;
    float dx2 = v2.x - v0.x, dy2 = v2.y - v0.y;
    float det = dx1 * dy2 - dx2 * dy1;
    if (fabsf(det) < 0.001f) return;
    float inv_det = 1.0f / det;

    uint32_t tr = v0.rgba & 0xFFu;
    uint32_t tg = (v0.rgba >> 8) & 0xFFu;
    uint32_t tb = (v0.rgba >> 16) & 0xFFu;
    uint32_t ta = (v0.rgba >> 24) & 0xFFu;
    if (!additive && ta == 0u && tr == 0u && tg == 0u && tb == 0u) return;
    if (additive && tr == 0u && tg == 0u && tb == 0u) return;
    if (!is4444 && ta == 0u) additive = 1;

    int y_start = (int)ceilf(v0.y - 0.5f);
    int y_end = (int)ceilf(v2.y - 0.5f);
    if (y_start < cy0) y_start = cy0;
    if (y_end > cy1) y_end = cy1;
    if (y_start >= y_end) return;

    float u0 = v0.u * (float)t->phys_w, v0_ = v0.v * (float)t->phys_h;
    float u1 = v1.u * (float)t->phys_w, v1_ = v1.v * (float)t->phys_h;
    float u2 = v2.u * (float)t->phys_w, v2_ = v2.v * (float)t->phys_h;

    float du_dx = ((u1 - u0) * dy2 - (u2 - u0) * dy1) * inv_det;
    float du_dy = ((u2 - u0) * dx1 - (u1 - u0) * dx2) * inv_det;
    float dv_dx = ((v1_ - v0_) * dy2 - (v2_ - v0_) * dy1) * inv_det;
    float dv_dy = ((v2_ - v0_) * dx1 - (v1_ - v0_) * dx2) * inv_det;

    int32_t step_u = (int32_t)(du_dx * 65536.0f);
    int32_t step_v = (int32_t)(dv_dx * 65536.0f);

    int no_tint = (v0.rgba == 0xFFFFFFFFu);
    int uniform_fade = (tr == tg && tg == tb);
    uint32_t tr5 = (tr + 4u) >> 3; if (tr5 > 32u) tr5 = 32u;
    uint32_t tg5 = (tg + 4u) >> 3; if (tg5 > 32u) tg5 = 32u;
    uint32_t tb5 = (tb + 4u) >> 3; if (tb5 > 32u) tb5 = 32u;
    uint32_t inv_fade5 = 32u - ((ta + 4u) >> 3 > 32u ? 32u : ((ta + 4u) >> 3));

    TriTexJob job = {
        t, dst, tw, is4444, cx0, cx1, y_start, y_end,
        v0, v1, v2, total_h, u0, v0_, du_dx, du_dy, dv_dx, dv_dy,
        step_u, step_v, tr, tg, tb, ta, tr5, tg5, tb5, inv_fade5,
        no_tint, additive, uniform_fade
    };

    float min_x = v0.x; if (v1.x < min_x) min_x = v1.x; if (v2.x < min_x) min_x = v2.x;
    float max_x = v0.x; if (v1.x > max_x) max_x = v1.x; if (v2.x > max_x) max_x = v2.x;
    int bbox_w = (int)(max_x - min_x);
    int h = y_end - y_start;
    int core1_free = (__atomic_load_n(&s_pres_cpu_busy, __ATOMIC_ACQUIRE) == 0);
    if (!is4444 && core1_free && h >= 24 && bbox_w * h >= 12000) {
        int ym = (y_start + y_end) >> 1;
        s_rast_tri_job = job;
        s_rast_tri_job.y0 = ym;
        s_rast_tri_job.y1 = y_end;
        s_rast_job_type = 1;
        int prev = __atomic_exchange_n(&s_rast_state, 1, __ATOMIC_ACQ_REL);
        if (prev == 2) {
            pthread_mutex_lock(&s_rast_mtx);
            pthread_cond_signal(&s_rast_cond);
            pthread_mutex_unlock(&s_rast_mtx);
        }
        rasterize_tri_tex_rows(&job, y_start, ym);
        while (__atomic_load_n(&s_rast_state, __ATOMIC_ACQUIRE) == 1) {
            __asm__ __volatile__("yield" ::: "memory");
        }
    } else {
        rasterize_tri_tex_rows(&job, y_start, y_end);
    }
}

void miyoo_draw_tris_tex(
    int tex_handle,
    const MiyooVert* verts, int vcount,
    const int16_t* indices, int icount,
    int additive
) {
    if (tex_handle <= 0 || tex_handle >= MAX_TEXTURES || !verts || !indices || icount < 3) return;
    const MiyooTex* t = &s_tex[tex_handle];
    if (!t->used || !t->data) return;

    uint16_t* dst; int tw, th, is4444;
    get_target(&dst, &tw, &th, &is4444);
    if (!dst) return;

    int cx0, cy0, cx1, cy1;
    get_clip(tw, th, &cx0, &cy0, &cx1, &cy1);

    for (int i = 0; i + 2 < icount; ) {
        if (i + 5 < icount && indices[i + 1] == indices[i + 3] && indices[i + 2] == indices[i + 5]) {
            int i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2], i3 = indices[i + 4];
            if (i0 >= 0 && i0 < vcount && i1 >= 0 && i1 < vcount && i2 >= 0 && i2 < vcount && i3 >= 0 && i3 < vcount) {
                const MiyooVert* a = &verts[i0];
                const MiyooVert* b = &verts[i1];
                const MiyooVert* c = &verts[i2];
                const MiyooVert* d = &verts[i3];
                if (a->rgba == b->rgba && a->rgba == c->rgba && a->rgba == d->rgba &&
                    fabsf(a->y - b->y) < 0.05f && fabsf(c->y - d->y) < 0.05f &&
                    fabsf(a->x - c->x) < 0.05f && fabsf(b->x - d->x) < 0.05f &&
                    fabsf(a->v - b->v) < 1e-4f && fabsf(a->u - c->u) < 1e-4f) {
                    float dx = a->x, dy = a->y, dw = b->x - a->x, dh = c->y - a->y;
                    float sx = a->u * (float)t->log_w, sy = a->v * (float)t->log_h;
                    float sw = (b->u - a->u) * (float)t->log_w, sh = (c->v - a->v) * (float)t->log_h;
                    int flip = 0;
                    if (dw < 0.0f) { dx += dw; dw = -dw; sx += sw; sw = -sw; }
                    if (dh < 0.0f) { dy += dh; dh = -dh; sy += sh; sh = -sh; }
                    if (sw < 0.0f) { sx += sw; sw = -sw; flip |= 1; }
                    if (sh < 0.0f) { sy += sh; sh = -sh; flip |= 2; }
                    miyoo_draw_sprite(tex_handle, dx, dy, dw, dh, sx, sy, sw, sh, a->rgba, additive, flip);
                    if (s_prof_enabled) s_prof_quad_fast++;
                    i += 6;
                    continue;
                }
            }
        }
        int i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
        i += 3;
        if (i0 < 0 || i0 >= vcount || i1 < 0 || i1 >= vcount || i2 < 0 || i2 >= vcount) continue;
        uint64_t tt0 = s_prof_enabled ? prof_now_ns() : 0;
        rasterize_tri_tex(dst, tw, is4444, cx0, cy0, cx1, cy1, t, verts[i0], verts[i1], verts[i2], additive);
        if (s_prof_enabled) { s_prof_tritex_ns += prof_now_ns() - tt0; s_prof_tritex_calls++; }
    }
}

static void draw_line_clipped(
    uint16_t* dst, int tw, int is4444,
    int cx0, int cy0, int cx1, int cy1,
    MiyooVert v0, MiyooVert v1, int additive
) {
    int x0 = (int)roundf(v0.x), y0 = (int)roundf(v0.y);
    int x1 = (int)roundf(v1.x), y1 = (int)roundf(v1.y);
    uint32_t sr = v0.rgba & 0xFFu, sg = (v0.rgba >> 8) & 0xFFu, sb = (v0.rgba >> 16) & 0xFFu, sa = (v0.rgba >> 24) & 0xFFu;
    if (!is4444 && sa == 0u && (sr | sg | sb) != 0u) additive = 1;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (x0 >= cx0 && x0 < cx1 && y0 >= cy0 && y0 < cy1) {
            plot_premul(&dst[y0 * tw + x0], is4444, sr, sg, sb, sa, additive);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void rasterize_tri_color(
    uint16_t* dst, int tw, int is4444,
    int cx0, int cy0, int cx1, int cy1,
    MiyooVert v0, MiyooVert v1, MiyooVert v2,
    int additive
) {
    if (v1.y < v0.y) { MiyooVert tmp = v0; v0 = v1; v1 = tmp; }
    if (v2.y < v0.y) { MiyooVert tmp = v0; v0 = v2; v2 = tmp; }
    if (v2.y < v1.y) { MiyooVert tmp = v1; v1 = v2; v2 = tmp; }

    float total_h = v2.y - v0.y;
    if (total_h < 0.001f) return;

    uint32_t sr = v0.rgba & 0xFFu, sg = (v0.rgba >> 8) & 0xFFu, sb = (v0.rgba >> 16) & 0xFFu, sa = (v0.rgba >> 24) & 0xFFu;
    if (!is4444 && sa == 0u && (sr | sg | sb) != 0u) additive = 1;
    int y_start = (int)ceilf(v0.y - 0.5f);
    int y_end = (int)ceilf(v2.y - 0.5f);
    if (y_start < cy0) y_start = cy0;
    if (y_end > cy1) y_end = cy1;

    for (int y = y_start; y < y_end; y++) {
        float fy = (float)y + 0.5f;
        float xl = v0.x + (v2.x - v0.x) * ((fy - v0.y) / total_h);
        float xr;
        if (fy < v1.y) {
            float seg = v1.y - v0.y;
            if (seg < 0.001f) continue;
            xr = v0.x + (v1.x - v0.x) * ((fy - v0.y) / seg);
        } else {
            float seg = v2.y - v1.y;
            if (seg < 0.001f) continue;
            xr = v1.x + (v2.x - v1.x) * ((fy - v1.y) / seg);
        }
        if (xl > xr) { float tmp = xl; xl = xr; xr = tmp; }
        int x0 = (int)ceilf(xl - 0.5f);
        int x1 = (int)ceilf(xr - 0.5f);
        if (x0 < cx0) x0 = cx0;
        if (x1 > cx1) x1 = cx1;
        uint16_t* drow = dst + y * tw;
        for (int x = x0; x < x1; x++) {
            plot_premul(&drow[x], is4444, sr, sg, sb, sa, additive);
        }
    }
}

void miyoo_draw_tris_color(
    const MiyooVert* verts, int vcount,
    const int16_t* indices, int icount,
    int additive,
    int is_lines
) {
    if (!verts || !indices) return;
    uint64_t t0 = s_prof_enabled ? prof_now_ns() : 0;
    uint16_t* dst; int tw, th, is4444;
    get_target(&dst, &tw, &th, &is4444);
    if (!dst) return;

    int cx0, cy0, cx1, cy1;
    get_clip(tw, th, &cx0, &cy0, &cx1, &cy1);

    if (is_lines) {
        for (int i = 0; i + 1 < icount; i += 2) {
            int i0 = indices[i], i1 = indices[i + 1];
            if (i0 < 0 || i0 >= vcount || i1 < 0 || i1 >= vcount) continue;
            draw_line_clipped(dst, tw, is4444, cx0, cy0, cx1, cy1, verts[i0], verts[i1], additive);
        }
    } else {
        for (int i = 0; i + 2 < icount; i += 3) {
            int i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
            if (i0 < 0 || i0 >= vcount || i1 < 0 || i1 >= vcount || i2 < 0 || i2 >= vcount) continue;
            rasterize_tri_color(dst, tw, is4444, cx0, cy0, cx1, cy1, verts[i0], verts[i1], verts[i2], additive);
        }
    }
    if (s_prof_enabled) { s_prof_tricol_ns += prof_now_ns() - t0; s_prof_tricol_calls++; }
}

void miyoo_present(void) {
    if (s_prof_enabled) {
        s_prof_frames++;
        if (s_prof_frames >= 60) {
            double inv = 1.0 / (double)s_prof_frames;
            fprintf(stderr, "[GFX_PROF] spr=%.2fms (%u calls, %u 1:1, %.0fk px) | triTex=%.2fms (%u) | triCol=%.2fms | clr=%.2fms\n",
                s_prof_sprite_ns * 1e-6 * inv, s_prof_sprite_calls / s_prof_frames, s_prof_1to1_calls / s_prof_frames,
                (s_prof_sprite_px * inv) / 1000.0,
                s_prof_tritex_ns * 1e-6 * inv, s_prof_tritex_calls / s_prof_frames,
                s_prof_tricol_ns * 1e-6 * inv, s_prof_clear_ns * 1e-6 * inv);
            s_prof_sprite_ns = s_prof_tritex_ns = s_prof_tricol_ns = s_prof_clear_ns = 0;
            s_prof_sprite_calls = s_prof_tritex_calls = s_prof_tricol_calls = s_prof_quad_fast = s_prof_1to1_calls = 0;
            s_prof_sprite_px = 0;
            s_prof_frames = 0;
        }
    }

    /* Pick the free copy slot not currently being read by Core 1 presenter (zero wait!) */
    pthread_mutex_lock(&s_pres_mtx);
    int slot = (s_pres_active_idx == 0) ? 1 : 0;
    s_pres_write_idx = slot;
    pthread_mutex_unlock(&s_pres_mtx);

    memcpy(s_pres_copy[slot], s_backbuf, SCREEN_W * SCREEN_H * sizeof(uint16_t));

    pthread_mutex_lock(&s_pres_mtx);
    s_pres_latest_idx = slot;
    pthread_cond_signal(&s_pres_cond);
    pthread_mutex_unlock(&s_pres_mtx);
}
