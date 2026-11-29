/*
 * main.c -- Reckless Racing 3 loader for PS Vita.
 *
 * RR3 (Pixelbite, 2016) runs on the same Polarbit "Fuse" engine as RR2, with
 * an extra "BITE" layer on top. The game code is libRRZ.so, which needs
 * libgnustl_shared.so (the Android C++ runtime): we load both.
 *
 * On Android the Java side (classes.dex) drives the native code like this:
 *   Fuse.onCreate()       -> Glue.JniStart()
 *                            MainTask() -> FuseOnInit(ctx, ctx, sensor, system, audio, egl)
 *   Fuse.onStart()        -> BiteJni.InitCppTest(screenInches, totalMem,
 *                                                framesPerBuffer, sampleRate)
 *   Fuse.onResume()       -> BiteJni.OnResume()
 *   surfaceChanged(w, h)  -> Jni.OnEvent(Display=3, ReSize=0, w, h, 0)
 *   render thread         -> FuseEgl.Activate(true)
 *                            Jni.OnCreate(apkPath, filesDir + "/")
 *                            Jni.OnEvent(Application=0, Focus=2, 1, 0, 0)
 *   every frame           -> Jni.OnEvent(Application=0, Update=1, 0, 0, 0)
 *                            (returns 0 when the game wants to quit)
 *   touch                 -> BiteJni.OnTouchBegin(id, x, y) / OnTouchMove / OnTouchEnd(id)
 *   gamepad               -> BiteJni.JoystickStateChange(connected)
 *                            BiteJni.JoystickButton(mask, down)
 *                            BiteJni.JoystickAxisInput(rx, ry, lx, ly)
 *                            BiteJni.JoystickAnalogButtons(lt, rt)
 *   Fuse.runOnUIThread(p) -> (UI thread) BiteJni.RunOnUiThreadHandler(p)
 *   audio thread          -> Jni.AudioMix(directByteBuffer, frames)
 * We do the same here, from our own main loop.
 */

#include "utils/init.h"
#include "utils/glutil.h"
#include "utils/logger.h"
#include "utils/dialog.h"

#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/stat.h>
#include <psp2/audioout.h>
#include <psp2/ctrl.h>

#include <falso_jni/FalsoJNI.h>
#include <so_util/so_util.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>

#ifndef NDK_PORT
#include "reimpl/controls.h"
#else
#include <falso_ndk/FalsoNDK.h>
#endif

#include "rr3.h"

int _newlib_heap_size_user = 256 * 1024 * 1024;

#ifdef USE_SCELIBC_IO
int sceLibcHeapSize = 4 * 1024 * 1024;
#endif

so_module so_mod;     // libRRZ.so (the game)
so_module gnustl_mod; // libgnustl_shared.so (C++ runtime used by the game)

#define SCREEN_W 960
#define SCREEN_H 544

/* Fake Java objects: FalsoJNI dispatches by method name, objects are opaque. */
#define FAKE_OBJ ((void *)0x42424242)

/* Event constants (from com.polarbit.fuse.Jni) */
enum {
    EV_APPLICATION = 0, EV_INPUT = 1, EV_SYSTEM = 2, EV_DISPLAY = 3,
    EV_SENSOR = 4, EV_JOYSTICK = 5, EV_CONNECT = 6, EV_MEDIA = 7,
};
enum { APP_EXIT = 0, APP_UPDATE = 1, APP_FOCUS = 2 };
enum { DISPLAY_RESIZE = 0 };

/* Gamepad button masks (from MainTask$RenderSurface.onKeyDown) */
enum {
    PAD_LEFT = 1, PAD_RIGHT = 2, PAD_UP = 4, PAD_DOWN = 8,
    PAD_A = 16, PAD_B = 32, PAD_BACK = 64, PAD_X = 128, PAD_Y = 256,
    PAD_L1 = 512, PAD_R1 = 1024, PAD_START = 2048,
};

/* Native entry points of libRRZ.so */
static int  (*Jni_OnCreate)(void *env, void *cls, void *apk_path, void *files_path);
static int  (*Jni_OnEvent)(void *env, void *cls, int type, int a, int b, int c, int d);
static void (*Jni_AudioMix)(void *env, void *cls, void *byte_buffer, int frames);
static void (*MainTask_FuseOnInit)(void *env, void *cls, void *a, void *b,
                                   void *c, void *d, void *e, void *f);
