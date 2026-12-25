#define _GNU_SOURCE
#include "peggle_miyoo.h"

#include <fcntl.h>
#include <linux/soundcard.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <mi_sys.h>
#include <mi_ao.h>

#define MAX_SFX 256
#define MAX_VOICES 32
#define MAX_STREAMS 8
#define MIX_FRAMES 1024
#define STREAM_RING_FRAMES 65536
#define STREAM_RING_MASK (STREAM_RING_FRAMES - 1)

typedef struct {
    int used;
    int16_t* pcm;
    int frames;
    int channels;
    int sample_rate;
} SfxClip;

typedef struct {
    int active; /* 0=stopped, 1=playing, 2=paused */
    int sfx_id;
    uint64_t pos_fp;   /* 48.16 fixed point frame index */
    uint32_t step_fp;  /* 16.16 fixed point step */
    float vol_l;
    float vol_r;
    int loop;
} SfxVoice;

typedef struct {
    int used;
    int state; /* 0=stopped, 1=playing, 2=paused */
    int sample_rate;
    int channels;
    float volume;
    int16_t* ring; /* interleaved stereo frames */
    int rd;
    int wr;
    int count;
    int pending_chunks;
    uint32_t frac_fp;
    uint32_t step_fp;
} PcmStream;

static SfxClip s_sfx[MAX_SFX];
static SfxVoice s_voices[MAX_VOICES];
static PcmStream s_streams[MAX_STREAMS];

static pthread_mutex_t s_aud_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_t s_aud_thread;
static int s_aud_running = 0;
static int s_use_miao = 0;
static int s_dsp_fd = -1;
static int s_dsp_mono = 0;
static int s_out_rate = 48000;

