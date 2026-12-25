<p align="center">
  <img alt="PeggleMini Logo" src="./logo.png" width="320"/>
</p>

<h1 align="center">PeggleMini</h1>

<p align="center">
  <strong>Native Port of Peggle (Deluxe, Nights, Extreme, WoW &amp; Dual Shot) for Miyoo Mini / Miyoo Mini Plus / Miyoo Mini Flip (OnionOS)</strong>
</p>

<p align="center">
  <em>100% original C# <code>Peggle</code> + <code>SexyFramework</code> game code from <a href="https://github.com/aidrum/peggle-enhanced">aidrum/peggle-enhanced</a> running natively at locked <strong>60 FPS / 100 Hz</strong> on SigmaStar SSD202D via <strong>.NET 8 (linux-arm)</strong> + custom <strong>ARMv7 NEON</strong> software renderer &amp; <strong>SigmaStar MI_AO</strong> audio backend.</em>
</p>

---

## Features

- **100% Original Game Engine:** Runs the unmodified core C# gameplay, physics, AI, levels, trophies, and saves from `aidrum/peggle-enhanced` — zero simulations or rewrites.
- **Complete Content Support:** Peggle Deluxe, Peggle Nights, Peggle Extreme, Peggle World of Warcraft, Peggle Dual Shot, plus Nights custom `.pak` level packs.
- **Locked 60 FPS / 100 Hz Simulation:** Decoupled 100 Hz original physics loop and 60 Hz dual-core ARMv7 NEON software renderer (`RGB565`/`ARGB4444` with 2D 2×2 bilinear load-time smoothing and zero-LOH native C texture loading).
- **Accurate 48 kHz Stereo Hardware Audio:** Direct SigmaStar `libmi_ao.so` + `libmi_sys.so` DMA audio output bypassing the half-speed `mi_alsa` kernel stereo bug, with OnionOS `VOL+`/`VOL-` hardware volume support and 22.05 kHz mono downsampled SFX.
- **Native `MTX1` (`.mtex`) Asset Pipeline + On-Console Optimizer (`peggle_opt`):** Pre-baked 16-bit RLE textures with precomputed alpha bounds cut boot times and eliminate menu/level transition stutters. If raw assets are installed (BYOD), `peggle_opt` automatically optimizes them on first launch directly on the console with a framebuffer progress bar.
- **Instant In-Level Auto-Resume (`MENU`):** Pressing `MENU` mid-level atomically saves your progress (`.tmp` + `fsync` + atomic rename) and relaunching jumps straight back into your level across all modes (Deluxe, Nights, Extreme, WoW, Quick Play, Challenge, and Duel) with an anti-death-loop safety guard.
- **Handheld UX & 5-Language Controls Guide:** Auto-default `"Miyoo"` profile, high-contrast menu highlight, refined D-Pad + `L1`/`R1` + `L2`/`R2` aiming and Claude's Flippers support, plus a localized (`ES`, `EN`, `FR`, `DE`, `IT`) in-game **CONTROLS** screen replacing the dead App Store *"More Games"* sign.
- **OnionOS Port Standard:** Packaged cleanly under `/mnt/SDCARD/Roms/PORTS/` with `~Import ports` compatibility, Miyoo Mini v4 / Flip `fbset` guard, and anti-ghosting framebuffer cleanup on exit.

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

1. Download the latest release ZIP from the [**Releases**](../../releases) page.
2. Extract the archive to the root of your Miyoo microSD card so files land under:
   ```text
   /mnt/SDCARD/Roms/PORTS/
   ├── Games/Peggle/
   ├── Shortcuts/Puzzle games/Peggle.port
   └── Imgs/Peggle.png
   ```
3. On your Miyoo, open **Games → Ports → `~Import ports`** (or launch directly from **Ports → Puzzle games → Peggle**).
4. *(Optional)* To add custom Peggle Nights `.pak` level packs, copy them into `/mnt/SDCARD/Roms/PORTS/Games/Peggle/levelpacks/`.

> **BYOD / Raw Assets Note:** If you build from source and supply unoptimized `Content/` files (`Content.Shared` + `Content.HD` from [`aidrum/peggle-enhanced`](https://github.com/aidrum/peggle-enhanced)) without `Content/.miyoo_opt_v1`, `launch.sh` will automatically run `peggle_opt` once on the console to convert textures to `.mtex` and SFX to 22.05 kHz mono.

---

## Building from Source

### Prerequisites
- **[.NET 8.0 SDK](https://dotnet.microsoft.com/download/dotnet/8.0)** (required for `linux-arm` `glibc 2.28` compatibility on Miyoo's Linux 4.9.84 kernel).
- **Docker** with [`aemiii91/miyoomini-toolchain:latest`](https://hub.docker.com/r/aemiii91/miyoomini-toolchain) (or any `arm-linux-gnueabihf-gcc` toolchain containing SigmaStar `libmi_ao` / `libmi_sys` libs).

### 1. Build Native ARMv7 Backend (`libpeggle_miyoo.so` & `peggle_opt`)

```bash
docker run --rm -v "$(pwd)/MiyooNative:/work" -w /work aemiii91/miyoomini-toolchain:latest make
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

## Repository Structure

```text
├── Peggle/             # Original Peggle C# game code (with #if MIYOO adaptations)
├── SexyFramework/      # Original SexyFramework C# layer (with atomic saves & .mtex loader)
├── MiyooXna/           # Lightweight MonoGame/XNA shim targeting libpeggle_miyoo.so
├── Peggle.Miyoo/       # .NET 8 linux-arm entrypoint & crash logger
├── MiyooNative/        # Native ARMv7 C/NEON video, SigmaStar MI_AO audio, evdev input & peggle_opt
└── packaging/PORTS/    # OnionOS Port scripts (launch.sh, Peggle.port) & box art
```

---

## Credits & Acknowledgments

- **[aidrum/peggle-enhanced](https://github.com/aidrum/peggle-enhanced)** by **aidrum** and **TheAwesomeBlue** — the original Peggle iOS decompilation and MonoGame port this project runs on.
- **[PlantsVsZombies.NET](https://github.com/Mewnojs/PlantsVsZombies.NET)** by **Mewnojs** & **[Bejeweled Plus](https://github.com/ariidesu/BejeweledPlus)** by **ariidesu** — SexyAppFramework C# foundation.
- **OnionOS** & **Miyoo Mini Homebrew Community** — toolchain and port standards.
- **PopCap Games** — original creators of *Peggle* and *Peggle Nights*.