static void (*Glue_JniStart)(void *env, void *thiz);
static void (*BiteJni_InitCppTest)(void *env, void *cls, float screen_inches,
                                   long long total_mem, int frames_per_buffer,
                                   int sample_rate);
static void (*BiteJni_OnResume)(void *env, void *cls);
static void (*BiteJni_RunOnUiThreadHandler)(void *env, void *cls, long long ptr);
static void (*BiteJni_OnTouchBegin)(void *env, void *cls, int id, int x, int y);
static void (*BiteJni_OnTouchMove)(void *env, void *cls, int id, int x, int y);
static void (*BiteJni_OnTouchEnd)(void *env, void *cls, int id);
static void (*BiteJni_JoystickStateChange)(void *env, void *cls, int connected);
static void (*BiteJni_JoystickButton)(void *env, void *cls, int mask, int down);
static void (*BiteJni_JoystickAxisInput)(void *env, void *cls,
                                         float rx, float ry, float lx, float ly);
static void (*BiteJni_JoystickAnalogButtons)(void *env, void *cls, float lt, float rt);

/* ------------------------------------------------------------------------ */
/* Deferred events (things Java would post asynchronously, e.g. DRM result) */

#define EVQ_SIZE 32
static int evq[EVQ_SIZE][5];
static volatile int evq_head = 0, evq_tail = 0;

void rr3_queue_event(int type, int a, int b, int c, int d) {
    int next = (evq_head + 1) % EVQ_SIZE;
    if (next == evq_tail) {
        l_warn("event queue full, dropping event %d/%d", type, a);
        return;
    }
    evq[evq_head][0] = type; evq[evq_head][1] = a; evq[evq_head][2] = b;
    evq[evq_head][3] = c;    evq[evq_head][4] = d;
    evq_head = next;
}

/* Fuse.runOnUIThread(long): Java runs BiteJni.RunOnUiThreadHandler(long) later
 * on the UI thread. We run it from the main loop, before the next frame. */
#define UIQ_SIZE 64
static long long uiq[UIQ_SIZE];
static volatile int uiq_head = 0, uiq_tail = 0;
static SceKernelLwMutexWork uiq_lock;

void rr3_run_on_ui_thread(long long ptr) {
    sceKernelLockLwMutex(&uiq_lock, 1, NULL);
    int next = (uiq_head + 1) % UIQ_SIZE;
    if (next == uiq_tail) {
        l_error("UI queue full, dropping task 0x%llx", ptr);
    } else {
        uiq[uiq_head] = ptr;
        uiq_head = next;
    }
    sceKernelUnlockLwMutex(&uiq_lock, 1);
}

static void flush_events(void) {
    while (evq_tail != evq_head) {
        int *e = evq[evq_tail];
        l_info("delivering queued event %d/%d", e[0], e[1]);
        Jni_OnEvent(&jni, NULL, e[0], e[1], e[2], e[3], e[4]);
        evq_tail = (evq_tail + 1) % EVQ_SIZE;
    }
    while (1) {
        sceKernelLockLwMutex(&uiq_lock, 1, NULL);
        if (uiq_tail == uiq_head) {
            sceKernelUnlockLwMutex(&uiq_lock, 1);
            break;
        }
        long long ptr = uiq[uiq_tail];
        uiq_tail = (uiq_tail + 1) % UIQ_SIZE;
        sceKernelUnlockLwMutex(&uiq_lock, 1);
        BiteJni_RunOnUiThreadHandler(&jni, FAKE_OBJ, ptr);
    }
}

/* ------------------------------------------------------------------------ */
/* Frame swap: the game calls FuseEgl.EglUpdateDisplay() at the end of a frame */

static volatile int swapped_this_frame = 0;
static volatile unsigned int swap_count = 0;
extern volatile unsigned int rr3_stat_clear, rr3_stat_draw;

void tr_end_frame(unsigned int draws_this_frame);
extern volatile int rr3_trace_request;