static void* audio_thread_main(void* arg) {
    (void)arg;
    int32_t mix[MIX_FRAMES * 2];
    int16_t out[MIX_FRAMES * 2];
    int16_t out_mono[MIX_FRAMES];

    while (s_aud_running) {
        memset(mix, 0, sizeof(mix));

        pthread_mutex_lock(&s_aud_mtx);
        /* Mix SFX voices with per-voice pitch, stereo pan, and linear interpolation */
        for (int v = 0; v < MAX_VOICES; v++) {
            SfxVoice* vc = &s_voices[v];
            if (vc->active != 1) continue;
            SfxClip* cl = &s_sfx[vc->sfx_id];
            if (!cl->used || !cl->pcm || cl->frames <= 0) {
                vc->active = 0;
                continue;
            }
            int32_t gl = (int32_t)(vc->vol_l * 256.0f);
            int32_t gr = (int32_t)(vc->vol_r * 256.0f);
            int last_frame = cl->frames - 1;
            for (int i = 0; i < MIX_FRAMES; i++) {
                int idx = (int)(vc->pos_fp >> 16);
                if (idx >= cl->frames) {
                    if (vc->loop) {
                        vc->pos_fp -= ((uint64_t)cl->frames << 16);
                        idx = (int)(vc->pos_fp >> 16);
                        if (idx >= cl->frames) { vc->pos_fp = 0; idx = 0; }
                    } else {
                        vc->active = 0;
                        break;
                    }
                }
                int idx1 = (idx < last_frame) ? (idx + 1) : (vc->loop ? 0 : idx);
                int32_t frac = (int32_t)(vc->pos_fp & 0xFFFFu);
                int32_t sl, sr;
                if (cl->channels == 1) {
                    int32_t s0 = cl->pcm[idx];
                    int32_t s1 = cl->pcm[idx1];
                    sl = sr = s0 + (((s1 - s0) * frac) >> 16);
                } else {
                    int32_t l0 = cl->pcm[idx * 2];
                    int32_t r0 = cl->pcm[idx * 2 + 1];
                    int32_t l1 = cl->pcm[idx1 * 2];
                    int32_t r1 = cl->pcm[idx1 * 2 + 1];
                    sl = l0 + (((l1 - l0) * frac) >> 16);
                    sr = r0 + (((r1 - r0) * frac) >> 16);
                }
                mix[i * 2]     += (sl * gl) >> 8;
                mix[i * 2 + 1] += (sr * gr) >> 8;
                vc->pos_fp += vc->step_fp;
            }
        }

        /* Mix PCM streams (VorbisMusicPlayer) with linear interpolation */
        for (int s = 0; s < MAX_STREAMS; s++) {
            PcmStream* st = &s_streams[s];
            if (!st->used || st->state != 1 || !st->ring) continue;
            int32_t g = (int32_t)(st->volume * 256.0f);
            if (st->step_fp == 65536u && st->frac_fp == 0u) {
                /* 1:1 fast path (e.g. 48kHz music on 48kHz MI_AO) */
                for (int i = 0; i < MIX_FRAMES; i++) {
                    if (st->count <= 0) break;
                    int32_t sl = st->ring[st->rd * 2];
                    int32_t sr = st->ring[st->rd * 2 + 1];
                    mix[i * 2]     += (sl * g) >> 8;
                    mix[i * 2 + 1] += (sr * g) >> 8;
                    st->rd = (st->rd + 1) & STREAM_RING_MASK;
                    st->count--;
                }
            } else {
                for (int i = 0; i < MIX_FRAMES; i++) {
                    if (st->count <= 0) break;
                    int rd0 = st->rd;
                    int rd1 = (st->count > 1) ? ((rd0 + 1) & STREAM_RING_MASK) : rd0;
                    int32_t frac = (int32_t)(st->frac_fp & 0xFFFFu);
                    int32_t l0 = st->ring[rd0 * 2];
                    int32_t r0 = st->ring[rd0 * 2 + 1];
                    int32_t l1 = st->ring[rd1 * 2];
                    int32_t r1 = st->ring[rd1 * 2 + 1];
                    int32_t sl = l0 + (((l1 - l0) * frac) >> 16);
                    int32_t sr = r0 + (((r1 - r0) * frac) >> 16);
                    mix[i * 2]     += (sl * g) >> 8;
                    mix[i * 2 + 1] += (sr * g) >> 8;
                    st->frac_fp += st->step_fp;
                    uint32_t adv = st->frac_fp >> 16;
                    if (adv > 0) {
                        st->frac_fp &= 0xFFFFu;
                        if ((int)adv > st->count) adv = (uint32_t)st->count;
                        st->rd = (st->rd + (int)adv) & STREAM_RING_MASK;
                        st->count -= (int)adv;
                    }
                }
            }
            /* Approximate pending buffers (4096 frames per chunk) */
            st->pending_chunks = (st->count + 4095) / 4096;
        }
        pthread_mutex_unlock(&s_aud_mtx);

        /* Soft clamp to int16 */
        for (int i = 0; i < MIX_FRAMES * 2; i++) {
            int32_t v = mix[i];
            if (v > 32767) v = 32767;
            else if (v < -32768) v = -32768;
            out[i] = (int16_t)v;
        }

        if (s_use_miao) {
            MI_AUDIO_Frame_t frm;
            memset(&frm, 0, sizeof(frm));
            frm.eBitwidth = E_MI_AUDIO_BIT_WIDTH_16;
            frm.eSoundmode = E_MI_AUDIO_SOUND_MODE_STEREO;
            frm.apVirAddr[0] = out;
            frm.u32Len = sizeof(out);
            MI_S32 r = MI_AO_SendFrame(0, 0, &frm, 250);
            if (r != 0 && s_aud_running) {
                usleep(5000);
            }
        } else if (s_dsp_fd >= 0) {
            if (s_dsp_mono) {
                for (int i = 0; i < MIX_FRAMES; i++) {
                    out_mono[i] = (int16_t)(((int32_t)out[i * 2] + (int32_t)out[i * 2 + 1]) >> 1);
                }
                ssize_t w = write(s_dsp_fd, out_mono, sizeof(out_mono));
                (void)w;
            } else {
                ssize_t w = write(s_dsp_fd, out, sizeof(out));
                (void)w;
            }
        } else {
            usleep(11000);
        }
    }
    return NULL;
}

