using System;
using System.Collections.Generic;
using System.IO;
using MiyooBackend;
using Microsoft.Xna.Framework.Content;
using Microsoft.Xna.Framework.Graphics;

namespace Microsoft.Xna.Framework.Audio
{
    public enum SoundState { Playing = 0, Paused = 1, Stopped = 2 }
    public enum AudioChannels { Mono = 1, Stereo = 2 }

    public class SoundEffect : IDisposable
    {
        public static float MasterVolume { get; set; } = 1f;
        internal int NativeHandle { get; private set; }
        public TimeSpan Duration { get; private set; }
        public bool IsDisposed { get; private set; }

        private SoundEffect(int handle, TimeSpan duration) { NativeHandle = handle; Duration = duration; }

        public static unsafe SoundEffect FromStream(Stream stream)
        {
            using (var br = new BinaryReader(stream, System.Text.Encoding.ASCII, true))
            {
                byte[] riff = br.ReadBytes(4);
                if (riff.Length < 4 || riff[0] != 'R' || riff[1] != 'I' || riff[2] != 'F' || riff[3] != 'F')
                    return new SoundEffect(0, TimeSpan.Zero);
                br.ReadInt32(); // file size
                br.ReadBytes(4); // WAVE

                int channels = 1, sampleRate = 22050, bitsPerSample = 16;
                byte[] pcmBytes = null;

                while (stream.Position + 8 <= stream.Length)
                {
                    string chunkId = new string(br.ReadChars(4));
                    int chunkSize = br.ReadInt32();
                    if (chunkSize < 0 || stream.Position + chunkSize > stream.Length) break;

                    if (chunkId == "fmt ")
                    {
                        short audioFmt = br.ReadInt16();
                        channels = br.ReadInt16();
                        sampleRate = br.ReadInt32();
                        br.ReadInt32(); // byteRate
                        br.ReadInt16(); // blockAlign
                        bitsPerSample = br.ReadInt16();
                        int rem = chunkSize - 16;
                        if (rem > 0) br.ReadBytes(rem);
                        if (audioFmt != 1) return new SoundEffect(0, TimeSpan.Zero);
                    }
                    else if (chunkId == "data")
                    {
                        pcmBytes = br.ReadBytes(chunkSize);
                        break;
                    }
                    else
                    {
                        br.ReadBytes(chunkSize);
                    }
                    if ((chunkSize & 1) != 0 && stream.Position < stream.Length) br.ReadByte();
                }

                if (pcmBytes == null || pcmBytes.Length == 0) return new SoundEffect(0, TimeSpan.Zero);

                short[] pcm16;
                if (bitsPerSample == 8)
                {
                    pcm16 = new short[pcmBytes.Length];
                    for (int i = 0; i < pcmBytes.Length; i++) pcm16[i] = (short)((pcmBytes[i] - 128) << 8);
                }
                else
                {
                    int samples = pcmBytes.Length / 2;
                    pcm16 = new short[samples];
                    Buffer.BlockCopy(pcmBytes, 0, pcm16, 0, samples * 2);
                }

                int frames = pcm16.Length / Math.Max(1, channels);
                int handle;
                fixed (short* p = pcm16)
                {
                    handle = Native.miyoo_sfx_load_pcm(p, frames, channels, sampleRate);
                }
                return new SoundEffect(handle, TimeSpan.FromSeconds((double)frames / Math.Max(1, sampleRate)));
            }
        }

        public SoundEffectInstance CreateInstance() => new SoundEffectInstance(NativeHandle);

        public bool Play() => Play(1f, 0f, 0f);
        public bool Play(float volume, float pitch, float pan)
        {
            if (NativeHandle <= 0) return false;
            return Native.miyoo_sfx_play(NativeHandle, volume * MasterVolume, pan, pitch, 0) >= 0;
        }

        public void Dispose()
        {
            if (!IsDisposed)
            {
                IsDisposed = true;
                if (NativeHandle > 0) { Native.miyoo_sfx_unload(NativeHandle); NativeHandle = 0; }
            }
        }
    }