void rr3_swap(void) {
    static unsigned int last_draws = 0;
    unsigned int d = rr3_stat_draw;
    gl_swap();
    swapped_this_frame = 1;
    swap_count++;
    tr_end_frame(d - last_draws);
    last_draws = d;
}

/* ---- Watchdog (debug) ----------------------------------------------------
 * A separate thread that
 *  - writes in the log when a frame takes more than 2 seconds;
 *  - when L + R + SELECT + START are held for ~1 second, crashes on purpose.
 *    Because it crashes in ITS OWN thread, the core dump (.psp2dmp in
 *    ux0:data) shows exactly where the main (game) thread is at that moment.
 */
static volatile int wd_frame = -1;
static volatile SceUInt64 wd_frame_start = 0;

static int watchdog_thread(SceSize args, void *argp) {
    const unsigned int combo = SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER |
                               SCE_CTRL_SELECT | SCE_CTRL_START;
    int held = 0, last_warned_frame = -2;
    SceUInt64 last_warn = 0;
    while (1) {
        sceKernelDelayThread(100 * 1000);

        SceCtrlData pad;
        sceCtrlPeekBufferPositive(0, &pad, 1);
        // L + R + SELECT (without START) for ~0.5 s: trace 2 frames of GL calls
        {
            static int tr_held = 0;
            const unsigned int tc = SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER | SCE_CTRL_SELECT;
            if ((pad.buttons & tc) == tc && !(pad.buttons & SCE_CTRL_START)) {
                if (++tr_held == 5) {
                    l_warn("Trace combo: tracing the next 2 frames.");
                    rr3_trace_request = 1;
                }
            } else {
                tr_held = 0;
            }
        }
        if ((pad.buttons & combo) == combo) {
            if (++held == 10) {
                l_warn("Debug combo: frame %d, forcing a crash to get a core dump.", wd_frame);
                sceKernelDelayThread(200 * 1000);
                *(volatile int *)0 = 0;
            }
        } else {
            held = 0;
        }

        SceUInt64 now = sceKernelGetProcessTimeWide();
        int f = wd_frame;
        SceUInt64 start = wd_frame_start;
        if (f >= 0 && start && now - start > 2000000 && now - last_warn > 2000000) {
            l_warn("watchdog: frame %d is taking %llu ms (swaps %u, glClear %u, draws %u)",
                   f, (now - start) / 1000, swap_count, rr3_stat_clear, rr3_stat_draw);
            last_warn = now;
            last_warned_frame = f;
        }
        (void)last_warned_frame;
    }
    return 0;
}

static void watchdog_start(void) {
#ifndef DEBUG_SOLOADER
    // Release build: no watchdog (it only writes to the log, and its button
    // combo crashes the game on purpose to get a core dump).
    return;
#endif
    SceUID th = sceKernelCreateThread("rr3_watchdog", watchdog_thread, 0x10000100,
                                      16 * 1024, 0, 0, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
}

/* ------------------------------------------------------------------------ */
/* Audio: on Android an AudioTrack callback calls Jni.AudioMix(buffer, frames).
 * We run our own thread that does the same and feeds the Vita audio port.   */

#define AUDIO_GRAIN 1024 /* frames per AudioMix call (multiple of 64) */

static int audio_rate = 44100, audio_channels = 2;
static volatile int audio_running = 0;
static SceUID audio_thid = -1;

/* The native code gets the buffer through GetDirectBufferAddress(); our fake
 * "ByteBuffer" object is simply the buffer pointer itself. */
static void *rr3_GetDirectBufferAddress(JNIEnv *env, jobject buf) {
    return (void *)buf;
}

void rr3_audio_create(int rate, int channels, int bits, int size) {
    l_info("audio create: %d Hz, %d ch, %d bit, buffer %d", rate, channels, bits, size);
    audio_rate = rate;
    audio_channels = (channels == 1) ? 1 : 2;
    if (bits != 16)
        l_warn("audio: %d-bit requested, only 16-bit is supported", bits);
}

static int audio_thread(SceSize args, void *argp) {
    int bytes = AUDIO_GRAIN * audio_channels * 2;
    int16_t *buf = memalign(64, bytes);
    memset(buf, 0, bytes);

    int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, AUDIO_GRAIN, audio_rate,
                                   audio_channels == 2 ? SCE_AUDIO_OUT_MODE_STEREO
                                                       : SCE_AUDIO_OUT_MODE_MONO);
    if (port < 0) {
        l_error("audio: sceAudioOutOpenPort failed: 0x%08x (rate %d)", port, audio_rate);
        free(buf);
        return sceKernelExitDeleteThread(0);
    }
    int vol[2] = { SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB };
    sceAudioOutSetVolume(port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);
    l_success("audio: port open (%d Hz, %d ch)", audio_rate, audio_channels);

    while (audio_running) {
        Jni_AudioMix(&jni, NULL, buf, AUDIO_GRAIN);
        sceAudioOutOutput(port, buf); // blocks until the hardware needs more
    }

    sceAudioOutReleasePort(port);
    free(buf);
    return sceKernelExitDeleteThread(0);
}