static int init_miao_device(void) {
    MI_SYS_Init();

    MI_AUDIO_Attr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.eBitwidth = E_MI_AUDIO_BIT_WIDTH_16;
    attr.eWorkmode = E_MI_AUDIO_MODE_I2S_MASTER;
    attr.u32FrmNum = 6;
    attr.u32PtNumPerFrm = MIX_FRAMES;
    attr.u32ChnCnt = 2;
    attr.u32CodecChnCnt = 2;
    attr.eSoundmode = E_MI_AUDIO_SOUND_MODE_STEREO;
    /* SigmaStar SSD202D native I2S PLL is 12.288 MHz = 256 * 48000 Hz (measured ratio 1.0014x). */
    attr.eSamplerate = E_MI_AUDIO_SAMPLE_RATE_48000;

    MI_S32 r = -1;
    for (int attempt = 0; attempt < 10; attempt++) {
        r = MI_AO_SetPubAttr(0, &attr);
        if (r == 0) break;
        usleep(100000);
    }
    if (r != 0) {
        if (getenv("PEGGLE_DEBUG")) {
            fprintf(stderr, "[AUDIO] MI_AO_SetPubAttr failed: 0x%x\n", (unsigned)r);
        }
        MI_SYS_Exit();
        return -1;
    }
    r = MI_AO_Enable(0);
    if (r != 0) {
        if (getenv("PEGGLE_DEBUG")) {
            fprintf(stderr, "[AUDIO] MI_AO_Enable failed: 0x%x\n", (unsigned)r);
        }
        MI_SYS_Exit();
        return -1;
    }
    r = MI_AO_EnableChn(0, 0);
    if (r != 0) {
        if (getenv("PEGGLE_DEBUG")) {
            fprintf(stderr, "[AUDIO] MI_AO_EnableChn failed: 0x%x\n", (unsigned)r);
        }
        MI_AO_Disable(0);
        MI_SYS_Exit();
        return -1;
    }
    /* Do NOT call MI_AO_SetVolume here: OnionOS stop_audioserver.sh (set_snd_level) and keymon own hardware volume. */
    s_use_miao = 1;
    s_out_rate = 48000;
    if (getenv("PEGGLE_DEBUG")) {
        fprintf(stderr, "[AUDIO] MI_AO opened: 48000 Hz 16-bit stereo ChnCnt=2 PtNum=%d\n", MIX_FRAMES);
    }
    return 0;
}

int miyoo_audio_init(int sample_rate) {
    if (s_aud_running) return 0;
    (void)sample_rate;
    memset(s_sfx, 0, sizeof(s_sfx));
    memset(s_voices, 0, sizeof(s_voices));
    memset(s_streams, 0, sizeof(s_streams));
    s_use_miao = 0;
    s_dsp_fd = -1;
    s_dsp_mono = 0;
    s_out_rate = 48000;

    if (init_miao_device() != 0) {
        /* Fallback: /dev/dsp in MONO (SigmaStar kernel mi_alsa stereo plays at 0.5x speed!) */
        s_dsp_fd = open("/dev/dsp", O_WRONLY);
        if (s_dsp_fd >= 0) {
            int fmt = AFMT_S16_LE;
            int ch = 1;
            int rate = 48000;
            int frag = (6 << 16) | 11; /* 6 fragments of 2048 bytes (1024 mono frames) */
            ioctl(s_dsp_fd, SNDCTL_DSP_SETFRAGMENT, &frag);
            ioctl(s_dsp_fd, SNDCTL_DSP_SETFMT, &fmt);
            ioctl(s_dsp_fd, SNDCTL_DSP_CHANNELS, &ch);
            ioctl(s_dsp_fd, SNDCTL_DSP_SPEED, &rate);
            s_dsp_mono = (ch == 1);
            if (rate > 0) s_out_rate = rate;
            if (getenv("PEGGLE_DEBUG")) {
                fprintf(stderr, "[AUDIO] Fallback /dev/dsp opened: fmt=0x%x ch=%d rate=%d\n", fmt, ch, s_out_rate);
            }
        } else if (getenv("PEGGLE_DEBUG")) {
            fprintf(stderr, "[AUDIO] Both MI_AO and /dev/dsp failed!\n");
        }
    }

    s_aud_running = 1;
    pthread_create(&s_aud_thread, NULL, audio_thread_main, NULL);
    return 0;
}

void miyoo_audio_shutdown(void) {
    if (!s_aud_running) return;
    s_aud_running = 0;
    pthread_join(s_aud_thread, NULL);
    if (s_use_miao) {
        MI_AO_DisableChn(0, 0);
        MI_AO_Disable(0);
        MI_SYS_Exit();
        s_use_miao = 0;
    }
    if (s_dsp_fd >= 0) {
        close(s_dsp_fd);
        s_dsp_fd = -1;
    }
    pthread_mutex_lock(&s_aud_mtx);
    for (int i = 1; i < MAX_SFX; i++) {
        if (s_sfx[i].pcm) { free(s_sfx[i].pcm); s_sfx[i].pcm = NULL; }
        s_sfx[i].used = 0;
    }
    for (int i = 0; i < MAX_STREAMS; i++) {
        if (s_streams[i].ring) { free(s_streams[i].ring); s_streams[i].ring = NULL; }
        s_streams[i].used = 0;
    }
    pthread_mutex_unlock(&s_aud_mtx);
}

