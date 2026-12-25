using System;

namespace Microsoft.Xna.Framework
{
    public enum PlayerIndex { One = 0, Two = 1, Three = 2, Four = 3 }

    [Flags]
    public enum DisplayOrientation
    {
        Default = 0,
        LandscapeLeft = 1,
        LandscapeRight = 2,
        Portrait = 4,
        PortraitDown = 8,
        Unknown = 16
    }

    public static class MathHelper
    {
        public const float Pi = (float)Math.PI;
        public const float TwoPi = (float)(Math.PI * 2.0);
        public const float PiOver2 = (float)(Math.PI / 2.0);
        public const float PiOver4 = (float)(Math.PI / 4.0);
        public static float ToRadians(float degrees) => degrees * (Pi / 180f);
        public static float ToDegrees(float radians) => radians * (180f / Pi);
        public static float Clamp(float value, float min, float max) => value < min ? min : (value > max ? max : value);
        public static int Clamp(int value, int min, int max) => value < min ? min : (value > max ? max : value);
        public static float Min(float a, float b) => a < b ? a : b;
        public static float Max(float a, float b) => a > b ? a : b;
        public static float Lerp(float a, float b, float t) => a + (b - a) * t;
    }

    public struct Color : IEquatable<Color>
    {
        public uint PackedValue;
        public byte R { get => (byte)(PackedValue & 0xFF); set => PackedValue = (PackedValue & 0xFFFFFF00u) | value; }
        public byte G { get => (byte)((PackedValue >> 8) & 0xFF); set => PackedValue = (PackedValue & 0xFFFF00FFu) | ((uint)value << 8); }
        public byte B { get => (byte)((PackedValue >> 16) & 0xFF); set => PackedValue = (PackedValue & 0xFF00FFFFu) | ((uint)value << 16); }
        public byte A { get => (byte)((PackedValue >> 24) & 0xFF); set => PackedValue = (PackedValue & 0x00FFFFFFu) | ((uint)value << 24); }

        public Color(uint packed) { PackedValue = packed; }
        public Color(int r, int g, int b) : this(r, g, b, 255) { }
        public Color(int r, int g, int b, int a)
        {
            byte rb = (byte)MathHelper.Clamp(r, 0, 255);
            byte gb = (byte)MathHelper.Clamp(g, 0, 255);
            byte bb = (byte)MathHelper.Clamp(b, 0, 255);
            byte ab = (byte)MathHelper.Clamp(a, 0, 255);
            PackedValue = (uint)rb | ((uint)gb << 8) | ((uint)bb << 16) | ((uint)ab << 24);
        }
        public Color(float r, float g, float b) : this((int)(r * 255f), (int)(g * 255f), (int)(b * 255f), 255) { }
        public Color(float r, float g, float b, float a) : this((int)(r * 255f), (int)(g * 255f), (int)(b * 255f), (int)(a * 255f)) { }
        public Color(Color c, int a) : this(c.R, c.G, c.B, a) { }
        public Color(Color c, float a) : this(c.R, c.G, c.B, (int)(a * 255f)) { }

        public static Color White => new Color(0xFFFFFFFFu);
        public static Color Black => new Color(0xFF000000u);
        public static Color Transparent => new Color(0x00000000u);
        public static Color Red => new Color(255, 0, 0, 255);
        public static Color Green => new Color(0, 128, 0, 255);
        public static Color Blue => new Color(0, 0, 255, 255);
        public static Color Yellow => new Color(255, 255, 0, 255);
        public static Color CornflowerBlue => new Color(100, 149, 237, 255);
        public static Color Gray => new Color(128, 128, 128, 255);
        public static Color Orange => new Color(255, 165, 0, 255);
        public static Color Magenta => new Color(255, 0, 255, 255);
        public static Color Cyan => new Color(0, 255, 255, 255);

        public static Color Multiply(Color c, float scale) => c * scale;
        public static Color operator *(Color c, float scale) =>
            new Color((int)(c.R * scale), (int)(c.G * scale), (int)(c.B * scale), (int)(c.A * scale));
        public static bool operator ==(Color a, Color b) => a.PackedValue == b.PackedValue;
        public static bool operator !=(Color a, Color b) => a.PackedValue != b.PackedValue;
        public bool Equals(Color other) => PackedValue == other.PackedValue;
        public override bool Equals(object obj) => obj is Color c && Equals(c);
        public override int GetHashCode() => (int)PackedValue;
    }

    public struct Point : IEquatable<Point>
    {
        public int X;
        public int Y;
        public Point(int x, int y) { X = x; Y = y; }
        public static Point Zero => new Point(0, 0);
        public static bool operator ==(Point a, Point b) => a.X == b.X && a.Y == b.Y;
        public static bool operator !=(Point a, Point b) => !(a == b);
        public bool Equals(Point other) => X == other.X && Y == other.Y;
        public override bool Equals(object obj) => obj is Point p && Equals(p);
        public override int GetHashCode() => HashCode.Combine(X, Y);
    }

