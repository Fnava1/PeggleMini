#ifndef PEGGLE_MIYOO_H
#define PEGGLE_MIYOO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Button bitmask matching Miyoo Mini / Plus physical controls */
#define MIYOO_BTN_UP     (1u << 0)
#define MIYOO_BTN_DOWN   (1u << 1)
#define MIYOO_BTN_LEFT   (1u << 2)
#define MIYOO_BTN_RIGHT  (1u << 3)
#define MIYOO_BTN_A      (1u << 4)
#define MIYOO_BTN_B      (1u << 5)
#define MIYOO_BTN_X      (1u << 6)
#define MIYOO_BTN_Y      (1u << 7)
#define MIYOO_BTN_L1     (1u << 8)
#define MIYOO_BTN_R1     (1u << 9)
#define MIYOO_BTN_L2     (1u << 10)
#define MIYOO_BTN_R2     (1u << 11)
#define MIYOO_BTN_START  (1u << 12)
#define MIYOO_BTN_SELECT (1u << 13)
#define MIYOO_BTN_MENU   (1u << 14)

typedef struct {
    float x;
    float y;
    float u;
    float v;
    uint32_t rgba; /* R | (G<<8) | (B<<16) | (A<<24) premultiplied or straight */
} MiyooVert;

/* Lifecycle & system */
int  miyoo_init(int target_w, int target_h);
void miyoo_shutdown(void);
int  miyoo_should_exit(void);
void miyoo_request_exit(void);
int  miyoo_is_lid_closed(void);
uint64_t miyoo_time_ns(void);
void miyoo_sleep_until_ns(uint64_t target_ns);

/* Input */
uint32_t miyoo_poll_input(void);

/* Image decode & Textures */
uint32_t* miyoo_decode_image(const uint8_t* data, int len, int* out_w, int* out_h);
void      miyoo_free_decoded(uint32_t* pixels);

int  miyoo_tex_create(int log_w, int log_h, const uint32_t* rgba_premul, int allow_downscale);
int  miyoo_tex_load_file(const char* color_path, const char* alpha_path, int is_premultiplied, int allow_downscale, int* out_w, int* out_h);
int  miyoo_tex_load_file_scaled(const char* color_path, const char* alpha_path, int is_premultiplied, int log_w, int log_h, int phys_w, int phys_h);
void miyoo_tex_update(int handle, int log_w, int log_h, const uint32_t* rgba_premul);
void miyoo_tex_destroy(int handle);

/* Offscreen RenderTarget2D (handle > 0; 0 = main 640x480 backbuffer) */
int  miyoo_rt_create(int w, int h);
void miyoo_rt_destroy(int handle);
void miyoo_rt_bind(int handle);

/* Drawing */
void miyoo_clear(uint32_t rgba);
void miyoo_set_clip(int enabled, int x, int y, int w, int h);
void miyoo_draw_sprite(
    int tex_handle,
    float dx, float dy, float dw, float dh,
    float sx, float sy, float sw, float sh,
    uint32_t tint_rgba,
    int additive,
    int flip_flags /* bit0=H, bit1=V */
);
void miyoo_draw_tris_tex(
    int tex_handle,
    const MiyooVert* verts, int vcount,
    const int16_t* indices, int icount,
    int additive
);
void miyoo_draw_tris_color(
    const MiyooVert* verts, int vcount,
    const int16_t* indices, int icount,
    int additive,
    int is_lines
);
void miyoo_present(void);

/* Audio */
int  miyoo_audio_init(int sample_rate);
void miyoo_audio_shutdown(void);
int  miyoo_sfx_load_pcm(const int16_t* pcm, int frame_count, int channels, int sample_rate);
void miyoo_sfx_unload(int sfx_handle);
int  miyoo_sfx_play(int sfx_handle, float volume, float pan, float pitch_octaves, int loop);
void miyoo_sfx_voice_update(int voice_id, float volume, float pan, float pitch_octaves, int loop);
void miyoo_sfx_voice_stop(int voice_id);
void miyoo_sfx_voice_pause(int voice_id, int paused);
int  miyoo_sfx_voice_state(int voice_id); /* 0=Stopped, 1=Playing, 2=Paused */

int  miyoo_stream_create(int sample_rate, int channels);
void miyoo_stream_destroy(int stream_id);
int  miyoo_stream_submit(int stream_id, const int16_t* pcm, int byte_count);
void miyoo_stream_play(int stream_id);
void miyoo_stream_stop(int stream_id);
void miyoo_stream_pause(int stream_id, int paused);
void miyoo_stream_set_volume(int stream_id, float volume);
int  miyoo_stream_pending_buffers(int stream_id);
int  miyoo_stream_state(int stream_id); /* 0=Stopped, 1=Playing, 2=Paused */

#ifdef __cplusplus
}
#endif

#endif /* PEGGLE_MIYOO_H */
