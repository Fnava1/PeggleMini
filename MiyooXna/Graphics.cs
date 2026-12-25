using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using MiyooBackend;

namespace Microsoft.Xna.Framework.Content
{
    public class ContentManager : IDisposable
    {
        public string RootDirectory { get; set; } = "Content";
        public ContentManager(IServiceProvider provider) { }
        public ContentManager(IServiceProvider provider, string rootDirectory) { RootDirectory = rootDirectory; }
        public T Load<T>(string assetName) => default(T);
        public void Unload() { }
        public void Dispose() { }
    }
}

namespace Microsoft.Xna.Framework.Graphics
{
    public enum SurfaceFormat { Color = 0, Bgra4444 = 1, Bgr565 = 2 }
    public enum DepthFormat { None = 0, Depth16 = 1, Depth24 = 2, Depth24Stencil8 = 3 }
    public enum PrimitiveType { TriangleList = 0, TriangleStrip = 1, LineList = 2, LineStrip = 3 }
    public enum SpriteSortMode { Deferred = 0, Immediate = 1, Texture = 2, BackToFront = 3, FrontToBack = 4 }
    [Flags] public enum SpriteEffects { None = 0, FlipHorizontally = 1, FlipVertically = 2 }
    public enum CullMode { None = 0, CullClockwiseFace = 1, CullCounterClockwiseFace = 2 }
    public enum Blend { One, Zero, SourceColor, InverseSourceColor, SourceAlpha, InverseSourceAlpha, DestinationColor, InverseDestinationColor, DestinationAlpha, InverseDestinationAlpha }
    public enum BlendFunction { Add, Subtract, ReverseSubtract, Min, Max }
    public enum TextureAddressMode { Wrap, Clamp, Mirror }
    public enum TextureFilter { Linear, Point, Anisotropic }

    public class BlendState : IDisposable
    {
        public static readonly BlendState AlphaBlend = new BlendState { Name = "AlphaBlend", ColorDestinationBlend = Blend.InverseSourceAlpha };
        public static readonly BlendState Additive = new BlendState { Name = "Additive", ColorDestinationBlend = Blend.One };
        public static readonly BlendState NonPremultiplied = new BlendState { Name = "NonPremultiplied", ColorDestinationBlend = Blend.InverseSourceAlpha };
        public static readonly BlendState Opaque = new BlendState { Name = "Opaque", ColorDestinationBlend = Blend.Zero };

        public string Name;
        public Blend ColorSourceBlend = Blend.One;
        public Blend ColorDestinationBlend = Blend.InverseSourceAlpha;
        public Blend AlphaSourceBlend = Blend.One;
        public Blend AlphaDestinationBlend = Blend.InverseSourceAlpha;
        public BlendFunction ColorBlendFunction = BlendFunction.Add;
        public BlendFunction AlphaBlendFunction = BlendFunction.Add;

        public bool IsAdditive => ReferenceEquals(this, Additive) || ColorDestinationBlend == Blend.One;
        public void Dispose() { }
    }

    public class SamplerState : IDisposable
    {
        public static readonly SamplerState LinearClamp = new SamplerState();
        public static readonly SamplerState LinearWrap = new SamplerState();
        public static readonly SamplerState PointClamp = new SamplerState();
        public static readonly SamplerState PointWrap = new SamplerState();
        public TextureAddressMode AddressU = TextureAddressMode.Clamp;
        public TextureAddressMode AddressV = TextureAddressMode.Clamp;
        public TextureAddressMode AddressW = TextureAddressMode.Clamp;
        public TextureFilter Filter = TextureFilter.Linear;
        public void Dispose() { }
    }

    public class SamplerStateCollection
    {
        private readonly SamplerState[] _states = new SamplerState[4] { SamplerState.LinearClamp, SamplerState.LinearClamp, SamplerState.LinearClamp, SamplerState.LinearClamp };
        public SamplerState this[int index] { get => _states[index]; set => _states[index] = value; }
    }

