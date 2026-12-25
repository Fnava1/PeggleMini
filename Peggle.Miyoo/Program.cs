using System;
using System.IO;
using System.Runtime.InteropServices;
using MiyooBackend;
using Sexy;

namespace Peggle.Miyoo
{
    public static class Program
    {
        private static unsafe uint[] NativeDecodeImage(byte[] fileData, out int width, out int height)
        {
            width = 0;
            height = 0;
            if (fileData == null || fileData.Length == 0) return null;
            fixed (byte* bp = fileData)
            {
                uint* px = Native.miyoo_decode_image(bp, fileData.Length, out width, out height);
                if (px == null || width <= 0 || height <= 0) return null;
                try
                {
                    int n = width * height;
                    uint[] managed = new uint[n];
                    fixed (uint* mp = managed)
                    {
                        System.Buffer.MemoryCopy(px, mp, (long)n * 4L, (long)n * 4L);
                    }
                    return managed;
                }
                finally
                {
                    Native.miyoo_free_decoded(px);
                }
            }
        }

        public static void Main(string[] args)
        {
            if (Environment.GetEnvironmentVariable("PEGGLE_DEBUG") == "1")
            {
                Console.WriteLine($"[BOOT] Managed Main() entered @ {Native.miyoo_time_ns() / 1_000_000.0:F0}ms");
            }
            string baseDir = AppContext.BaseDirectory;
            string storage = Environment.GetEnvironmentVariable("SEXY_STORAGE_DIR")
                             ?? Path.Combine(baseDir, "userdata");
            Directory.CreateDirectory(storage);

            string levelPacks = Path.Combine(baseDir, "levelpacks");
            try { Directory.CreateDirectory(levelPacks); } catch { }
            CustomLevelPacks.sFolders.Add(levelPacks);

            /* Use native C stb_image decoder in libpeggle_miyoo.so */
            ImageFileLoader.PlatformDecoder = NativeDecodeImage;

            Sexy.Main.AppFactory = game => new ThunderballApp(game);
            try
            {
                using (Sexy.Main game = new Sexy.Main())
                {
                    game.applicationStoragePath = storage;
                    game.Window.Title = "Peggle HD";
                    game.Run();
                }
            }
            catch (Exception ex)
            {
                try { File.WriteAllText(Path.Combine(storage, "last_crash.txt"), ex.ToString()); } catch { }
                Console.Error.WriteLine(ex.ToString());
                throw;
            }
        }
    }
}