    public class SoundEffectInstance : IDisposable
    {
        private readonly int _sfxHandle;
        private int _voiceId = -1;
        private float _volume = 1f;
        private float _pan = 0f;
        private float _pitch = 0f;
        private bool _looped = false;

        public bool IsDisposed { get; protected set; }

        internal SoundEffectInstance(int sfxHandle) { _sfxHandle = sfxHandle; }
        protected SoundEffectInstance() { _sfxHandle = 0; }

        public virtual float Volume { get => _volume; set { _volume = value; PushParams(); } }
        public virtual float Pan { get => _pan; set { _pan = value; PushParams(); } }
        public virtual float Pitch { get => _pitch; set { _pitch = value; PushParams(); } }
        public virtual bool IsLooped { get => _looped; set { _looped = value; PushParams(); } }

        public virtual SoundState State
        {
            get
            {
                if (_voiceId < 0) return SoundState.Stopped;
                int st = Native.miyoo_sfx_voice_state(_voiceId);
                return st == 1 ? SoundState.Playing : (st == 2 ? SoundState.Paused : SoundState.Stopped);
            }
        }

        private void PushParams()
        {
            if (_voiceId >= 0) Native.miyoo_sfx_voice_update(_voiceId, _volume * SoundEffect.MasterVolume, _pan, _pitch, _looped ? 1 : 0);
        }

        public virtual void Play()
        {
            if (_sfxHandle <= 0) return;
            if (_voiceId >= 0 && Native.miyoo_sfx_voice_state(_voiceId) == 2)
            {
                Native.miyoo_sfx_voice_pause(_voiceId, 0);
                PushParams();
                return;
            }
            _voiceId = Native.miyoo_sfx_play(_sfxHandle, _volume * SoundEffect.MasterVolume, _pan, _pitch, _looped ? 1 : 0);
        }

        public virtual void Stop() => Stop(true);
        public virtual void Stop(bool immediate)
        {
            if (_voiceId >= 0) { Native.miyoo_sfx_voice_stop(_voiceId); _voiceId = -1; }
        }

        public virtual void Pause()
        {
            if (_voiceId >= 0) Native.miyoo_sfx_voice_pause(_voiceId, 1);
        }

        public virtual void Resume()
        {
            if (_voiceId >= 0) Native.miyoo_sfx_voice_pause(_voiceId, 0);
        }

        public virtual void Dispose()
        {
            if (!IsDisposed) { IsDisposed = true; Stop(); }
        }
    }

    public class DynamicSoundEffectInstance : SoundEffectInstance
    {
        private int _streamId;
        private float _vol = 1f;
        public event EventHandler<EventArgs> BufferNeeded;
        internal static readonly List<DynamicSoundEffectInstance> ActiveStreams = new List<DynamicSoundEffectInstance>();
        private static System.Threading.Thread _pumpThread;
        private static volatile bool _pumpRunning;

        internal static void StartPumpThread()
        {
            if (_pumpRunning) return;
            _pumpRunning = true;
            _pumpThread = new System.Threading.Thread(() =>
            {
                while (_pumpRunning)
                {
                    PumpAll();
                    System.Threading.Thread.Sleep(10);
                }
            }) { IsBackground = true, Name = "MiyooAudioPump" };
            _pumpThread.Start();
        }

        internal static void StopPumpThread() { _pumpRunning = false; }

        public DynamicSoundEffectInstance(int sampleRate, AudioChannels channels)
        {
            _streamId = Native.miyoo_stream_create(sampleRate, (int)channels);
            lock (ActiveStreams) { ActiveStreams.Add(this); }
            StartPumpThread();
        }

        internal static void PumpAll()
        {
            DynamicSoundEffectInstance[] snap;
            lock (ActiveStreams) { snap = ActiveStreams.ToArray(); }
            foreach (var s in snap)
            {
                if (!s.IsDisposed && s.State == SoundState.Playing && s.PendingBufferCount < 6)
                {
                    s.BufferNeeded?.Invoke(s, EventArgs.Empty);
                }
            }
        }