    public class RasterizerState : IDisposable
    {
        public static readonly RasterizerState CullNone = new RasterizerState { CullMode = CullMode.None };
        public static readonly RasterizerState CullCounterClockwise = new RasterizerState { CullMode = CullMode.CullCounterClockwiseFace };
        public CullMode CullMode = CullMode.None;
        public bool ScissorTestEnable = false;
        public void Dispose() { }
    }

    public class DepthStencilState : IDisposable
    {
        public static readonly DepthStencilState None = new DepthStencilState();
        public static readonly DepthStencilState Default = new DepthStencilState();
        public bool DepthBufferEnable = false;
        public void Dispose() { }
    }

    public struct Viewport
    {
        public int X, Y, Width, Height;
        public float MinDepth, MaxDepth;
        public Viewport(int x, int y, int w, int h) { X = x; Y = y; Width = w; Height = h; MinDepth = 0f; MaxDepth = 1f; }
        public Rectangle Bounds => new Rectangle(X, Y, Width, Height);
    }

    public enum PresentInterval { Default = 0, One = 1, Two = 2, Immediate = 3 }
    public enum RenderTargetUsage { DiscardContents = 0, PreserveContents = 1, PlatformContents = 2 }

    public class PresentationParameters
    {
        public int BackBufferWidth { get; set; } = 640;
        public int BackBufferHeight { get; set; } = 480;
        public bool IsFullScreen { get; set; } = true;
        public DisplayOrientation DisplayOrientation { get; set; } = DisplayOrientation.LandscapeLeft;
        public PresentInterval PresentationInterval { get; set; } = PresentInterval.One;
        public RenderTargetUsage RenderTargetUsage { get; set; } = RenderTargetUsage.PreserveContents;
    }

    public class DisplayMode
    {
        public int Width { get; set; } = 640;
        public int Height { get; set; } = 480;
    }

    public class GraphicsAdapter
    {
        public static GraphicsAdapter DefaultAdapter { get; } = new GraphicsAdapter();
        public DisplayMode CurrentDisplayMode { get; } = new DisplayMode();
    }

    public struct VertexPositionColor
    {
        public Vector3 Position;
        public Color Color;
        public VertexPositionColor(Vector3 pos, Color col) { Position = pos; Color = col; }
    }

    public struct VertexPositionTexture
    {
        public Vector3 Position;
        public Vector2 TextureCoordinate;
        public VertexPositionTexture(Vector3 pos, Vector2 uv) { Position = pos; TextureCoordinate = uv; }
    }

    public struct VertexPositionColorTexture
    {
        public Vector3 Position;
        public Color Color;
        public Vector2 TextureCoordinate;
        public VertexPositionColorTexture(Vector3 pos, Color col, Vector2 uv) { Position = pos; Color = col; TextureCoordinate = uv; }
    }

    public class Texture2D : IDisposable
    {
        public int Width { get; protected set; }
        public int Height { get; protected set; }
        public string Name { get; set; }
        public Rectangle Bounds => new Rectangle(0, 0, Width, Height);
        public bool IsDisposed { get; protected set; }
        internal int NativeHandle { get; set; }
        protected bool _isRt;

        public Texture2D(GraphicsDevice device, int width, int height) : this(device, width, height, false, SurfaceFormat.Color) { }
        public Texture2D(GraphicsDevice device, int width, int height, bool mipmap, SurfaceFormat format)
        {
            Width = width;
            Height = height;
            NativeHandle = 0;
        }

        public unsafe void SetData<T>(T[] data) where T : struct
        {
            if (data == null || data.Length == 0) return;
            GCHandle h = GCHandle.Alloc(data, GCHandleType.Pinned);
            try
            {
                uint* ptr = (uint*)h.AddrOfPinnedObject();
                if (NativeHandle == 0)
                {
                    /* Allow 0.625x physical downscale for large HD textures */
                    NativeHandle = Native.miyoo_tex_create(Width, Height, ptr, 1);
                }
                else
                {
                    Native.miyoo_tex_update(NativeHandle, Width, Height, ptr);
                }
            }
            finally { h.Free(); }
        }

        public void GetData<T>(T[] data) where T : struct { }
        public void SaveAsPng(Stream stream, int width, int height) { }

