<p align="center">
  <img alt="PeggleMini Logo" src="./logo.png" width="320"/>
</p>

<h1 align="center">PeggleMini</h1>

<p align="center">
  <strong>Port of Peggle (Deluxe, Nights, Extreme, WoW &amp; Dual Shot) for Miyoo Mini / Miyoo Mini Plus </strong>
</p>

---

## Controls

### In-Game
| Button | Action |
|---|---|
| **D-Pad** | Aim cannon |
| **L2 / R2** *(hold)* | Precision slow aim |
| **L1 / R1** | 1-step micro-adjust aim |
| **A** | Shoot / Claude's Flippers |
| **X** *(hold)* | Fast-Forward |
| **Y** | Zoom in / out |
| **START / B** | Pause / Options |
| **MENU** | Save level & exit to OnionOS (auto-resumes on relaunch) |

### Menus & System
| Button | Action |
|---|---|
| **D-Pad** | Navigate menus |
| **A** | Confirm / Select |
| **B** | Back / Cancel |
| **L1 / R1** | Switch level pages / tabs |
| **MENU** | Exit to OnionOS |

---

## Installation (OnionOS)

1. Download **`Peggle_Miyoo_BYOD.zip`** from the [**Releases**](../../releases) page and extract it to the root of your Miyoo microSD card so files land under:
   ```text
   /mnt/SDCARD/Roms/PORTS/
   ├── Games/Peggle/
   ├── Shortcuts/Puzzle games/Peggle.port
   └── Imgs/Peggle.png
   ```
2. Download **`PeggleHD-windows-x64.zip`** (or `PeggleHD-linux-x64.tar.gz`) from the [**`aidrum/peggle-enhanced` Releases**](https://github.com/aidrum/peggle-enhanced/releases) page, and copy its **`Content/`** folder directly into:
   ```text
   /mnt/SDCARD/Roms/PORTS/Games/Peggle/Content/
   ```
   *(No PC tools or scripts required — just copy the `Content/` folder as-is.)*
3. On your Miyoo, open **Games → Ports → `~Import ports`**, then launch **Ports → Puzzle games → Peggle**.
4. **First Launch (Automatic On-Console Optimization):** On the first run, `peggle_opt` will automatically convert the raw textures to native 16-bit `.mtex` and downsample SFX to 22.05 kHz mono directly on your Miyoo (~1.5–3 minutes with an on-screen progress bar), then launch the game automatically. Every subsequent launch skips optimization in 0 ms.
5. *(Optional)* To add custom Peggle Nights `.pak` level packs, copy them into `/mnt/SDCARD/Roms/PORTS/Games/Peggle/levelpacks/`.

---

## Building from Source

### Prerequisites
- **[.NET 8.0 SDK](https://dotnet.microsoft.com/download/dotnet/8.0)** (required for `linux-arm` `glibc 2.28` compatibility on Miyoo's Linux 4.9.84 kernel).
- **Docker** with [`aemiii91/miyoomini-toolchain:latest`](https://hub.docker.com/r/aemiii91/miyoomini-toolchain) (or any `arm-linux-gnueabihf-gcc` toolchain containing SigmaStar `libmi_ao` / `libmi_sys` libs).

### 1. Build Native ARMv7 Backend (`libpeggle_miyoo.so` & `peggle_opt`)

```bash
docker run --rm -v "$(pwd)/MiyooNative:/work" -w /work aemiii91/miyoomini-toolchain:latest bash -lc 'export PATH=/opt/miyoomini-toolchain/usr/bin:$PATH; make'
```

This outputs:
- `MiyooNative/libpeggle_miyoo.so` — NEON software renderer, SigmaStar `MI_AO` audio engine, evdev input, and `MTX1` texture decoder.
- `MiyooNative/peggle_opt` — Standalone on-console asset optimizer.

### 2. Publish .NET 8 Self-Contained ARMv7 Runtime & Game

```bash
dotnet publish Peggle.Miyoo/Peggle.Miyoo.csproj \
  -c Release \
  -r linux-arm \
  --self-contained true \
  -p:TargetMiyoo=true \
  -o dist/publish_miyoo
```

### 3. Assemble the OnionOS Port Folder

1. Copy `packaging/PORTS/` to your staging `Roms/PORTS/` directory.
2. Copy the published files from `dist/publish_miyoo/` (excluding `*.pdb` and `createdump`), `MiyooNative/libpeggle_miyoo.so`, and `MiyooNative/peggle_opt` into `Roms/PORTS/Games/Peggle/`.
3. Supply the game's `Content/` folder (`Content.Shared` merged with `Content.HD` from `aidrum/peggle-enhanced`) inside `Roms/PORTS/Games/Peggle/Content/`.
   - *(Optional)* You can pre-optimize `Content/` on PC by compiling `MiyooNative/peggle_opt.c` for Linux host (e.g. inside the Docker container: `gcc -O3 MiyooNative/peggle_opt.c -lm -o peggle_opt_host`) and running `./peggle_opt_host Roms/PORTS/Games/Peggle/Content`.

---

## Credits & Acknowledgments

- **[aidrum/peggle-enhanced](https://github.com/aidrum/peggle-enhanced)** by **aidrum** and **TheAwesomeBlue** — the original Peggle iOS decompilation and MonoGame port this project runs on.
- **[PlantsVsZombies.NET](https://github.com/Mewnojs/PlantsVsZombies.NET)** by **Mewnojs** & **[Bejeweled Plus](https://github.com/ariidesu/BejeweledPlus)** by **ariidesu** — SexyAppFramework C# foundation.
- **OnionOS** & **Miyoo Mini Homebrew Community** — toolchain and port standards.
- **PopCap Games** — original creators of *Peggle* and *Peggle Nights*.