        public int PendingBufferCount => _streamId >= 0 ? Native.miyoo_stream_pending_buffers(_streamId) : 0;

        public override float Volume
        {
            get => _vol;
            set { _vol = value; if (_streamId >= 0) Native.miyoo_stream_set_volume(_streamId, _vol * SoundEffect.MasterVolume); }
        }

        public override SoundState State
        {
            get
            {
                if (_streamId < 0) return SoundState.Stopped;
                int st = Native.miyoo_stream_state(_streamId);
                return st == 1 ? SoundState.Playing : (st == 2 ? SoundState.Paused : SoundState.Stopped);
            }
        }

        public unsafe void SubmitBuffer(byte[] buffer) => SubmitBuffer(buffer, 0, buffer?.Length ?? 0);
        public unsafe void SubmitBuffer(byte[] buffer, int offset, int count)
        {
            if (_streamId < 0 || buffer == null || count <= 0) return;
            fixed (byte* bp = &buffer[offset])
            {
                Native.miyoo_stream_submit(_streamId, (short*)bp, count);
            }
        }

        public override void Play() { if (_streamId >= 0) Native.miyoo_stream_play(_streamId); }
        public override void Stop() { if (_streamId >= 0) Native.miyoo_stream_stop(_streamId); }
        public override void Stop(bool immediate) => Stop();
        public override void Pause() { if (_streamId >= 0) Native.miyoo_stream_pause(_streamId, 1); }
        public override void Resume() { if (_streamId >= 0) Native.miyoo_stream_pause(_streamId, 0); }

        public override void Dispose()
        {
            if (!IsDisposed)
            {
                IsDisposed = true;
                lock (ActiveStreams) { ActiveStreams.Remove(this); }
                if (_streamId >= 0) { Native.miyoo_stream_destroy(_streamId); _streamId = -1; }
            }
        }
    }
}

namespace Microsoft.Xna.Framework.Media
{
    public enum MediaState { Stopped, Playing, Paused }
    public class Song : IDisposable { public void Dispose() { } }
    public static class MediaPlayer
    {
        public static MediaState State => MediaState.Stopped;
        public static bool IsRepeating { get; set; }
        public static float Volume { get; set; } = 1f;
        public static bool GameHasControl => true;
        public static void Play(Song song) { }
        public static void Stop() { }
        public static void Pause() { }
        public static void Resume() { }
    }
}

namespace Microsoft.Xna.Framework.Input
{
    public enum ButtonState { Released = 0, Pressed = 1 }

    [Flags]
    public enum Buttons
    {
        None = 0, DPadUp = 1, DPadDown = 2, DPadLeft = 4, DPadRight = 8,
        Start = 16, Back = 32, LeftStick = 64, RightStick = 128,
        LeftShoulder = 256, RightShoulder = 512, A = 4096, B = 8192, X = 16384, Y = 32768
    }

    public enum Keys
    {
        None = 0, Back = 8, Tab = 9, Enter = 13, Escape = 27, Space = 32,
        PageUp = 33, PageDown = 34, End = 35, Home = 36,
        Left = 37, Up = 38, Right = 39, Down = 40, Delete = 46,
        D0 = 48, D1 = 49, D2 = 50, D3 = 51, D4 = 52, D5 = 53, D6 = 54, D7 = 55, D8 = 56, D9 = 57,
        A = 65, B = 66, C = 67, D = 68, E = 69, F = 70, G = 71, H = 72, I = 73, J = 74, K = 75, L = 76, M = 77,
        N = 78, O = 79, P = 80, Q = 81, R = 82, S = 83, T = 84, U = 85, V = 86, W = 87, X = 88, Y = 89, Z = 90,
        F1 = 112, F2 = 113, F3 = 114, F4 = 115, F5 = 116, F6 = 117, F7 = 118, F8 = 119, F9 = 120, F10 = 121, F11 = 122, F12 = 123,
        LeftShift = 160, RightShift = 161, LeftControl = 162, RightControl = 163, LeftAlt = 164, RightAlt = 165
    }

