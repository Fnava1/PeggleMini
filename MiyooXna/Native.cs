using System;
using System.Runtime.InteropServices;

namespace MiyooBackend
{
    [StructLayout(LayoutKind.Sequential)]
    public struct MiyooVert
    {
        public float X;
        public float Y;
        public float U;
        public float V;
        public uint Rgba;
    }

    public static class Native
    {
        private const string LIB = "peggle_miyoo";

        public const uint BTN_UP     = 1u << 0;
        public const uint BTN_DOWN   = 1u << 1;
        public const uint BTN_LEFT   = 1u << 2;
        public const uint BTN_RIGHT  = 1u << 3;
        public const uint BTN_A      = 1u << 4;
        public const uint BTN_B      = 1u << 5;
        public const uint BTN_X      = 1u << 6;
        public const uint BTN_Y      = 1u << 7;
        public const uint BTN_L1     = 1u << 8;
        public const uint BTN_R1     = 1u << 9;
        public const uint BTN_L2     = 1u << 10;
        public const uint BTN_R2     = 1u << 11;
        public const uint BTN_START  = 1u << 12;
        public const uint BTN_SELECT = 1u << 13;
        public const uint BTN_MENU   = 1u << 14;

        [DllImport(LIB)] public static extern int miyoo_init(int targetW, int targetH);
        [DllImport(LIB)] public static extern void miyoo_shutdown();
        [DllImport(LIB)] public static extern int miyoo_should_exit();
        [DllImport(LIB)] public static extern void miyoo_request_exit();
        [DllImport(LIB)] public static extern int miyoo_is_lid_closed();
        [DllImport(LIB)] public static extern ulong miyoo_time_ns();
        [DllImport(LIB)] public static extern void miyoo_sleep_until_ns(ulong targetNs);

        [DllImport(LIB)] public static extern uint miyoo_poll_input();

        [DllImport(LIB)] public static extern unsafe uint* miyoo_decode_image(byte* data, int len, out int outW, out int outH);
        [DllImport(LIB)] public static extern unsafe void miyoo_free_decoded(uint* pixels);

        [DllImport(LIB)] public static extern unsafe int miyoo_tex_create(int logW, int logH, uint* rgbaPremul, int allowDownscale);
        [DllImport(LIB, CharSet = CharSet.Ansi)] public static extern int miyoo_tex_load_file(string colorPath, string alphaPath, int isPremultiplied, int allowDownscale, out int outW, out int outH);
        [DllImport(LIB, CharSet = CharSet.Ansi)] public static extern int miyoo_tex_load_file_scaled(string colorPath, string alphaPath, int isPremultiplied, int logW, int logH, int physW, int physH);
        [DllImport(LIB)] public static extern unsafe void miyoo_tex_update(int handle, int logW, int logH, uint* rgbaPremul);
        [DllImport(LIB)] public static extern void miyoo_tex_destroy(int handle);

        [DllImport(LIB)] public static extern int miyoo_rt_create(int w, int h);
        [DllImport(LIB)] public static extern void miyoo_rt_destroy(int handle);
        [DllImport(LIB)] public static extern void miyoo_rt_bind(int handle);

        [DllImport(LIB)] public static extern void miyoo_clear(uint rgba);
        [DllImport(LIB)] public static extern void miyoo_set_clip(int enabled, int x, int y, int w, int h);
        [DllImport(LIB)] public static extern void miyoo_draw_sprite(
            int texHandle,
            float dx, float dy, float dw, float dh,
            float sx, float sy, float sw, float sh,
            uint tintRgba, int additive, int flipFlags);
        [DllImport(LIB)] public static extern unsafe void miyoo_draw_tris_tex(
            int texHandle, MiyooVert* verts, int vcount, short* indices, int icount, int additive);
        [DllImport(LIB)] public static extern unsafe void miyoo_draw_tris_color(
            MiyooVert* verts, int vcount, short* indices, int icount, int additive, int isLines);
        [DllImport(LIB)] public static extern void miyoo_present();

        [DllImport(LIB)] public static extern unsafe int miyoo_sfx_load_pcm(short* pcm, int frameCount, int channels, int sampleRate);
        [DllImport(LIB)] public static extern void miyoo_sfx_unload(int sfxHandle);
        [DllImport(LIB)] public static extern int miyoo_sfx_play(int sfxHandle, float volume, float pan, float pitchOctaves, int loop);
        [DllImport(LIB)] public static extern void miyoo_sfx_voice_update(int voiceId, float volume, float pan, float pitchOctaves, int loop);
        [DllImport(LIB)] public static extern void miyoo_sfx_voice_stop(int voiceId);
        [DllImport(LIB)] public static extern void miyoo_sfx_voice_pause(int voiceId, int paused);
        [DllImport(LIB)] public static extern int miyoo_sfx_voice_state(int voiceId);

        [DllImport(LIB)] public static extern int miyoo_stream_create(int sampleRate, int channels);
        [DllImport(LIB)] public static extern void miyoo_stream_destroy(int streamId);
        [DllImport(LIB)] public static extern unsafe int miyoo_stream_submit(int streamId, short* pcm, int byteCount);
        [DllImport(LIB)] public static extern void miyoo_stream_play(int streamId);
        [DllImport(LIB)] public static extern void miyoo_stream_stop(int streamId);
        [DllImport(LIB)] public static extern void miyoo_stream_pause(int streamId, int paused);
        [DllImport(LIB)] public static extern void miyoo_stream_set_volume(int streamId, float volume);
        [DllImport(LIB)] public static extern int miyoo_stream_pending_buffers(int streamId);
        [DllImport(LIB)] public static extern int miyoo_stream_state(int streamId);
    }
}