        public static Texture2D FromNativeFile(GraphicsDevice device, string colorPath, string alphaPath, bool isPremultiplied, bool allowDownscale = true)
        {
            int handle = Native.miyoo_tex_load_file(colorPath, alphaPath, isPremultiplied ? 1 : 0, allowDownscale ? 1 : 0, out int w, out int h);
            if (handle <= 0 || w <= 0 || h <= 0) return null;
            var tex = new Texture2D(device, w, h, false, SurfaceFormat.Color);
            tex.NativeHandle = handle;
            return tex;
        }

        public static Texture2D FromNativeFileScaled(GraphicsDevice device, string colorPath, string alphaPath, bool isPremultiplied, int logW, int logH, int physW, int physH)
        {
            int handle = Native.miyoo_tex_load_file_scaled(colorPath, alphaPath, isPremultiplied ? 1 : 0, logW, logH, physW, physH);
            if (handle <= 0 || logW <= 0 || logH <= 0) return null;
            var tex = new Texture2D(device, logW, logH, false, SurfaceFormat.Color);
            tex.NativeHandle = handle;
            return tex;
        }

        public static unsafe Texture2D FromStream(GraphicsDevice device, Stream stream)
        {
            using (var ms = new MemoryStream())
            {
                stream.CopyTo(ms);
                byte[] bytes = ms.ToArray();
                fixed (byte* bp = bytes)
                {
                    uint* px = Native.miyoo_decode_image(bp, bytes.Length, out int w, out int h);
                    if (px == null) throw new InvalidOperationException("stb_image decode failed");
                    try
                    {
                        var tex = new Texture2D(device, w, h, false, SurfaceFormat.Color);
                        tex.NativeHandle = Native.miyoo_tex_create(w, h, px, 1);
                        return tex;
                    }
                    finally { Native.miyoo_free_decoded(px); }
                }
            }
        }

        public virtual void Dispose()
        {
            if (!IsDisposed)
            {
                IsDisposed = true;
                if (NativeHandle > 0)
                {
                    if (_isRt) Native.miyoo_rt_destroy(NativeHandle);
                    else Native.miyoo_tex_destroy(NativeHandle);
                    NativeHandle = 0;
                }
            }
        }
    }

    public class RenderTarget2D : Texture2D
    {
        public RenderTarget2D(GraphicsDevice device, int width, int height)
            : base(device, width, height, false, SurfaceFormat.Color)
        {
            _isRt = true;
            NativeHandle = Native.miyoo_rt_create(width, height);
        }
        public RenderTarget2D(GraphicsDevice device, int width, int height, bool mipMap, SurfaceFormat format, DepthFormat depth)
            : this(device, width, height) { }
    }

    public class Effect : IDisposable
    {
        public EffectTechnique CurrentTechnique { get; protected set; }
        public virtual void Dispose() { }
    }

    public class EffectTechnique
    {
        public EffectPassCollection Passes { get; }
        public EffectTechnique(EffectPass pass) { Passes = new EffectPassCollection(pass); }
    }

    public class EffectPassCollection : List<EffectPass>
    {
        public EffectPassCollection(EffectPass pass) { Add(pass); }
    }

    public class EffectPass
    {
        private readonly BasicEffect _owner;
        public EffectPass(BasicEffect owner) { _owner = owner; }
        public void Apply()
        {
            if (_owner?.GraphicsDevice != null)
            {
                _owner.GraphicsDevice.ActiveEffect = _owner;
            }
        }
    }

    public class BasicEffect : Effect
    {
        public GraphicsDevice GraphicsDevice { get; }
        public Matrix World { get; set; } = Matrix.Identity;
        public Matrix View { get; set; } = Matrix.Identity;
        public Matrix Projection { get; set; } = Matrix.Identity;
        public bool VertexColorEnabled { get; set; }
        public bool TextureEnabled { get; set; }
        public bool LightingEnabled { get; set; }
        public bool FogEnabled { get; set; }
        public Texture2D Texture { get; set; }
        public float Alpha { get; set; } = 1f;

        public BasicEffect(GraphicsDevice device)
        {
            GraphicsDevice = device;
            CurrentTechnique = new EffectTechnique(new EffectPass(this));
        }
    }