    public struct KeyboardState
    {
        public bool IsKeyDown(Keys key) => false;
        public bool IsKeyUp(Keys key) => true;
        public Keys[] GetPressedKeys() => Array.Empty<Keys>();
    }

    public static class Keyboard
    {
        public static KeyboardState GetState() => default(KeyboardState);
    }

    public struct MouseState
    {
        public int X { get; set; }
        public int Y { get; set; }
        public Point Position => new Point(X, Y);
        public ButtonState LeftButton { get; set; }
        public ButtonState RightButton { get; set; }
        public ButtonState MiddleButton { get; set; }
        public int ScrollWheelValue { get; set; }
    }

    public static class Mouse
    {
        public static MouseState GetState() => default(MouseState);
    }

    public struct GamePadButtons
    {
        public ButtonState A, B, X, Y, Start, Back, LeftShoulder, RightShoulder, LeftStick, RightStick, BigButton;
        public GamePadButtons(Buttons b)
        {
            A = (b & Buttons.A) != 0 ? ButtonState.Pressed : ButtonState.Released;
            B = (b & Buttons.B) != 0 ? ButtonState.Pressed : ButtonState.Released;
            X = (b & Buttons.X) != 0 ? ButtonState.Pressed : ButtonState.Released;
            Y = (b & Buttons.Y) != 0 ? ButtonState.Pressed : ButtonState.Released;
            Start = (b & Buttons.Start) != 0 ? ButtonState.Pressed : ButtonState.Released;
            Back = (b & Buttons.Back) != 0 ? ButtonState.Pressed : ButtonState.Released;
            LeftShoulder = (b & Buttons.LeftShoulder) != 0 ? ButtonState.Pressed : ButtonState.Released;
            RightShoulder = (b & Buttons.RightShoulder) != 0 ? ButtonState.Pressed : ButtonState.Released;
            LeftStick = (b & Buttons.LeftStick) != 0 ? ButtonState.Pressed : ButtonState.Released;
            RightStick = (b & Buttons.RightStick) != 0 ? ButtonState.Pressed : ButtonState.Released;
            BigButton = ButtonState.Released;
        }
    }

    public struct GamePadDPad
    {
        public ButtonState Up, Down, Left, Right;
        public GamePadDPad(ButtonState up, ButtonState down, ButtonState left, ButtonState right)
        { Up = up; Down = down; Left = left; Right = right; }
    }

    public struct GamePadThumbSticks
    {
        public Vector2 Left, Right;
        public GamePadThumbSticks(Vector2 left, Vector2 right) { Left = left; Right = right; }
    }

    public struct GamePadTriggers
    {
        public float Left, Right;
        public GamePadTriggers(float left, float right) { Left = left; Right = right; }
    }

    public struct GamePadCapabilities
    {
        public bool IsConnected;
        public string DisplayName;
        public bool HasAButton, HasBButton, HasXButton, HasYButton, HasDPadUpButton, HasDPadDownButton, HasDPadLeftButton, HasDPadRightButton, HasStartButton, HasBackButton, HasLeftShoulderButton, HasRightShoulderButton;
    }