    public struct Rectangle : IEquatable<Rectangle>
    {
        public int X, Y, Width, Height;
        public Rectangle(int x, int y, int width, int height) { X = x; Y = y; Width = width; Height = height; }
        public static Rectangle Empty => new Rectangle(0, 0, 0, 0);
        public int Left => X;
        public int Right => X + Width;
        public int Top => Y;
        public int Bottom => Y + Height;
        public bool IsEmpty => Width == 0 && Height == 0 && X == 0 && Y == 0;
        public Point Location { get => new Point(X, Y); set { X = value.X; Y = value.Y; } }
        public Point Center => new Point(X + Width / 2, Y + Height / 2);
        public bool Contains(int x, int y) => x >= X && x < X + Width && y >= Y && y < Y + Height;
        public bool Contains(Point p) => Contains(p.X, p.Y);
        public void Offset(int dx, int dy) { X += dx; Y += dy; }
        public void Offset(Point p) { X += p.X; Y += p.Y; }
        public void Inflate(int horizontal, int vertical) { X -= horizontal; Y -= vertical; Width += horizontal * 2; Height += vertical * 2; }
        public bool Intersects(Rectangle r) => r.Left < Right && Left < r.Right && r.Top < Bottom && Top < r.Bottom;
        public static Rectangle Intersect(Rectangle a, Rectangle b)
        {
            int x1 = Math.Max(a.X, b.X), y1 = Math.Max(a.Y, b.Y);
            int x2 = Math.Min(a.Right, b.Right), y2 = Math.Min(a.Bottom, b.Bottom);
            return (x2 > x1 && y2 > y1) ? new Rectangle(x1, y1, x2 - x1, y2 - y1) : Empty;
        }
        public static bool operator ==(Rectangle a, Rectangle b) => a.X == b.X && a.Y == b.Y && a.Width == b.Width && a.Height == b.Height;
        public static bool operator !=(Rectangle a, Rectangle b) => !(a == b);
        public bool Equals(Rectangle other) => this == other;
        public override bool Equals(object obj) => obj is Rectangle r && Equals(r);
        public override int GetHashCode() => HashCode.Combine(X, Y, Width, Height);
    }

    public struct Vector2 : IEquatable<Vector2>
    {
        public float X, Y;
        public Vector2(float x, float y) { X = x; Y = y; }
        public Vector2(float v) { X = v; Y = v; }
        public static Vector2 Zero => new Vector2(0f, 0f);
        public static Vector2 One => new Vector2(1f, 1f);
        public static Vector2 UnitX => new Vector2(1f, 0f);
        public static Vector2 UnitY => new Vector2(0f, 1f);
        public float Length() => MathF.Sqrt(X * X + Y * Y);
        public float LengthSquared() => X * X + Y * Y;
        public void Normalize() { float l = Length(); if (l > 1e-7f) { X /= l; Y /= l; } }
        public static float Dot(Vector2 a, Vector2 b) => a.X * b.X + a.Y * b.Y;
        public static float Distance(Vector2 a, Vector2 b) => (a - b).Length();
        public static float DistanceSquared(Vector2 a, Vector2 b) => (a - b).LengthSquared();
        public static Vector2 Transform(Vector2 p, Matrix m) =>
            new Vector2(p.X * m.M11 + p.Y * m.M21 + m.M41, p.X * m.M12 + p.Y * m.M22 + m.M42);
        public static void Transform(ref Vector2 p, ref Matrix m, out Vector2 res) =>
            res = new Vector2(p.X * m.M11 + p.Y * m.M21 + m.M41, p.X * m.M12 + p.Y * m.M22 + m.M42);
        public static Vector2 operator +(Vector2 a, Vector2 b) => new Vector2(a.X + b.X, a.Y + b.Y);
        public static Vector2 operator -(Vector2 a, Vector2 b) => new Vector2(a.X - b.X, a.Y - b.Y);
        public static Vector2 operator -(Vector2 a) => new Vector2(-a.X, -a.Y);
        public static Vector2 operator *(Vector2 a, float s) => new Vector2(a.X * s, a.Y * s);
        public static Vector2 operator *(float s, Vector2 a) => new Vector2(a.X * s, a.Y * s);
        public static Vector2 operator *(Vector2 a, Vector2 b) => new Vector2(a.X * b.X, a.Y * b.Y);
        public static Vector2 operator /(Vector2 a, float s) => new Vector2(a.X / s, a.Y / s);
        public static bool operator ==(Vector2 a, Vector2 b) => a.X == b.X && a.Y == b.Y;
        public static bool operator !=(Vector2 a, Vector2 b) => !(a == b);
        public bool Equals(Vector2 other) => X == other.X && Y == other.Y;
        public override bool Equals(object obj) => obj is Vector2 v && Equals(v);
        public override int GetHashCode() => HashCode.Combine(X, Y);
    }

