/*
 * PeepeeBox for iOS - the funworld Photo Play cabinet (PeepeeBox) on iPad and iPhone.
 *
 *          iOS front end, emulator half: android/native/android_main.cpp with the
 *          JNI interface replaced by the plain C one in ppb.h, and the frames
 *          kept in a buffer the app draws from (ppb_frame_lock).  No Objective-C
 *          here: the app (ios/app) is the only part that knows UIKit.
 *
 *          iOS apps may not generate code, so the build has no recompiler
 *          (DYNAREC=OFF) and the 486 runs on the interpreter.
 *
 * Authors: PeepeeBox contributors
 */
#include "ppb.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/char.h>
#include <86box/funworld_io.h>
#include <86box/mouse.h>
#include <86box/thread.h>
#include <86box/timer.h>
#include <86box/network.h> /* after thread.h and timer.h */
#include <86box/nvr.h>
#include <86box/photoplay.h>
#include <86box/plat.h>
#include <86box/ui.h>
#include <86box/video.h>

extern bool fast_forward; /* sound.h declares it only when bool is a C macro */
extern int  nvr_dosave;
extern int  hard_reset_pending;
extern int  hdd_manager;
extern int  hdd_manager_asked;
extern void ack_pause(void);
extern volatile int android_speed_percent; /* android_ui.c */
}


#define LOGI(...) do { fprintf(stderr, "PeepeeBox: " __VA_ARGS__); fputc('\n', stderr); } while (0)
#define LOGE(...) LOGI(__VA_ARGS__)

bool cpu_thread_running = false;

static std::thread      emu_thread;
static std::thread      onesec_thread;
static std::atomic_bool onesec_run { false };

/* The newest frame, guarded: the emulation thread writes, the app's display
   link reads. */
static std::mutex            frame_mtx;
static std::vector<uint32_t> frame;
static int                   frame_w   = 0;
static int                   frame_h   = 0;
static unsigned              frame_seq = 0;

static std::recursive_mutex blit_mtx;
extern "C" void startblit(void) { blit_mtx.lock(); }
extern "C" void endblit(void) { blit_mtx.unlock(); }

/* A finished frame: the visible part of monitor 0's buffer, x/y/w/h, as XRGB
   words (B, G, R, X in memory), which is what the app's CGImage takes as is. */
static void
ios_blit(int x, int y, int w, int h, int monitor_index)
{
    if ((monitor_index != 0) || (w <= 0) || (h <= 0) || (w > 2048) || (h > 2048) || (monitors[0].target_buffer == NULL)) {
        video_blit_complete_monitor(monitor_index);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(frame_mtx);
        if ((w != frame_w) || (h != frame_h)) {
            frame.assign((size_t) w * (size_t) h, 0);
            frame_w = w;
            frame_h = h;
        }
        for (int r = 0; r < h; r++)
            memcpy(&frame[(size_t) r * (size_t) w], &(monitors[0].target_buffer->line[y + r][x]), (size_t) w * sizeof(uint32_t));
        frame_seq++;
    }
    video_blit_complete_monitor(monitor_index);
}

/* ---- the emulation thread (qt_main.cpp's main_thread_fn) ------------------- */

static void
emu_thread_fn()
{
    using clock = std::chrono::steady_clock;
    plat_set_thread_name(nullptr, "main_thread");
    is_cpu_thread = 1;

    const int64_t quantum_ns  = force_10ms ? 10000000LL : 1000000LL;
    const int64_t max_debt_ns = 50000000LL;
    int64_t       debt_ns     = 0;
    int           frames      = 0;
    auto          old_t       = clock::now();

    while (!is_quit && cpu_thread_run) {
        const auto now = clock::now();
        debt_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(now - old_t).count();
        old_t = now;
        if (debt_ns > max_debt_ns)
            debt_ns = max_debt_ns;

        if (((debt_ns >= quantum_ns) || fast_forward) && !dopause) {
            pc_run();

            /* Every 2 emulated seconds the machine status is saved. */
            if ((++frames >= (force_10ms ? 200 : 2000)) && nvr_dosave) {
                nvr_save();
                nvr_dosave = 0;
                frames     = 0;
            }

            if (!fast_forward && (debt_ns >= quantum_ns))
                debt_ns -= quantum_ns;
            else
                debt_ns = 0;
        } else {
            if (hard_reset_pending) {
                hard_reset_pending = 0;
                pc_reset_hard_close();
                pc_reset_hard_init();
            }
            if (dopause)
                ack_pause();
            plat_delay_ms(1);
        }
    }

    cpu_thread_running = false;
    is_quit            = 1;
}

/* ---- the app's interface (ppb.h) ------------------------------------------- */