    public struct GamePadState
    {
        public bool IsConnected;
        public GamePadButtons Buttons;
        public GamePadDPad DPad;
        public GamePadThumbSticks ThumbSticks;
        public GamePadTriggers Triggers;
        public GamePadState(GamePadThumbSticks sticks, GamePadTriggers triggers, GamePadButtons buttons, GamePadDPad dpad)
        {
            IsConnected = true; ThumbSticks = sticks; Triggers = triggers; Buttons = buttons; DPad = dpad;
        }
        public bool IsButtonDown(Buttons b)
        {
            if ((b & Input.Buttons.A) != 0 && Buttons.A == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.B) != 0 && Buttons.B == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.X) != 0 && Buttons.X == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.Y) != 0 && Buttons.Y == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.Start) != 0 && Buttons.Start == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.Back) != 0 && Buttons.Back == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.LeftShoulder) != 0 && Buttons.LeftShoulder == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.RightShoulder) != 0 && Buttons.RightShoulder == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.DPadUp) != 0 && DPad.Up == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.DPadDown) != 0 && DPad.Down == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.DPadLeft) != 0 && DPad.Left == ButtonState.Pressed) return true;
            if ((b & Input.Buttons.DPadRight) != 0 && DPad.Right == ButtonState.Pressed) return true;
            return false;
        }
        public bool IsButtonUp(Buttons b) => !IsButtonDown(b);
    }

    public static class GamePad
    {
        internal static uint CurrentMask;
        public static GamePadCapabilities GetCapabilities(PlayerIndex index) =>
            new GamePadCapabilities { IsConnected = index == PlayerIndex.One, HasAButton = true, HasBButton = true, HasXButton = true, HasYButton = true, HasDPadUpButton = true, HasDPadDownButton = true, HasDPadLeftButton = true, HasDPadRightButton = true, HasStartButton = true, HasBackButton = true, HasLeftShoulderButton = true, HasRightShoulderButton = true };
        public static GamePadState GetState(PlayerIndex index)
        {
            if (index != PlayerIndex.One) return default(GamePadState);
            uint m = CurrentMask;
            var st = new GamePadState { IsConnected = true };
            st.DPad.Up = (m & Native.BTN_UP) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.DPad.Down = (m & Native.BTN_DOWN) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.DPad.Left = (m & Native.BTN_LEFT) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.DPad.Right = (m & Native.BTN_RIGHT) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.Buttons.A = (m & Native.BTN_A) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.Buttons.B = (m & Native.BTN_B) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.Buttons.X = (m & Native.BTN_X) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.Buttons.Y = (m & Native.BTN_Y) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.Buttons.LeftShoulder = (m & Native.BTN_L1) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.Buttons.RightShoulder = (m & Native.BTN_R1) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.Buttons.Start = (m & Native.BTN_START) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.Buttons.Back = (m & Native.BTN_SELECT) != 0 ? ButtonState.Pressed : ButtonState.Released;
            st.Triggers.Left = (m & Native.BTN_L2) != 0 ? 1f : 0f;
            st.Triggers.Right = (m & Native.BTN_R2) != 0 ? 1f : 0f;
            /* Map D-Pad L/R smoothly to Left ThumbStick X when L2 isn't held so Board.GamePadUpdate aims cleanly */
            float sx = 0f, sy = 0f;
            if ((m & Native.BTN_LEFT) != 0) sx -= 1f;
            if ((m & Native.BTN_RIGHT) != 0) sx += 1f;
            if ((m & Native.BTN_UP) != 0) sy += 1f;
            if ((m & Native.BTN_DOWN) != 0) sy -= 1f;
            st.ThumbSticks.Left = new Vector2(sx, sy);
            return st;
        }
    }
}

namespace Microsoft.Xna.Framework.Input.Touch
{
    public enum TouchLocationState { Invalid, Moved, Pressed, Released }
    public struct TouchLocation
    {
        public int Id { get; set; }
        public Vector2 Position { get; set; }
        public TouchLocationState State { get; set; }
        public bool TryGetPreviousLocation(out TouchLocation prev) { prev = default(TouchLocation); return false; }
    }
    public class TouchCollection : List<TouchLocation> { }
    public struct TouchPanelCapabilities
    {
        public bool IsConnected => false;
        public int MaximumTouchCount => 0;
    }
    public static class TouchPanel
    {
        private static readonly TouchCollection _empty = new TouchCollection();
        public static TouchCollection GetState() => _empty;
        public static TouchPanelCapabilities GetCapabilities() => default(TouchPanelCapabilities);
    }
}