    public struct Vector3 : IEquatable<Vector3>
    {
        public float X, Y, Z;
        public Vector3(float x, float y, float z) { X = x; Y = y; Z = z; }
        public Vector3(Vector2 v, float z) { X = v.X; Y = v.Y; Z = z; }
        public static Vector3 Zero => new Vector3(0f, 0f, 0f);
        public static Vector3 One => new Vector3(1f, 1f, 1f);
        public float Length() => MathF.Sqrt(X * X + Y * Y + Z * Z);
        public float LengthSquared() => X * X + Y * Y + Z * Z;
        public void Normalize() { float l = Length(); if (l > 1e-7f) { X /= l; Y /= l; Z /= l; } }
        public static float Dot(Vector3 a, Vector3 b) => a.X * b.X + a.Y * b.Y + a.Z * b.Z;
        public static Vector3 Cross(Vector3 a, Vector3 b) => new Vector3(a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X);
        public static void Cross(ref Vector3 a, ref Vector3 b, out Vector3 res) => res = Cross(a, b);
        public static Vector3 operator -(Vector3 a) => new Vector3(-a.X, -a.Y, -a.Z);
        public static Vector3 operator /(Vector3 a, float s) => new Vector3(a.X / s, a.Y / s, a.Z / s);
        public static Vector3 Transform(Vector3 p, Matrix m) =>
            new Vector3(p.X * m.M11 + p.Y * m.M21 + p.Z * m.M31 + m.M41,
                        p.X * m.M12 + p.Y * m.M22 + p.Z * m.M32 + m.M42,
                        p.X * m.M13 + p.Y * m.M23 + p.Z * m.M33 + m.M43);
        public static void Transform(ref Vector3 p, ref Matrix m, out Vector3 res) => res = Transform(p, m);
        public static Vector3 operator +(Vector3 a, Vector3 b) => new Vector3(a.X + b.X, a.Y + b.Y, a.Z + b.Z);
        public static Vector3 operator -(Vector3 a, Vector3 b) => new Vector3(a.X - b.X, a.Y - b.Y, a.Z - b.Z);
        public static Vector3 operator *(Vector3 a, float s) => new Vector3(a.X * s, a.Y * s, a.Z * s);
        public static bool operator ==(Vector3 a, Vector3 b) => a.X == b.X && a.Y == b.Y && a.Z == b.Z;
        public static bool operator !=(Vector3 a, Vector3 b) => !(a == b);
        public bool Equals(Vector3 other) => this == other;
        public override bool Equals(object obj) => obj is Vector3 v && Equals(v);
        public override int GetHashCode() => HashCode.Combine(X, Y, Z);
    }

    public struct Matrix : IEquatable<Matrix>
    {
        public float M11, M12, M13, M14;
        public float M21, M22, M23, M24;
        public float M31, M32, M33, M34;
        public float M41, M42, M43, M44;

        public Matrix(float m11, float m12, float m13, float m14,
                      float m21, float m22, float m23, float m24,
                      float m31, float m32, float m33, float m34,
                      float m41, float m42, float m43, float m44)
        {
            M11 = m11; M12 = m12; M13 = m13; M14 = m14;
            M21 = m21; M22 = m22; M23 = m23; M24 = m24;
            M31 = m31; M32 = m32; M33 = m33; M34 = m34;
            M41 = m41; M42 = m42; M43 = m43; M44 = m44;
        }

        public static Matrix Identity => new Matrix(1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1);

        public static Matrix CreateTranslation(float x, float y, float z) =>
            new Matrix(1,0,0,0, 0,1,0,0, 0,0,1,0, x,y,z,1);
        public static Matrix CreateTranslation(Vector3 v) => CreateTranslation(v.X, v.Y, v.Z);
        public static Matrix CreateScale(float x, float y, float z) =>
            new Matrix(x,0,0,0, 0,y,0,0, 0,0,z,0, 0,0,0,1);
        public static Matrix CreateScale(float s) => CreateScale(s, s, s);
        public static Matrix CreateRotationZ(float radians)
        {
            float c = MathF.Cos(radians), s = MathF.Sin(radians);
            return new Matrix(c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1);
        }
        public static Matrix CreateOrthographicOffCenter(float left, float right, float bottom, float top, float zNear, float zFar)
        {
            float invRL = 1f / (right - left);
            float invTB = 1f / (top - bottom);
            float invFN = 1f / (zNear - zFar);
            return new Matrix(
                2f * invRL, 0, 0, 0,
                0, 2f * invTB, 0, 0,
                0, 0, invFN, 0,
                -(right + left) * invRL, -(top + bottom) * invTB, zNear * invFN, 1f);
        }
        public static Matrix CreateLookAt(Vector3 eye, Vector3 target, Vector3 up) => Identity;
        public static Matrix CreatePerspectiveFieldOfView(float fov, float aspect, float zNear, float zFar) => Identity;