    public struct GraphicsMetrics
    {
        public long ClearCount, DrawCount, PixelShaderCount, PrimitiveCount, SpriteCount, TargetCount, TextureCount, VertexShaderCount;
    }

    public class GraphicsDevice : IDisposable
    {
        public PresentationParameters PresentationParameters { get; } = new PresentationParameters();
        public GraphicsMetrics Metrics { get; set; }
        public Viewport Viewport { get; set; } = new Viewport(0, 0, 640, 480);
        public BlendState BlendState { get; set; } = BlendState.AlphaBlend;
        public DepthStencilState DepthStencilState { get; set; } = DepthStencilState.None;
        public SamplerStateCollection SamplerStates { get; } = new SamplerStateCollection();
        public BasicEffect ActiveEffect { get; internal set; }

        private RasterizerState _rasterizer = RasterizerState.CullNone;
        public RasterizerState RasterizerState
        {
            get => _rasterizer;
            set
            {
                _rasterizer = value ?? RasterizerState.CullNone;
                SyncClip();
            }
        }

        private Rectangle _scissor = new Rectangle(0, 0, 640, 480);
        public Rectangle ScissorRectangle
        {
            get => _scissor;
            set
            {
                _scissor = value;
                SyncClip();
            }
        }

        private RenderTarget2D _currentRt;
        private MiyooVert[] _vbuf = new MiyooVert[4096];

        internal int TargetWidth => _currentRt != null ? _currentRt.Width : PresentationParameters.BackBufferWidth;
        internal int TargetHeight => _currentRt != null ? _currentRt.Height : PresentationParameters.BackBufferHeight;

        private void SyncClip()
        {
            if (_rasterizer != null && _rasterizer.ScissorTestEnable)
            {
                Native.miyoo_set_clip(1, _scissor.X, _scissor.Y, _scissor.Width, _scissor.Height);
            }
            else
            {
                Native.miyoo_set_clip(0, 0, 0, TargetWidth, TargetHeight);
            }
        }

        public void SetRenderTarget(RenderTarget2D rt)
        {
            _currentRt = rt;
            Native.miyoo_rt_bind(rt != null ? rt.NativeHandle : 0);
            Viewport = new Viewport(0, 0, TargetWidth, TargetHeight);
            SyncClip();
        }

        public void Clear(Color color)
        {
            Native.miyoo_clear(color.PackedValue);
        }

        private void EnsureVertBuf(int count)
        {
            if (_vbuf.Length < count) _vbuf = new MiyooVert[Math.Max(count, _vbuf.Length * 2)];
        }