namespace Microsoft.Xna.Framework
{
    public class Game : IDisposable
    {
        public GraphicsDevice GraphicsDevice { get; internal set; }
        internal GraphicsDeviceManager GraphicsDeviceManager { get; set; }
        public ContentManager Content { get; set; }
        public GameWindow Window { get; } = new GameWindow();
        public GameServiceContainer Services { get; } = new GameServiceContainer();
        public bool IsFixedTimeStep { get; set; } = true;
        public bool IsMouseVisible { get; set; }
        public bool IsActive { get; protected set; } = true;
        public TimeSpan TargetElapsedTime { get; set; } = TimeSpan.FromSeconds(1.0 / 60.0);

        public event EventHandler<EventArgs> Activated;
        public event EventHandler<EventArgs> Deactivated;
        public event EventHandler<ExitingEventArgs> Exiting;

        private bool _exiting;

        public Game()
        {
            Content = new ContentManager(Services, "Content");
        }

        public void Exit() { _exiting = true; Native.miyoo_request_exit(); }

        protected virtual void Initialize() { LoadContent(); }
        protected virtual void LoadContent() { }
        protected virtual void UnloadContent() { }
        protected virtual void Update(GameTime gameTime) { }
        protected virtual void Draw(GameTime gameTime) { }
        protected virtual void OnActivated(object sender, EventArgs args) { }
        protected virtual void OnDeactivated(object sender, EventArgs args) { }