int miyoo_sfx_load_pcm(const int16_t* pcm, int frame_count, int channels, int sample_rate) {
    if (!pcm || frame_count <= 0 || (channels != 1 && channels != 2) || sample_rate <= 0) return 0;
    /* Downsample SFX on-the-fly to <=22050 Hz mono OUTSIDE audio mutex:
     * Cuts 101 SFX RAM footprint from ~23.8 MB -> ~6.8 MB (~17 MB freed for cached textures)
     * while preserving stereo panning (vol_l/vol_r) and 48 kHz stereo MI_AO output for music. */
    int out_rate = (sample_rate > 22050) ? 22050 : sample_rate;
    int out_frames;
    int16_t* copy = NULL;

    if (sample_rate == 44100 && out_rate == 22050) {
        /* Exact 2:1 box-averaged downsample (natural low-pass anti-aliasing) */
        out_frames = (frame_count + 1) >> 1;
        if (out_frames < 1) out_frames = 1;
        copy = (int16_t*)malloc((size_t)out_frames * sizeof(int16_t));
        if (!copy) return 0;
        if (channels == 2) {
            for (int i = 0; i < out_frames; i++) {
                int s0 = i * 2;
                int s1 = (s0 + 1 < frame_count) ? (s0 + 1) : s0;
                int32_t sum = (int32_t)pcm[s0 * 2] + (int32_t)pcm[s0 * 2 + 1]
                            + (int32_t)pcm[s1 * 2] + (int32_t)pcm[s1 * 2 + 1];
                copy[i] = (int16_t)((sum + 2) >> 2);
            }
        } else {
            for (int i = 0; i < out_frames; i++) {
                int s0 = i * 2;
                int s1 = (s0 + 1 < frame_count) ? (s0 + 1) : s0;
                copy[i] = (int16_t)(((int32_t)pcm[s0] + (int32_t)pcm[s1] + 1) >> 1);
            }
        }
    } else if (sample_rate > 22050) {
        out_frames = (int)(((int64_t)frame_count * out_rate + (sample_rate >> 1)) / sample_rate);
        if (out_frames < 1) out_frames = 1;
        copy = (int16_t*)malloc((size_t)out_frames * sizeof(int16_t));
        if (!copy) return 0;
        double ratio = (double)sample_rate / (double)out_rate;
        for (int i = 0; i < out_frames; i++) {
            double pos = i * ratio;
            int idx0 = (int)pos;
            if (idx0 >= frame_count) idx0 = frame_count - 1;
            int idx1 = (idx0 + 1 < frame_count) ? (idx0 + 1) : idx0;
            double f = pos - (double)idx0;
            int32_t v0 = (channels == 2) ? (((int32_t)pcm[idx0 * 2] + (int32_t)pcm[idx0 * 2 + 1]) >> 1) : pcm[idx0];
            int32_t v1 = (channels == 2) ? (((int32_t)pcm[idx1 * 2] + (int32_t)pcm[idx1 * 2 + 1]) >> 1) : pcm[idx1];
            copy[i] = (int16_t)(v0 + (int32_t)((v1 - v0) * f));
        }
    } else {
        out_frames = frame_count;
        copy = (int16_t*)malloc((size_t)out_frames * sizeof(int16_t));
        if (!copy) return 0;
        if (channels == 2) {
            for (int i = 0; i < out_frames; i++) {
                copy[i] = (int16_t)(((int32_t)pcm[i * 2] + (int32_t)pcm[i * 2 + 1] + 1) >> 1);
            }
        } else {
            memcpy(copy, pcm, (size_t)out_frames * sizeof(int16_t));
        }
    }

    pthread_mutex_lock(&s_aud_mtx);
    int id = 0;
    for (int i = 1; i < MAX_SFX; i++) {
        if (!s_sfx[i].used) {
            s_sfx[i].used = 1;
            s_sfx[i].pcm = copy;
            s_sfx[i].frames = out_frames;
            s_sfx[i].channels = 1;
            s_sfx[i].sample_rate = out_rate;
            id = i;
            break;
        }
    }
    pthread_mutex_unlock(&s_aud_mtx);
    if (id == 0) free(copy);
    return id;
}