void rr3_audio_start(void) {
    if (audio_running) return;
    if (!Jni_AudioMix) {
        l_error("audio: AudioMix not found");
        return;
    }
    audio_running = 1;
    audio_thid = sceKernelCreateThread("rr3_audio", audio_thread, 0x10000100,
                                       256 * 1024, 0, 0, NULL);
    if (audio_thid >= 0)
        sceKernelStartThread(audio_thid, 0, NULL);
    else
        l_error("audio: thread creation failed 0x%08x", audio_thid);
}

void rr3_audio_stop(void) {
    audio_running = 0;
}

/* ------------------------------------------------------------------------ */

static void *resolve(const char *name) {
    void *p = (void *)so_symbol(&so_mod, name);
    if (!p) fatal_error("Symbol not found in the game library:\n%s", name);
    return p;
}

static void gamepad_update(void);

int main() {
    sceKernelCreateLwMutex(&uiq_lock, "rr3_uiq", 0, 0, NULL);

    soloader_init_all();

    // Some engines build paths from this variable.
    setenv("EXTERNAL_STORAGE", "/sdcard", 1);
    sceIoMkdir(DATA_PATH "files", 0777);

    int (*JNI_OnLoad)(void *jvm) = resolve("JNI_OnLoad");
    Jni_OnCreate        = resolve("Java_com_polarbit_fuse_Jni_OnCreate");
    Jni_OnEvent         = resolve("Java_com_polarbit_fuse_Jni_OnEvent");
    Jni_AudioMix        = resolve("Java_com_polarbit_fuse_Jni_AudioMix");
    MainTask_FuseOnInit = resolve("Java_com_polarbit_fuse_MainTask_FuseOnInit");
    Glue_JniStart       = resolve("Java_com_pixelbite_bite_Glue_JniStart");
    BiteJni_InitCppTest = resolve("Java_com_polarbit_fuse_BiteJni_InitCppTest");
    BiteJni_OnResume    = resolve("Java_com_polarbit_fuse_BiteJni_OnResume");
    BiteJni_RunOnUiThreadHandler  = resolve("Java_com_polarbit_fuse_BiteJni_RunOnUiThreadHandler");
    BiteJni_OnTouchBegin          = resolve("Java_com_polarbit_fuse_BiteJni_OnTouchBegin");
    BiteJni_OnTouchMove           = resolve("Java_com_polarbit_fuse_BiteJni_OnTouchMove");
    BiteJni_OnTouchEnd            = resolve("Java_com_polarbit_fuse_BiteJni_OnTouchEnd");
    BiteJni_JoystickStateChange   = resolve("Java_com_polarbit_fuse_BiteJni_JoystickStateChange");
    BiteJni_JoystickButton        = resolve("Java_com_polarbit_fuse_BiteJni_JoystickButton");
    BiteJni_JoystickAxisInput     = resolve("Java_com_polarbit_fuse_BiteJni_JoystickAxisInput");
    BiteJni_JoystickAnalogButtons = resolve("Java_com_polarbit_fuse_BiteJni_JoystickAnalogButtons");

    // FalsoJNI does not implement direct buffers; we need one for audio.
    ((struct JNINativeInterface *)jni)->GetDirectBufferAddress = rr3_GetDirectBufferAddress;

    l_info("JNI_OnLoad...");
    JNI_OnLoad(&jvm);

    // Fuse.onCreate(): "new Glue()" calls JniStart() before anything else.
    l_info("Glue.JniStart...");
    Glue_JniStart(&jni, FAKE_OBJ);

    l_info("gl_init...");
    gl_init();

    l_info("FuseOnInit...");
    MainTask_FuseOnInit(&jni, NULL, FAKE_OBJ, FAKE_OBJ, FAKE_OBJ, FAKE_OBJ, FAKE_OBJ, FAKE_OBJ);

    // Fuse.onStart(): screen size in inches, total RAM in bytes, and the
    // preferred audio buffer size / sample rate.
    l_info("BiteJni.InitCppTest...");
    BiteJni_InitCppTest(&jni, FAKE_OBJ, 5.0f, 512LL * 1024 * 1024, 1024, 44100);

    // Fuse.onResume()
    l_info("BiteJni.OnResume...");
    BiteJni_OnResume(&jni, FAKE_OBJ);

    l_info("Display resize %dx%d...", SCREEN_W, SCREEN_H);
    Jni_OnEvent(&jni, NULL, EV_DISPLAY, DISPLAY_RESIZE, SCREEN_W, SCREEN_H, 0);

    l_info("OnCreate...");
    // The APK path must start with '/' (see GetObbPath in java.c);
    // io.c redirects /sdcard/ to DATA_PATH.
    jstring apk   = jni->NewStringUTF(&jni, "/sdcard/base.apk");
    jstring files = jni->NewStringUTF(&jni, DATA_PATH "files/");
    int ok = Jni_OnCreate(&jni, NULL, apk, files);
    l_info("OnCreate returned %d", ok);
    if (!ok) {
        fatal_error("The game failed to start (OnCreate returned 0).\n"
                    "Please send me " DATA_PATH "log.txt");
    }

    // Same as Android after the surface is ready and the app has focus.
    Jni_OnEvent(&jni, NULL, EV_DISPLAY, DISPLAY_RESIZE, SCREEN_W, SCREEN_H, 0);
    Jni_OnEvent(&jni, NULL, EV_APPLICATION, APP_FOCUS, 1, 0, 0);

    // The Vita always has its "gamepad" connected.
    BiteJni_JoystickStateChange(&jni, FAKE_OBJ, 1);

    l_success("Entering main loop.");
    watchdog_start();
    int frame = 0;
    SceUInt64 t_last = sceKernelGetProcessTimeWide();
    int warned_no_swap = 0;
    while (1) {
        controls_poll();
        gamepad_update();
        flush_events();

        swapped_this_frame = 0;
        wd_frame_start = sceKernelGetProcessTimeWide();
        wd_frame = frame;
        int keep_running = Jni_OnEvent(&jni, NULL, EV_APPLICATION, APP_UPDATE, 0, 0, 0);

        if (!swapped_this_frame && !warned_no_swap) {
            // Like on Android, only the game decides when to show a frame
            // (FuseEgl.EglUpdateDisplay). Swapping ourselves showed empty or
            // old frames in between, which looked like heavy flickering.
            l_info("frame %d: the game did not swap (normal while loading)", frame);
            warned_no_swap = 1;
        }

        SceUInt64 t_now = sceKernelGetProcessTimeWide();
        unsigned int ms = (unsigned int)((t_now - wd_frame_start) / 1000);
        if (frame < 3 || frame % 600 == 0 || ms > 500) {
            l_info("frame %d done in %u ms, %u ms since last report (swaps %u, glClear %u, draws %u)",
                   frame, ms, (unsigned int)((t_now - t_last) / 1000),
                   swap_count, rr3_stat_clear, rr3_stat_draw);
            t_last = t_now;
        }
        // vitaGL memory still free (to spot leaks / exhaustion before a crash)
        if (frame % 6000 == 0 || ms > 500)
            l_info("mem free: vram %u KB, ram %u KB, phycont %u KB, budget %u KB",
                   (unsigned int)(vglMemFree(VGL_MEM_VRAM) / 1024),
                   (unsigned int)(vglMemFree(VGL_MEM_RAM) / 1024),
                   (unsigned int)(vglMemFree(VGL_MEM_SLOW) / 1024),
                   (unsigned int)(vglMemFree(VGL_MEM_BUDGET) / 1024));
        frame++;

        if (!keep_running) {
            l_info("Game requested exit.");
            break;
        }
    }

    rr3_audio_stop();
    sceKernelExitProcess(0);
    return 0;
}