int
ppb_init(const char *cdir)
{
    std::string dir = cdir ? cdir : "";
    if (dir.empty() || (dir.back() != '/'))
        dir += '/';

    static std::string usr, roms, log;
    usr  = dir;
    roms = dir + "roms/";
    log  = dir + "86box.log";
    char *argv[] = { (char *) "PeepeeBox", (char *) "-P", (char *) usr.c_str(), (char *) "-R", (char *) roms.c_str(),
                     (char *) "-L", (char *) log.c_str(), nullptr };

    if (!pc_init(7, argv)) {
        LOGE("pc_init failed");
        return 1;
    }
    if (!pc_init_roms()) {
        LOGE("no ROMs in %s", roms.c_str());
        return 2;
    }
    pc_init_modules();

    /* As on Android: the app's Machine Manager is the only way an image reaches
       the drive, and the touchscreen is the cabinet's only pointer. */
    hdd_manager              = 1;
    hdd_manager_asked        = 1;
    mouse_input_mode_initial = 1;
    mouse_input_mode         = 1;
    video_setblit(ios_blit);
    LOGI("initialised in %s", usr.c_str());
    return 0;
}

void
ppb_start(void)
{
    if (cpu_thread_running)
        return;
    pc_reset_hard_init();
    plat_pause(0);

    cpu_thread_run     = 1;
    cpu_thread_running = true;
    emu_thread         = std::thread(emu_thread_fn);

    onesec_run    = true;
    onesec_thread = std::thread([]() {
        plat_set_thread_name(nullptr, "onesec");
        auto next = std::chrono::steady_clock::now();
        while (onesec_run) {
            next += std::chrono::seconds(1);
            std::this_thread::sleep_until(next);
            if (onesec_run)
                pc_onesec();
        }
    });
}

void
ppb_stop(void)
{
    onesec_run = false;
    if (onesec_thread.joinable())
        onesec_thread.join();
    cpu_thread_run = 0;
    if (emu_thread.joinable())
        emu_thread.join();
    nvr_save();
    config_save();
    pc_close(nullptr);
}

/* Background / foreground.  iOS may end a background app without notice, so a
   pause also saves what the machine keeps (the disk is written through). */
void
ppb_pause(int paused)
{
    plat_pause(paused ? 1 : 0);
    if (paused) {
        nvr_save();
        config_save();
    }
}

int  ppb_is_running(void) { return cpu_thread_running ? 1 : 0; }
int  ppb_speed(void) { return android_speed_percent; }
void ppb_hard_reset(void) { hard_reset_pending = 1; }
void ppb_pulse(int line) { funworld_io_pulse(line); }

void
ppb_touch(float x, float y, int down)
{
    mouse_x_abs               = (x < 0.0f) ? 0.0 : ((x > 1.0f) ? 1.0 : x);
    mouse_y_abs               = (y < 0.0f) ? 0.0 : ((y > 1.0f) ? 1.0 : y);
    mouse_tablet_in_proximity = 1;
    if (mouse_input_mode == 0)
        mouse_input_mode = 1; /* the buttons go to the tablet only in absolute mode */
    mouse_set_buttons_ex(down ? 1 : 0);
}

static bool
pp20_repaired(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    char sec[8] = { 0 };
    const bool ok = (fseeko(f, 512, SEEK_SET) == 0) && (fread(sec, 1, 8, f) == 8) && !memcmp(sec, "PPBOXCC1", 8);
    fclose(f);
    return ok;
}

int
ppb_identify(const char *path, char *label, size_t lsz, char *note, size_t nsz)
{
    char banner[160] = "";
    char terr[32]    = "";
    if (lsz)
        label[0] = '\0';
    if (nsz)
        note[0] = '\0';

    const bool dongle = photoplay_identify_ex(path, label, lsz, banner, sizeof(banner), terr, sizeof(terr));
    const bool pp20   = !dongle && photoplay_identify_pp20(path, label, lsz, banner, sizeof(banner), terr, sizeof(terr));
    if (!dongle && !pp20) {
        snprintf(note, nsz, "Not a Photo Play image");
        return 0;
    }
    if (pp20 && !pp20_repaired(path))
        snprintf(note, nsz, "Photo Play 2.0, not repaired with ppfix: the games will not start");
    return 1;
}

void
ppb_select(const char *path)
{
    const bool running = cpu_thread_running;
    const int  was     = dopause;
    if (running)
        plat_pause(1);

    photoplay_set_selected_image(path);

    char ident[96] = { 0 };
    photoplay_image_label(path, ident, sizeof(ident));
    if (ident[0]) {
        strncpy(vm_name, ident, sizeof(vm_name) - 1);
        vm_name[sizeof(vm_name) - 1] = '\0';
    }

    config_save();
    if (running) {
        config_changed = 2;
        pc_reset_hard();
        plat_pause(was);
    }
}

int
ppb_frame_lock(unsigned *seq, const uint32_t **pixels, int *w, int *h)
{
    frame_mtx.lock();
    if ((frame_seq == *seq) || frame.empty()) {
        frame_mtx.unlock();
        return 0;
    }
    *seq    = frame_seq;
    *pixels = frame.data();
    *w      = frame_w;
    *h      = frame_h;
    return 1;
}

void
ppb_frame_unlock(void)
{
    frame_mtx.unlock();
}