void miyoo_sfx_unload(int sfx_handle) {
    if (sfx_handle <= 0 || sfx_handle >= MAX_SFX) return;
    pthread_mutex_lock(&s_aud_mtx);
    for (int v = 0; v < MAX_VOICES; v++) {
        if (s_voices[v].sfx_id == sfx_handle) s_voices[v].active = 0;
    }
    if (s_sfx[sfx_handle].pcm) {
        free(s_sfx[sfx_handle].pcm);
        s_sfx[sfx_handle].pcm = NULL;
    }
    s_sfx[sfx_handle].used = 0;
    pthread_mutex_unlock(&s_aud_mtx);
}

static void apply_voice_params(SfxVoice* vc, int sfx_rate, float volume, float pan, float pitch_octaves, int loop) {
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    if (pan < -1.0f) pan = -1.0f;
    if (pan > 1.0f) pan = 1.0f;
    vc->vol_l = volume * (pan > 0.0f ? (1.0f - pan) : 1.0f);
    vc->vol_r = volume * (pan < 0.0f ? (1.0f + pan) : 1.0f);
    double rate_mul = pow(2.0, (double)pitch_octaves);
    double step = ((double)sfx_rate / (double)s_out_rate) * rate_mul;
    if (step < 0.1) step = 0.1;
    if (step > 8.0) step = 8.0;
    vc->step_fp = (uint32_t)(step * 65536.0 + 0.5);
    vc->loop = loop ? 1 : 0;
}

int miyoo_sfx_play(int sfx_handle, float volume, float pan, float pitch_octaves, int loop) {
    if (sfx_handle <= 0 || sfx_handle >= MAX_SFX) return -1;
    pthread_mutex_lock(&s_aud_mtx);
    if (!s_sfx[sfx_handle].used) {
        pthread_mutex_unlock(&s_aud_mtx);
        return -1;
    }
    int slot = -1;
    for (int v = 0; v < MAX_VOICES; v++) {
        if (s_voices[v].active == 0) { slot = v; break; }
    }
    if (slot < 0) slot = 0; /* steal oldest */
    SfxVoice* vc = &s_voices[slot];
    vc->sfx_id = sfx_handle;
    vc->pos_fp = 0;
    apply_voice_params(vc, s_sfx[sfx_handle].sample_rate, volume, pan, pitch_octaves, loop);
    vc->active = 1;
    pthread_mutex_unlock(&s_aud_mtx);
    return slot;
}

void miyoo_sfx_voice_update(int voice_id, float volume, float pan, float pitch_octaves, int loop) {
    if (voice_id < 0 || voice_id >= MAX_VOICES) return;
    pthread_mutex_lock(&s_aud_mtx);
    SfxVoice* vc = &s_voices[voice_id];
    if (vc->active != 0 && vc->sfx_id > 0 && s_sfx[vc->sfx_id].used) {
        apply_voice_params(vc, s_sfx[vc->sfx_id].sample_rate, volume, pan, pitch_octaves, loop);
    }
    pthread_mutex_unlock(&s_aud_mtx);
}

void miyoo_sfx_voice_stop(int voice_id) {
    if (voice_id < 0 || voice_id >= MAX_VOICES) return;
    pthread_mutex_lock(&s_aud_mtx);
    s_voices[voice_id].active = 0;
    pthread_mutex_unlock(&s_aud_mtx);
}

void miyoo_sfx_voice_pause(int voice_id, int paused) {
    if (voice_id < 0 || voice_id >= MAX_VOICES) return;
    pthread_mutex_lock(&s_aud_mtx);
    if (paused && s_voices[voice_id].active == 1) s_voices[voice_id].active = 2;
    else if (!paused && s_voices[voice_id].active == 2) s_voices[voice_id].active = 1;
    pthread_mutex_unlock(&s_aud_mtx);
}

int miyoo_sfx_voice_state(int voice_id) {
    if (voice_id < 0 || voice_id >= MAX_VOICES) return 0;
    return s_voices[voice_id].active;
}