        public unsafe void DrawUserIndexedPrimitives<T>(
            PrimitiveType primitiveType, T[] vertexData, int vertexOffset, int numVertices,
            short[] indexData, int indexOffset, int primitiveCount) where T : struct
        {
            if (numVertices <= 0 || primitiveCount <= 0) return;
            BasicEffect fx = ActiveEffect;
            Matrix mvp;
            if (fx == null) mvp = Matrix.Identity;
            else if (fx.World == Matrix.Identity && fx.Projection == Matrix.Identity) mvp = fx.View;
            else mvp = fx.World * fx.View * fx.Projection;
            float halfW = TargetWidth * 0.5f;
            float halfH = TargetHeight * 0.5f;
            int additive = (BlendState != null && BlendState.IsAdditive) ? 1 : 0;
            bool isLines = (primitiveType == PrimitiveType.LineList);
            int icount = isLines ? (primitiveCount * 2) : (primitiveCount * 3);

            EnsureVertBuf(numVertices);
            bool fastOrtho = (mvp.M12 == 0f && mvp.M21 == 0f && mvp.M31 == 0f && mvp.M32 == 0f);
            float sx = mvp.M11 * halfW;
            float ox = (mvp.M41 + 1f) * halfW;
            float sy = -mvp.M22 * halfH;
            float oy = (1f - mvp.M42) * halfH;

            if (typeof(T) == typeof(VertexPositionColorTexture))
            {
                var src = (VertexPositionColorTexture[])(object)vertexData;
                int texH = (fx != null && fx.TextureEnabled && fx.Texture != null) ? fx.Texture.NativeHandle : 0;
                fixed (VertexPositionColorTexture* spBase = &src[vertexOffset])
                fixed (MiyooVert* vp = _vbuf)
                fixed (short* ip = &indexData[indexOffset])
                {
                    if (fastOrtho)
                    {
                        for (int i = 0; i < numVertices; i++)
                        {
                            VertexPositionColorTexture* sv = spBase + i;
                            MiyooVert* dv = vp + i;
                            dv->X = sv->Position.X * sx + ox;
                            dv->Y = sv->Position.Y * sy + oy;
                            dv->U = sv->TextureCoordinate.X;
                            dv->V = sv->TextureCoordinate.Y;
                            dv->Rgba = sv->Color.PackedValue;
                        }
                    }
                    else
                    {
                        for (int i = 0; i < numVertices; i++)
                        {
                            VertexPositionColorTexture* sv = spBase + i;
                            Vector3 p = Vector3.Transform(sv->Position, mvp);
                            MiyooVert* dv = vp + i;
                            dv->X = (p.X + 1f) * halfW;
                            dv->Y = (1f - p.Y) * halfH;
                            dv->U = sv->TextureCoordinate.X;
                            dv->V = sv->TextureCoordinate.Y;
                            dv->Rgba = sv->Color.PackedValue;
                        }
                    }
                    if (texH > 0) Native.miyoo_draw_tris_tex(texH, vp, numVertices, ip, icount, additive);
                    else Native.miyoo_draw_tris_color(vp, numVertices, ip, icount, additive, isLines ? 1 : 0);
                }
            }
            else if (typeof(T) == typeof(VertexPositionColor))
            {
                var src = (VertexPositionColor[])(object)vertexData;
                for (int i = 0; i < numVertices; i++)
                {
                    var sv = src[vertexOffset + i];
                    Vector3 p = Vector3.Transform(sv.Position, mvp);
                    _vbuf[i].X = (p.X + 1f) * halfW;
                    _vbuf[i].Y = (1f - p.Y) * halfH;
                    _vbuf[i].U = 0f;
                    _vbuf[i].V = 0f;
                    _vbuf[i].Rgba = sv.Color.PackedValue;
                }
                fixed (MiyooVert* vp = _vbuf)
                fixed (short* ip = &indexData[indexOffset])
                {
                    Native.miyoo_draw_tris_color(vp, numVertices, ip, icount, additive, isLines ? 1 : 0);
                }
            }
            else if (typeof(T) == typeof(VertexPositionTexture))
            {
                var src = (VertexPositionTexture[])(object)vertexData;
                for (int i = 0; i < numVertices; i++)
                {
                    var sv = src[vertexOffset + i];
                    Vector3 p = Vector3.Transform(sv.Position, mvp);
                    _vbuf[i].X = (p.X + 1f) * halfW;
                    _vbuf[i].Y = (1f - p.Y) * halfH;
                    _vbuf[i].U = sv.TextureCoordinate.X;
                    _vbuf[i].V = sv.TextureCoordinate.Y;
                    _vbuf[i].Rgba = 0xFFFFFFFFu;
                }
                int texH = (fx != null && fx.Texture != null) ? fx.Texture.NativeHandle : 0;
                fixed (MiyooVert* vp = _vbuf)
                fixed (short* ip = &indexData[indexOffset])
                {
                    if (texH > 0) Native.miyoo_draw_tris_tex(texH, vp, numVertices, ip, icount, additive);
                }
            }
        }

        public void GetBackBufferData<T>(T[] data) where T : struct { }
        public void Dispose() { }
    }

    public class GraphicsDeviceInformation
    {
        public PresentationParameters PresentationParameters { get; set; } = new PresentationParameters();
    }

    public class PreparingDeviceSettingsEventArgs : EventArgs
    {
        public GraphicsDeviceInformation GraphicsDeviceInformation { get; } = new GraphicsDeviceInformation();
    }