#ifndef NDK_PORT

/* ---- Touch: Vita ids -> Android pointer ids (0..9) ---- */
#define MAX_POINTERS 10
static int pointer_vita_id[MAX_POINTERS];
static int pointer_used[MAX_POINTERS];

void controls_handler_touch(int32_t id, float x, float y, ControlsAction action) {
    int slot = -1;
    for (int i = 0; i < MAX_POINTERS; i++)
        if (pointer_used[i] && pointer_vita_id[i] == id) { slot = i; break; }

    if (action == CONTROLS_ACTION_DOWN) {
        if (slot < 0) {
            for (int i = 0; i < MAX_POINTERS; i++)
                if (!pointer_used[i]) { slot = i; break; }
            if (slot < 0) return;
        }
        pointer_used[slot] = 1;
        pointer_vita_id[slot] = id;
        BiteJni_OnTouchBegin(&jni, FAKE_OBJ, slot, (int)x, (int)y);
    } else if (action == CONTROLS_ACTION_MOVE) {
        if (slot < 0) return;
        BiteJni_OnTouchMove(&jni, FAKE_OBJ, slot, (int)x, (int)y);
    } else {
        if (slot < 0) return;
        pointer_used[slot] = 0;
        BiteJni_OnTouchEnd(&jni, FAKE_OBJ, slot);
    }
}