int miyoo_stream_create(int sample_rate, int channels) {
    pthread_mutex_lock(&s_aud_mtx);
    int id = -1;
    for (int i = 0; i < MAX_STREAMS; i++) {
        if (!s_streams[i].used) {
            s_streams[i].ring = (int16_t*)calloc(STREAM_RING_FRAMES * 2, sizeof(int16_t));
            if (s_streams[i].ring) {
                s_streams[i].used = 1;
                s_streams[i].state = 0;
                s_streams[i].sample_rate = (sample_rate > 0) ? sample_rate : 44100;
                s_streams[i].channels = (channels == 1) ? 1 : 2;
                s_streams[i].volume = 1.0f;
                s_streams[i].rd = s_streams[i].wr = s_streams[i].count = 0;
                s_streams[i].pending_chunks = 0;
                s_streams[i].frac_fp = 0;
                s_streams[i].step_fp = (uint32_t)(((double)s_streams[i].sample_rate / (double)s_out_rate) * 65536.0 + 0.5);
                id = i;
            }
            break;
        }
    }
    pthread_mutex_unlock(&s_aud_mtx);
    return id;
}

void miyoo_stream_destroy(int stream_id) {
    if (stream_id < 0 || stream_id >= MAX_STREAMS) return;
    pthread_mutex_lock(&s_aud_mtx);
    if (s_streams[stream_id].ring) {
        free(s_streams[stream_id].ring);
        s_streams[stream_id].ring = NULL;
    }
    s_streams[stream_id].used = 0;
    s_streams[stream_id].state = 0;
    pthread_mutex_unlock(&s_aud_mtx);
}

int miyoo_stream_submit(int stream_id, const int16_t* pcm, int byte_count) {
    if (stream_id < 0 || stream_id >= MAX_STREAMS || !pcm || byte_count <= 0) return 0;
    pthread_mutex_lock(&s_aud_mtx);
    PcmStream* st = &s_streams[stream_id];
    if (!st->used || !st->ring) {
        pthread_mutex_unlock(&s_aud_mtx);
        return 0;
    }
    int frames = byte_count / (st->channels * 2);
    int written = 0;
    for (int i = 0; i < frames; i++) {
        if (st->count >= STREAM_RING_FRAMES) break;
        if (st->channels == 1) {
            st->ring[st->wr * 2] = pcm[i];
            st->ring[st->wr * 2 + 1] = pcm[i];
        } else {
            st->ring[st->wr * 2] = pcm[i * 2];
            st->ring[st->wr * 2 + 1] = pcm[i * 2 + 1];
        }
        st->wr = (st->wr + 1) & STREAM_RING_MASK;
        st->count++;
        written++;
    }
    st->pending_chunks = (st->count + 4095) / 4096;
    pthread_mutex_unlock(&s_aud_mtx);
    return written;
}

void miyoo_stream_play(int stream_id) {
    if (stream_id < 0 || stream_id >= MAX_STREAMS) return;
    pthread_mutex_lock(&s_aud_mtx);
    if (s_streams[stream_id].used) s_streams[stream_id].state = 1;
    pthread_mutex_unlock(&s_aud_mtx);
}

void miyoo_stream_stop(int stream_id) {
    if (stream_id < 0 || stream_id >= MAX_STREAMS) return;
    pthread_mutex_lock(&s_aud_mtx);
    if (s_streams[stream_id].used) {
        s_streams[stream_id].state = 0;
        s_streams[stream_id].rd = s_streams[stream_id].wr = s_streams[stream_id].count = 0;
        s_streams[stream_id].pending_chunks = 0;
    }
    pthread_mutex_unlock(&s_aud_mtx);
}

void miyoo_stream_pause(int stream_id, int paused) {
    if (stream_id < 0 || stream_id >= MAX_STREAMS) return;
    pthread_mutex_lock(&s_aud_mtx);
    if (s_streams[stream_id].used) {
        if (paused && s_streams[stream_id].state == 1) s_streams[stream_id].state = 2;
        else if (!paused && s_streams[stream_id].state == 2) s_streams[stream_id].state = 1;
    }
    pthread_mutex_unlock(&s_aud_mtx);
}

void miyoo_stream_set_volume(int stream_id, float volume) {
    if (stream_id < 0 || stream_id >= MAX_STREAMS) return;
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    s_streams[stream_id].volume = volume;
}

int miyoo_stream_pending_buffers(int stream_id) {
    if (stream_id < 0 || stream_id >= MAX_STREAMS) return 0;
    return s_streams[stream_id].pending_chunks;
}

int miyoo_stream_state(int stream_id) {
    if (stream_id < 0 || stream_id >= MAX_STREAMS) return 0;
    return s_streams[stream_id].state;
}