    public class GraphicsDeviceManager : IDisposable
    {
        public GraphicsDevice GraphicsDevice { get; }
        public int PreferredBackBufferWidth { get; set; } = 640;
        public int PreferredBackBufferHeight { get; set; } = 480;
        public bool IsFullScreen { get; set; } = true;
        public bool HardwareModeSwitch { get; set; } = false;
        public bool SynchronizeWithVerticalRetrace { get; set; } = true;
        public DisplayOrientation SupportedOrientations { get; set; } = DisplayOrientation.LandscapeLeft;
        public event EventHandler<EventArgs> DeviceCreated;
        public event EventHandler<PreparingDeviceSettingsEventArgs> PreparingDeviceSettings;

        public GraphicsDeviceManager(Game game)
        {
            GraphicsDevice = new GraphicsDevice();
            game.GraphicsDevice = GraphicsDevice;
            game.GraphicsDeviceManager = this;
        }

        public void ApplyChanges()
        {
            GraphicsDevice.PresentationParameters.BackBufferWidth = PreferredBackBufferWidth;
            GraphicsDevice.PresentationParameters.BackBufferHeight = PreferredBackBufferHeight;
            GraphicsDevice.Viewport = new Viewport(0, 0, PreferredBackBufferWidth, PreferredBackBufferHeight);
        }

        internal void RaiseDeviceCreated() => DeviceCreated?.Invoke(this, EventArgs.Empty);
        public void Dispose() { }
    }

    public class SpriteBatch : IDisposable
    {
        private readonly GraphicsDevice _dev;
        private Matrix _xform = Matrix.Identity;
        private bool _hasXform;
        private int _additive;
        private readonly MiyooVert[] _quad = new MiyooVert[4];
        private static readonly short[] _quadIdx = { 0, 1, 2, 1, 3, 2 };

        public SpriteBatch(GraphicsDevice device) { _dev = device; }

        public void Begin(
            SpriteSortMode sortMode = SpriteSortMode.Deferred,
            BlendState blendState = null,
            SamplerState samplerState = null,
            DepthStencilState depthStencilState = null,
            RasterizerState rasterizerState = null,
            Effect effect = null,
            Matrix? transformMatrix = null)
        {
            if (blendState != null) _dev.BlendState = blendState;
            if (rasterizerState != null) _dev.RasterizerState = rasterizerState;
            _additive = (_dev.BlendState != null && _dev.BlendState.IsAdditive) ? 1 : 0;
            if (transformMatrix.HasValue && transformMatrix.Value != Matrix.Identity)
            {
                _xform = transformMatrix.Value;
                _hasXform = true;
            }
            else
            {
                _xform = Matrix.Identity;
                _hasXform = false;
            }
        }

        public void End() { }

        public void Draw(Texture2D tex, Rectangle dest, Color color) =>
            Draw(tex, dest, null, color, 0f, Vector2.Zero, SpriteEffects.None, 0f);

        public void Draw(Texture2D tex, Rectangle dest, Rectangle? src, Color color) =>
            Draw(tex, dest, src, color, 0f, Vector2.Zero, SpriteEffects.None, 0f);

        public void Draw(Texture2D tex, Vector2 pos, Color color) =>
            Draw(tex, pos, null, color, 0f, Vector2.Zero, Vector2.One, SpriteEffects.None, 0f);

        public void Draw(Texture2D tex, Vector2 pos, Rectangle? src, Color color) =>
            Draw(tex, pos, src, color, 0f, Vector2.Zero, Vector2.One, SpriteEffects.None, 0f);

        public void Draw(Texture2D tex, Vector2 pos, Rectangle? src, Color color, float rot, Vector2 origin, float scale, SpriteEffects effects, float depth) =>
            Draw(tex, pos, src, color, rot, origin, new Vector2(scale, scale), effects, depth);

        public void Draw(Texture2D tex, Vector2 pos, Rectangle? src, Color color, float rot, Vector2 origin, Vector2 scale, SpriteEffects effects, float depth)
        {
            if (tex == null || tex.NativeHandle <= 0) return;
            float sx = src.HasValue ? src.Value.X : 0f;
            float sy = src.HasValue ? src.Value.Y : 0f;
            float sw = src.HasValue ? src.Value.Width : tex.Width;
            float sh = src.HasValue ? src.Value.Height : tex.Height;
            DrawInternal(tex, pos.X, pos.Y, sw * scale.X, sh * scale.Y, sx, sy, sw, sh, color, rot, origin.X * scale.X, origin.Y * scale.Y, effects);
        }