        public static Matrix Multiply(Matrix a, Matrix b) => a * b;
        public static void Multiply(ref Matrix a, ref Matrix b, out Matrix r) => r = a * b;
        public static Matrix operator *(Matrix a, Matrix b)
        {
            return new Matrix(
                a.M11*b.M11 + a.M12*b.M21 + a.M13*b.M31 + a.M14*b.M41,
                a.M11*b.M12 + a.M12*b.M22 + a.M13*b.M32 + a.M14*b.M42,
                a.M11*b.M13 + a.M12*b.M23 + a.M13*b.M33 + a.M14*b.M43,
                a.M11*b.M14 + a.M12*b.M24 + a.M13*b.M34 + a.M14*b.M44,

                a.M21*b.M11 + a.M22*b.M21 + a.M23*b.M31 + a.M24*b.M41,
                a.M21*b.M12 + a.M22*b.M22 + a.M23*b.M32 + a.M24*b.M42,
                a.M21*b.M13 + a.M22*b.M23 + a.M23*b.M33 + a.M24*b.M43,
                a.M21*b.M14 + a.M22*b.M24 + a.M23*b.M34 + a.M24*b.M44,

                a.M31*b.M11 + a.M32*b.M21 + a.M33*b.M31 + a.M34*b.M41,
                a.M31*b.M12 + a.M32*b.M22 + a.M33*b.M32 + a.M34*b.M42,
                a.M31*b.M13 + a.M32*b.M23 + a.M33*b.M33 + a.M34*b.M43,
                a.M31*b.M14 + a.M32*b.M24 + a.M33*b.M34 + a.M34*b.M44,

                a.M41*b.M11 + a.M42*b.M21 + a.M43*b.M31 + a.M44*b.M41,
                a.M41*b.M12 + a.M42*b.M22 + a.M43*b.M32 + a.M44*b.M42,
                a.M41*b.M13 + a.M42*b.M23 + a.M43*b.M33 + a.M44*b.M43,
                a.M41*b.M14 + a.M42*b.M24 + a.M43*b.M34 + a.M44*b.M44);
        }
        public static bool operator ==(Matrix a, Matrix b) =>
            a.M11==b.M11 && a.M12==b.M12 && a.M13==b.M13 && a.M14==b.M14 &&
            a.M21==b.M21 && a.M22==b.M22 && a.M23==b.M23 && a.M24==b.M24 &&
            a.M31==b.M31 && a.M32==b.M32 && a.M33==b.M33 && a.M34==b.M34 &&
            a.M41==b.M41 && a.M42==b.M42 && a.M43==b.M43 && a.M44==b.M44;
        public static bool operator !=(Matrix a, Matrix b) => !(a == b);
        public bool Equals(Matrix other) => this == other;
        public override bool Equals(object obj) => obj is Matrix m && Equals(m);
        public override int GetHashCode() => HashCode.Combine(M11, M22, M41, M42);
    }

    public class GameTime
    {
        public TimeSpan TotalGameTime { get; set; }
        public TimeSpan ElapsedGameTime { get; set; }
        public bool IsRunningSlowly { get; set; }
        public GameTime() { }
        public GameTime(TimeSpan total, TimeSpan elapsed) { TotalGameTime = total; ElapsedGameTime = elapsed; }
    }

    public class TextInputEventArgs : EventArgs
    {
        public char Character { get; }
        public Input.Keys Key { get; }
        public TextInputEventArgs(char ch, Input.Keys key) { Character = ch; Key = key; }
    }

    public class GameWindow
    {
        public string Title { get; set; } = "Peggle";
        public bool AllowUserResizing { get; set; }
        public Rectangle ClientBounds { get; set; } = new Rectangle(0, 0, 640, 480);
        public DisplayOrientation CurrentOrientation => DisplayOrientation.LandscapeLeft;
        public event EventHandler<EventArgs> ClientSizeChanged;
        public event EventHandler<EventArgs> OrientationChanged;
        public event EventHandler<TextInputEventArgs> TextInput;
    }

    public class GameServiceContainer : IServiceProvider
    {
        public object GetService(Type serviceType) => null;
    }

    public class ExitingEventArgs : EventArgs { }
}
