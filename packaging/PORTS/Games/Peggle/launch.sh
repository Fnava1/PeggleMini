#!/bin/sh
DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR"

# Disable swap on microSD
swapoff -a 2>/dev/null || true

# Multi-tier hardware detection (immune to Wi-Fi off)
IS_PLUS=0
if [ -f "/tmp/deviceModel" ]; then
    [ "$(cat /tmp/deviceModel 2>/dev/null)" = "354" ] && IS_PLUS=1
elif [ -f "/customer/app/axp_test" ]; then
    IS_PLUS=1
elif [ -x "/mnt/SDCARD/.tmp_update/bin/axp" ] && /mnt/SDCARD/.tmp_update/bin/axp 0 >/dev/null 2>&1; then
    IS_PLUS=1
elif grep -qi "plus" /proc/cmdline 2>/dev/null || [ -d "/sys/class/net/wlan0" ]; then
    IS_PLUS=1
fi

if [ "$IS_PLUS" -eq 1 ]; then
    CPU_FREQ=1800
else
    CPU_FREQ=1400
fi
export TARGET_CPU_MHZ="$CPU_FREQ"

if [ -x "/mnt/SDCARD/.tmp_update/bin/cpuclock" ]; then
    /mnt/SDCARD/.tmp_update/bin/cpuclock "$CPU_FREQ" 2>/dev/null || true
fi

# Isolate audioserver only if launched outside launch_standalone.sh
if [ "$ONION_PORT" != "1" ]; then
    if [ -f "/mnt/SDCARD/.tmp_update/script/stop_audioserver.sh" ]; then
        /mnt/SDCARD/.tmp_update/script/stop_audioserver.sh 2>/dev/null || true
    else
        killall -9 audioserver audioserver.mod 2>/dev/null || true
    fi
fi

cleanup() {
    if [ -x "/mnt/SDCARD/.tmp_update/bin/cpuclock" ]; then
        /mnt/SDCARD/.tmp_update/bin/cpuclock 1200 2>/dev/null || true
    fi
    if [ -f "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor" ]; then
        echo ondemand > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null || true
    fi
    if [ "$ONION_PORT" != "1" ] && ! pgrep audioserver >/dev/null 2>&1; then
        if [ -x "/mnt/SDCARD/miyoo/app/audioserver" ]; then
            /mnt/SDCARD/miyoo/app/audioserver 0 >/dev/null 2>&1 &
        fi
    fi
    sync
}
trap cleanup EXIT INT TERM HUP

# .NET 8 ARMv7 runtime flags for Miyoo Mini (Linux 4.9.84, glibc 2.28, no libicu)
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1
export DOTNET_EnableWriteXorExecute=0
export DOTNET_TieredCompilation=0
export DOTNET_GCHeapHardLimit=0x2800000
unset LD_PRELOAD
export LD_LIBRARY_PATH="$DIR:/mnt/SDCARD/miyoo/lib:/config/lib:/customer/lib:/lib:$LD_LIBRARY_PATH"
export SEXY_STORAGE_DIR="$DIR/userdata"

mkdir -p "$DIR/userdata" "$DIR/levelpacks"

# Ensure 640x480 double-buffer framebuffer (guards Mini v4 / Flip 752x560 resume from Game Switcher)
if [ -f "/sys/class/graphics/fb0/virtual_size" ] && command -v fbset >/dev/null 2>&1; then
    VSIZE="$(cat /sys/class/graphics/fb0/virtual_size 2>/dev/null)"
    VH="${VSIZE#*,}"
    if [ -n "$VH" ] && [ "$VH" -lt 960 ] 2>/dev/null; then
        fbset -g 640 480 640 960 32 2>/dev/null || true
    fi
fi

# Guard against launching before BYOD Content/ assets are copied (prevents empty .miyoo_opt_v1 marker)
if [ ! -d "$DIR/Content/images" ]; then
    exit 1
fi

# Auto-optimize raw assets on first launch on console (skipped instantly if pre-optimized)
if [ ! -f "$DIR/Content/.miyoo_opt_v1" ] && [ -x "$DIR/peggle_opt" ]; then
    "$DIR/peggle_opt" "$DIR/Content" >/dev/null 2>&1 || true
fi

# Silence runtime I/O to microSD unless PEGGLE_DEBUG=1
if [ "$PEGGLE_DEBUG" = "1" ]; then
    ./PeggleMiyoo > "$DIR/peggle_debug.log" 2>&1
else
    ./PeggleMiyoo > /dev/null 2>&1
fi

exit 0