/* ---- Buttons -> gamepad (the game has native gamepad support) ---- */
static int pad_l_down = 0, pad_r_down = 0;
static float stick_lx = 0, stick_ly = 0, stick_rx = 0, stick_ry = 0;
static int gamepad_dirty = 1;

void controls_handler_key(int32_t keycode, ControlsAction action) {
    int down = (action == CONTROLS_ACTION_DOWN);
    int mask = 0;
    switch (keycode) {
        case AKEYCODE_DPAD_LEFT:     mask = PAD_LEFT;  break;
        case AKEYCODE_DPAD_RIGHT:    mask = PAD_RIGHT; break;
        case AKEYCODE_DPAD_UP:       mask = PAD_UP;    break;
        case AKEYCODE_DPAD_DOWN:     mask = PAD_DOWN;  break;
        case AKEYCODE_BUTTON_A:      mask = PAD_A;     break; // Cross
        case AKEYCODE_BUTTON_B:      mask = PAD_B;     break; // Circle
        case AKEYCODE_BUTTON_X:      mask = PAD_X;     break; // Square
        case AKEYCODE_BUTTON_Y:      mask = PAD_Y;     break; // Triangle
        case AKEYCODE_BUTTON_START:  mask = PAD_START; break;
        case AKEYCODE_BUTTON_SELECT: mask = PAD_BACK;  break;
        case AKEYCODE_BUTTON_L1:
            // L = left shoulder + left (analog) trigger
            mask = PAD_L1; pad_l_down = down; gamepad_dirty = 1; break;
        case AKEYCODE_BUTTON_R1:
            // R = right shoulder + right (analog) trigger
            mask = PAD_R1; pad_r_down = down; gamepad_dirty = 1; break;
        default: return;
    }
    BiteJni_JoystickButton(&jni, FAKE_OBJ, mask, down);
}

void controls_handler_analog(ControlsStickId which, float x, float y, ControlsAction action) {
    if (which == CONTROLS_STICK_LEFT) {
        if (x != stick_lx || y != stick_ly) gamepad_dirty = 1;
        stick_lx = x; stick_ly = y;
    } else {
        if (x != stick_rx || y != stick_ry) gamepad_dirty = 1;
        stick_rx = x; stick_ry = y;
    }
}

static void gamepad_update(void) {
    if (!gamepad_dirty) return;
    gamepad_dirty = 0;
    BiteJni_JoystickAxisInput(&jni, FAKE_OBJ, stick_rx, stick_ry, stick_lx, stick_ly);
    BiteJni_JoystickAnalogButtons(&jni, FAKE_OBJ, pad_l_down ? 1.0f : 0.0f,
                                  pad_r_down ? 1.0f : 0.0f);
}
#else
static void gamepad_update(void) {}
#endif
