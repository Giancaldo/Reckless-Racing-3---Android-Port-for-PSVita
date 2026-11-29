/*
 * Copyright (C) 2021      Andy Nguyen
 * Copyright (C) 2021-2022 Rinnegatamante
 * Copyright (C) 2022-2024 Volodymyr Atamanenko
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

#include "utils/init.h"

#include "utils/dialog.h"
#include "utils/glutil.h"
#include "utils/logger.h"
#include "utils/utils.h"
#include "utils/settings.h"

#include <reimpl/controls.h>

#include <string.h>

#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/kernel/clib.h>
#include <psp2/io/fcntl.h>
#include <psp2/power.h>

#include <falso_jni/FalsoJNI.h>
#include <so_util/so_util.h>
#include <fios/fios.h>

// Base addresses for the Android libraries.
// libRRZ.so needs ~8 MB (text + data + bss), so it ends around 0x987D0000.
// libgnustl_shared.so is small (~1 MB) and goes right after it.
// (0x9A000000 is used by kuser_patch() in patch.c.)
#define LOAD_ADDRESS        0x98000000
#define GNUSTL_LOAD_ADDRESS 0x99000000

extern so_module so_mod;
extern so_module gnustl_mod;

void soloader_init_all() {
    // Start every run with a fresh log file.
    sceIoRemove(DATA_PATH "log.txt");

	// Launch `app0:configurator.bin` on `-config` init param
    sceAppUtilInit(&(SceAppUtilInitParam){}, &(SceAppUtilBootParam){});
    SceAppUtilAppEventParam eventParam;
    sceClibMemset(&eventParam, 0, sizeof(SceAppUtilAppEventParam));
    sceAppUtilReceiveAppEvent(&eventParam);
    if (eventParam.type == 0x05) {
        char buffer[2048];
        sceAppUtilAppEventParseLiveArea(&eventParam, buffer);
        if (strstr(buffer, "-config"))
            sceAppMgrLoadExec("app0:/configurator.bin", NULL, NULL);
    }

    // Set default overclock values
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);

#ifdef USE_SCELIBC_IO
    if (fios_init(DATA_PATH) == 0)
        l_success("FIOS initialized.");
#endif

    if (!module_loaded("kubridge")) {
        l_fatal("kubridge is not loaded.");
        fatal_error("Error: kubridge.skprx is not installed.");
    }
    l_success("kubridge check passed.");

    if (!file_exists(SO_PATH) || !file_exists(GNUSTL_PATH)) {
        fatal_error("Looks like you haven't installed the data files for this "
                    "port, or they are in an incorrect location. Please make "
                    "sure that you have %s and %s files exactly at that path.",
                    SO_PATH, GNUSTL_PATH);
    }

    // 1. The C++ runtime first: libRRZ.so imports ~110 symbols from it.
    if (so_file_load(&gnustl_mod, GNUSTL_PATH, GNUSTL_LOAD_ADDRESS) < 0) {
        l_fatal("libgnustl_shared.so could not be loaded.");
        fatal_error("Error: could not load %s.", GNUSTL_PATH);
    }
    l_success("libgnustl_shared.so loaded.");

    // 2. The game.
    if (so_file_load(&so_mod, SO_PATH, LOAD_ADDRESS) < 0) {
        l_fatal("SO could not be loaded.");
        fatal_error("Error: could not load %s.", SO_PATH);
    }
    l_success("libRRZ.so loaded.");

    settings_load();
    l_success("Settings loaded.");

    so_relocate(&gnustl_mod);
    so_relocate(&so_mod);
    l_success("SO relocated.");

    // so_resolve() looks in the DT_NEEDED libraries that are already loaded
    // first (libRRZ.so -> libgnustl_shared.so), then in our dynlib table.
    resolve_imports(&gnustl_mod);
    resolve_imports(&so_mod);
    l_success("SO imports resolved.");

    so_patch();
    l_success("SO patched.");

    so_flush_caches(&gnustl_mod);
    so_flush_caches(&so_mod);
    l_success("SO caches flushed.");

    // Constructors: the C++ runtime before the game, like the Android linker.
    so_initialize(&gnustl_mod);
    l_success("libgnustl_shared.so initialized.");
    so_initialize(&so_mod);
    l_success("SO initialized.");

    gl_preload();
    l_success("OpenGL preloaded.");

    jni_init();
    l_success("FalsoJNI initialized.");

#ifndef NDK_PORT
    controls_init();
    l_success("Controls initialized.");
#endif
}
