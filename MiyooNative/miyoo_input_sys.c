#define _GNU_SOURCE
#include "peggle_miyoo.h"

#include <fcntl.h>
#include <linux/input.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

extern int miyoo_video_init(void);
extern void miyoo_video_shutdown(void);

static volatile sig_atomic_t s_exit_requested = 0;
static volatile int s_lid_closed = 0;
static int s_ev_fd = -1;
static uint32_t s_btn_mask = 0;

/* Clock Watchdog (POSIX sysfs only, zero fork/system) */
static pthread_t s_wd_thread;
static volatile int s_wd_running = 0;
static int s_target_mhz = 1500;

static void write_sysfs_str(const char* path, const char* val) {
    int fd = open(path, O_WRONLY);
    if (fd >= 0) {
        ssize_t w = write(fd, val, strlen(val));
        (void)w;
        close(fd);
    }
}

static void restore_clock_after_sleep(void) {
    char khz[32];
    snprintf(khz, sizeof(khz), "%d000", s_target_mhz);
    write_sysfs_str("/sys/devices/system/cpu/cpu1/online", "1");
    write_sysfs_str("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", "userspace");
    write_sysfs_str("/sys/devices/system/cpu/cpu0/cpufreq/scaling_setspeed", khz);
}

uint64_t miyoo_time_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

/* Hybrid monotonic pacer defeating Linux CONFIG_HZ=100 (10ms tick) with zero overshoot */
void miyoo_sleep_until_ns(uint64_t target_ns) {
    uint64_t now = miyoo_time_ns();
    if (now >= target_ns) return;
    uint64_t diff_ns = target_ns - now;
    if (diff_ns > 15000000ULL) {
        usleep((useconds_t)((diff_ns - 14000000ULL) / 1000ULL));
    }
    while (miyoo_time_ns() < target_ns) {
        sched_yield();
    }
}

static void* watchdog_thread_main(void* arg) {
    (void)arg;
    uint64_t last_ns = miyoo_time_ns();
    while (s_wd_running) {
        usleep(500000);
        uint64_t now_ns = miyoo_time_ns();
        if (now_ns > last_ns && (now_ns - last_ns) > 1200000000ULL) {
            /* Console resumed from OnionOS keymon sleep */
            restore_clock_after_sleep();
        }
        last_ns = now_ns;
    }
    return NULL;
}

static void sig_handler(int sig) {
    (void)sig;
    s_exit_requested = 1;
}

int miyoo_init(int target_w, int target_h) {
    (void)target_w;
    (void)target_h;
    s_exit_requested = 0;
    s_lid_closed = 0;
    s_btn_mask = 0;

    signal(SIGTERM, sig_handler);
    signal(SIGINT, sig_handler);
    signal(SIGHUP, sig_handler);

    const char* env_mhz = getenv("TARGET_CPU_MHZ");
    if (env_mhz && atoi(env_mhz) >= 1200 && atoi(env_mhz) <= 1800) {
        s_target_mhz = atoi(env_mhz);
    }

    s_ev_fd = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);

    if (miyoo_video_init() != 0) return -1;
    miyoo_audio_init(44100);

    s_wd_running = 1;
    pthread_create(&s_wd_thread, NULL, watchdog_thread_main, NULL);
    return 0;
}

void miyoo_shutdown(void) {
    if (s_wd_running) {
        s_wd_running = 0;
        pthread_join(s_wd_thread, NULL);
    }
    miyoo_audio_shutdown();
    miyoo_video_shutdown();
    if (s_ev_fd >= 0) {
        close(s_ev_fd);
        s_ev_fd = -1;
    }
}

int miyoo_should_exit(void) {
    return (int)s_exit_requested;
}

void miyoo_request_exit(void) {
    s_exit_requested = 1;
}

int miyoo_is_lid_closed(void) {
    return s_lid_closed;
}

static uint32_t map_keycode(uint16_t code) {
    switch (code) {
        case KEY_UP:        return MIYOO_BTN_UP;
        case KEY_DOWN:      return MIYOO_BTN_DOWN;
        case KEY_LEFT:      return MIYOO_BTN_LEFT;
        case KEY_RIGHT:     return MIYOO_BTN_RIGHT;
        case KEY_SPACE:     return MIYOO_BTN_A;
        case KEY_LEFTCTRL:  return MIYOO_BTN_B;
        case KEY_LEFTSHIFT: return MIYOO_BTN_X;
        case KEY_LEFTALT:   return MIYOO_BTN_Y;
        case KEY_E:         return MIYOO_BTN_L1;
        case KEY_T:         return MIYOO_BTN_R1;
        case KEY_TAB:       return MIYOO_BTN_L2;
        case KEY_BACKSPACE: return MIYOO_BTN_R2;
        case KEY_ENTER:     return MIYOO_BTN_START;
        case KEY_RIGHTCTRL: return MIYOO_BTN_SELECT;
        case KEY_ESC:
        case KEY_HOME:      return MIYOO_BTN_MENU;
        default:            return 0;
    }
}

uint32_t miyoo_poll_input(void) {
    if (s_ev_fd < 0) return s_btn_mask;
    struct input_event ev;
    while (read(s_ev_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if (ev.type == EV_KEY) {
            uint32_t bit = map_keycode(ev.code);
            if (bit) {
                if (ev.value != 0) s_btn_mask |= bit;
                else s_btn_mask &= ~bit;
            }
        } else if (ev.type == EV_SW && ev.code == SW_LID) {
            s_lid_closed = (ev.value != 0) ? 1 : 0;
        }
    }
    return s_btn_mask;
}