        public void Run()
        {
            bool debugPerf = Environment.GetEnvironmentVariable("PEGGLE_DEBUG") == "1";
            ulong bootT0 = Native.miyoo_time_ns();
            if (Native.miyoo_init(640, 480) != 0)
            {
                Console.Error.WriteLine("[Peggle.Miyoo] miyoo_init failed");
                return;
            }
            if (debugPerf) Console.WriteLine($"[BOOT] miyoo_init done +{(Native.miyoo_time_ns() - bootT0) / 1_000_000.0:F0}ms");
            try
            {
                GraphicsDeviceManager?.RaiseDeviceCreated();
                Initialize();
                if (debugPerf) Console.WriteLine($"[BOOT] Initialize done +{(Native.miyoo_time_ns() - bootT0) / 1_000_000.0:F0}ms");

                /* Decouple Peggle's canonical 100 Hz logic (TargetElapsedTime = 10ms) from Miyoo's 60 Hz LCD! */
                ulong updateStepNs = (ulong)(TargetElapsedTime.TotalSeconds * 1_000_000_000.0);
                if (updateStepNs < 5_000_000UL || updateStepNs > 50_000_000UL) updateStepNs = 10_000_000UL;
                const ulong drawStepNs = 16_666_667UL; /* Locked 60.0 Hz display refresh */

                ulong startNs = Native.miyoo_time_ns();
                ulong nextDrawNs = startNs + drawStepNs;
                var gt = new GameTime();
                ulong prevNs = startNs;
                bool wasLidClosed = false;

                int perfFrames = 0;
                int perfTicks = 0;
                bool firstFrameLogged = false;
                ulong perfWindowStart = startNs;
                double accUpdMs = 0, accDrwMs = 0, accPresMs = 0, accSlpMs = 0;
                ulong accumNs = updateStepNs;

                while (!_exiting && Native.miyoo_should_exit() == 0)
                {
                    uint mask = Native.miyoo_poll_input();
                    Input.GamePad.CurrentMask = mask;

                    /* Physical MENU button cleanly exits (with /tmp/disable_menu_button) */
                    if ((mask & Native.BTN_MENU) != 0)
                    {
                        Exit();
                        break;
                    }

                    /* Clamshell lid closed: pause cleanly */
                    bool lidClosed = Native.miyoo_is_lid_closed() != 0;
                    if (lidClosed && !wasLidClosed)
                    {
                        IsActive = false;
                        OnDeactivated(this, EventArgs.Empty);
                    }
                    else if (!lidClosed && wasLidClosed)
                    {
                        IsActive = true;
                        OnActivated(this, EventArgs.Empty);
                        prevNs = Native.miyoo_time_ns();
                        nextDrawNs = prevNs + drawStepNs;
                        accumNs = updateStepNs;
                    }
                    wasLidClosed = lidClosed;

                    if (lidClosed)
                    {
                        Native.miyoo_sleep_until_ns(Native.miyoo_time_ns() + 100_000_000UL);
                        continue;
                    }

                    ulong nowNs = Native.miyoo_time_ns();
                    ulong elapsedNs = nowNs > prevNs ? (nowNs - prevNs) : drawStepNs;
                    if (elapsedNs > 100_000_000UL) elapsedNs = 100_000_000UL;
                    prevNs = nowNs;

                    ulong t0 = Native.miyoo_time_ns();
                    if (IsFixedTimeStep)
                    {
                        accumNs += elapsedNs;
                        if (accumNs > updateStepNs * 5UL) accumNs = updateStepNs * 5UL;
                        int ticks = 0;
                        gt.ElapsedGameTime = TargetElapsedTime;
                        while (accumNs >= updateStepNs && ticks < 5)
                        {
                            gt.TotalGameTime = TimeSpan.FromTicks((long)((Native.miyoo_time_ns() - startNs) / 100UL));
                            Update(gt);
                            accumNs -= updateStepNs;
                            ticks++;
                            perfTicks++;
                            if (_exiting || Native.miyoo_should_exit() != 0) break;
                        }
                        if (ticks == 0)
                        {
                            gt.TotalGameTime = TimeSpan.FromTicks((long)((nowNs - startNs) / 100UL));
                            Update(gt);
                            accumNs = 0;
                            perfTicks++;
                        }
                    }
                    else
                    {
                        gt.ElapsedGameTime = TimeSpan.FromTicks((long)(elapsedNs / 100UL));
                        gt.TotalGameTime = TimeSpan.FromTicks((long)((nowNs - startNs) / 100UL));
                        Update(gt);
                        perfTicks++;
                    }
                    if (_exiting || Native.miyoo_should_exit() != 0) break;

                    ulong t1 = Native.miyoo_time_ns();
                    Draw(gt);
                    ulong t2 = Native.miyoo_time_ns();
                    Native.miyoo_present();
                    ulong t3 = Native.miyoo_time_ns();

                    if (debugPerf && !firstFrameLogged)
                    {
                        firstFrameLogged = true;
                        Console.WriteLine($"[BOOT] First frame presented +{(t3 - bootT0) / 1_000_000.0:F0}ms");
                    }

                    Native.miyoo_sleep_until_ns(nextDrawNs);
                    ulong afterNs = Native.miyoo_time_ns();
                    nextDrawNs += drawStepNs;
                    if (nextDrawNs + drawStepNs < afterNs) nextDrawNs = afterNs + drawStepNs;

                    if (debugPerf)
                    {
                        perfFrames++;
                        accUpdMs += (t1 - t0) / 1_000_000.0;
                        accDrwMs += (t2 - t1) / 1_000_000.0;
                        accPresMs += (t3 - t2) / 1_000_000.0;
                        accSlpMs += (afterNs - t3) / 1_000_000.0;
                        if (afterNs - perfWindowStart >= 2_000_000_000UL)
                        {
                            double secs = (afterNs - perfWindowStart) / 1_000_000_000.0;
                            Console.WriteLine($"[PERF] FPS={perfFrames / secs:F1} TPS={perfTicks / secs:F1} upd={accUpdMs / perfFrames:F1}ms drw={accDrwMs / perfFrames:F1}ms pres={accPresMs / perfFrames:F1}ms slp={accSlpMs / perfFrames:F1}ms");
                            perfFrames = 0; perfTicks = 0; accUpdMs = accDrwMs = accPresMs = accSlpMs = 0; perfWindowStart = afterNs;
                        }
                    }
                }

                Audio.DynamicSoundEffectInstance.StopPumpThread();
                Exiting?.Invoke(this, new ExitingEventArgs());
                UnloadContent();
            }
            finally
            {
                Native.miyoo_shutdown();
            }
        }

        public void Dispose() { }
    }
}