        public void Draw(Texture2D tex, Rectangle dest, Rectangle? src, Color color, float rot, Vector2 origin, SpriteEffects effects, float depth)
        {
            if (tex == null || tex.NativeHandle <= 0) return;
            float sx = src.HasValue ? src.Value.X : 0f;
            float sy = src.HasValue ? src.Value.Y : 0f;
            float sw = src.HasValue ? src.Value.Width : tex.Width;
            float sh = src.HasValue ? src.Value.Height : tex.Height;
            float ox = sw > 0 ? origin.X * (dest.Width / sw) : 0f;
            float oy = sh > 0 ? origin.Y * (dest.Height / sh) : 0f;
            DrawInternal(tex, dest.X, dest.Y, dest.Width, dest.Height, sx, sy, sw, sh, color, rot, ox, oy, effects);
        }

        private unsafe void DrawInternal(
            Texture2D tex, float dx, float dy, float dw, float dh,
            float sx, float sy, float sw, float sh,
            Color color, float rot, float ox, float oy, SpriteEffects effects)
        {
            bool axisAligned = MathF.Abs(rot) < 1e-5f && (!_hasXform || (MathF.Abs(_xform.M12) < 1e-5f && MathF.Abs(_xform.M21) < 1e-5f));
            if (axisAligned)
            {
                float x0 = dx - ox;
                float y0 = dy - oy;
                float w = dw;
                float h = dh;
                if (_hasXform)
                {
                    x0 = x0 * _xform.M11 + _xform.M41;
                    y0 = y0 * _xform.M22 + _xform.M42;
                    w *= _xform.M11;
                    h *= _xform.M22;
                }
                Native.miyoo_draw_sprite(tex.NativeHandle, x0, y0, w, h, sx, sy, sw, sh, color.PackedValue, _additive, (int)effects);
                return;
            }

            float cos = MathF.Cos(rot), sin = MathF.Sin(rot);
            float lx0 = -ox, ly0 = -oy, lx1 = dw - ox, ly1 = dh - oy;
            float u0 = ((effects & SpriteEffects.FlipHorizontally) != 0 ? (sx + sw) : sx) / tex.Width;
            float u1 = ((effects & SpriteEffects.FlipHorizontally) != 0 ? sx : (sx + sw)) / tex.Width;
            float v0 = ((effects & SpriteEffects.FlipVertically) != 0 ? (sy + sh) : sy) / tex.Height;
            float v1 = ((effects & SpriteEffects.FlipVertically) != 0 ? sy : (sy + sh)) / tex.Height;

            SetVert(0, lx0, ly0, dx, dy, cos, sin, u0, v0, color.PackedValue);
            SetVert(1, lx1, ly0, dx, dy, cos, sin, u1, v0, color.PackedValue);
            SetVert(2, lx0, ly1, dx, dy, cos, sin, u0, v1, color.PackedValue);
            SetVert(3, lx1, ly1, dx, dy, cos, sin, u1, v1, color.PackedValue);

            fixed (MiyooVert* vp = _quad)
            fixed (short* ip = _quadIdx)
            {
                Native.miyoo_draw_tris_tex(tex.NativeHandle, vp, 4, ip, 6, _additive);
            }
        }

        private void SetVert(int idx, float lx, float ly, float dx, float dy, float cos, float sin, float u, float v, uint rgba)
        {
            float px = lx * cos - ly * sin + dx;
            float py = lx * sin + ly * cos + dy;
            if (_hasXform)
            {
                float nx = px * _xform.M11 + py * _xform.M21 + _xform.M41;
                float ny = px * _xform.M12 + py * _xform.M22 + _xform.M42;
                px = nx; py = ny;
            }
            _quad[idx].X = px;
            _quad[idx].Y = py;
            _quad[idx].U = u;
            _quad[idx].V = v;
            _quad[idx].Rgba = rgba;
        }

        public void Dispose() { }
    }
}
