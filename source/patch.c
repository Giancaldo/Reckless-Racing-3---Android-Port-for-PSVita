/*
 * Copyright (C) 2023 Volodymyr Atamanenko
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

/**
 * @file  patch.c
 * @brief Patching some of the .so internal functions or bridging them to native
 *        for better compatibility.
 */

#include <kubridge.h>
#include <so_util/so_util.h>
#include <stdio.h>
#include <string.h>
#include <vitasdk.h>

#ifdef __cplusplus
extern "C"
{
#endif
	extern so_module so_mod;
	extern so_module gnustl_mod;
#ifdef __cplusplus
};
#endif

#define SCE_KERNEL_MEMBLOCK_TYPE_USER_RX (0x0C20D050)

#include "utils/logger.h"
#include "utils/dialog.h"
#include "reimpl/sys.h"
#include <stdbool.h>

void __kuser_memory_barrier(void) {
	__sync_synchronize();
}

static int kuser_patch_range(uintptr_t start, size_t size) {
	int n = 0;
	uint32_t patched_addr;
	for (uintptr_t addr = start & ~3; addr + 4 <= start + size; addr += 4) {
		uint32_t *a = (uint32_t *)addr;
		if (*a == 0xFFFF0FC0) {
			patched_addr = 0x9A000FC0;
		} else if (*a == 0xFFFF0FA0) {
			patched_addr = 0x9A000FA0;
		} else {
			continue;
		}
		kuKernelCpuUnrestrictedMemcpy((void *)addr, &patched_addr, sizeof(uint32_t));
		n++;
	}
	return n;
}

static void kuser_patch_module(so_module *mod) {
	int n = kuser_patch_range(mod->text_base, mod->text_size);
	for (int i = 0; i < mod->n_data; i++)
		n += kuser_patch_range(mod->data_base[i], mod->data_size[i]);
	l_info("kuser_patch: %d pointer(s) patched in module at 0x%08x", n, mod->text_base);
}

void kuser_patch(void) {
	SceKernelAllocMemBlockKernelOpt opt;
	memset(&opt, 0, sizeof(SceKernelAllocMemBlockKernelOpt));
	opt.size = sizeof(SceKernelAllocMemBlockKernelOpt);
	opt.attr = 0x1;
	opt.field_C = (SceUInt32)0x9A000000;
	if (kuKernelAllocMemBlock("atomic", SCE_KERNEL_MEMBLOCK_TYPE_USER_RX, 0x1000, &opt) < 0)
		fatal_error("Error could not allocate atomic block.");
	kuKernelMemProtect((void *)0x9A000000, (SceSize)0x1000, KU_KERNEL_PROT_EXEC | KU_KERNEL_PROT_READ | KU_KERNEL_PROT_WRITE);

	hook_addr(0x9A000FA0, (uintptr_t)__kuser_memory_barrier);
	hook_addr(0x9A000FC0, (uintptr_t)__atomic_cmpxchg);

	// Replace every pointer to the Linux kuser helpers (0xFFFF0FA0 memory
	// barrier, 0xFFFF0FC0 cmpxchg) with our own versions. In libRRZ.so they
	// are NOT in the code: all 38 of them are function pointers stored in the
	// data segment (0x7a1ca8-0x7a1d3c), so we scan code and data of both
	// libraries.
	kuser_patch_module(&so_mod);
	kuser_patch_module(&gnustl_mod);
}

/* Write one ARM instruction into the game code. */
static void patch_arm(uintptr_t offset, uint32_t expected, uint32_t insn) {
	uint32_t *p = (uint32_t *)(so_mod.text_base + offset);
	if (*p != expected) {
		l_error("patch at libRRZ+0x%x skipped: found 0x%08x, expected 0x%08x",
		        offset, *p, expected);
		return;
	}
	kuKernelCpuUnrestrictedMemcpy(p, &insn, sizeof(insn));
}

#define ARM_NOP 0xE1A00000 // mov r0, r0

void so_patch(void) {
	kuser_patch();

	// Google Play Games: bite::CLeaderboardsGP::CLeaderboardsGP() calls
	// gpg::AndroidInitialization::JNI_OnLoad(vm), which tries to load the
	// Play Services Java classes and loops on "Type violation: not of type
	// java/lang/Class" until the stack overflows. Skip that call: the rest of
	// the game sees "gpg not initialized" and simply disables Google Play.
	patch_arm(0x5a2418, 0xFA01CECB /* blx gpg::AndroidInitialization::JNI_OnLoad */, ARM_NOP);
	// ...and leave the "gpg initialized" flag (this + 0xf3c) at 0, so that
	// CLeaderboardsGP::Init() stops at "<GP> gpg not initialized."
	patch_arm(0x5a241c, 0xE5C58F3C /* strb r8, [r5, #0xf3c] */, ARM_NOP);

	// Start-up sequence: Splash, Gendef, Locale, Particles, Resources,
	// WaitForSignIn, CloudCheck, INITGAME, ResolveSaveGame.
	// init::INIT_WaitForSignin::OnUpdate() only continues when Google Play
	// reports "logged in" or "login failed"; with Google Play disabled neither
	// ever happens and the game waits forever. Make it always continue.
	patch_arm(0x34aca8, 0x0A000003 /* beq (not logged in yet) */, ARM_NOP);

	// init::INIT_Cloud::OnUpdate() ("CloudCheck") waits for Google Play
	// before calling CGame::BeginCloudCheck(). Remove the wait ("popeq") so
	// that BeginCloudCheck always runs: it calls CGameSave::CheckCloudAndLocal()
	// -> CGameSave::LoadLocal(), which is what loads the save game
	// (ux0:data/reckless3/files/rr3<version>.bin). Skipping it (as before)
	// meant the save was written but never loaded again.
	patch_arm(0x34b028, 0x08BD8BF0 /* popeq {r4-r9, r11, pc} */, ARM_NOP);

	// Frame rate: gfx::ApplyGraphicsOptions() calls Platform()->ChangeUpdateRate()
	// with (60, 1) only when the graphics option "high_fps" is on, otherwise
	// with (30, 2). The Vita cannot hold 60 in races (~40-50 fps, uneven), so
	// the default stays at a steady 30. An empty file ux0:data/reckless3/fps60
	// switches to 60 updates per second, 1 step per frame.
	{
		SceIoStat st;
		if (sceIoGetstat(DATA_PATH "fps60", &st) >= 0) {
			l_info("so_patch: fps60 found, running at 60 fps");
			patch_arm(0x1f5708, 0xE3A0101E /* mov r1, #30 */, 0xE3A0103C /* mov r1, #60 */);
			patch_arm(0x1f570c, 0xE3A02002 /* mov r2, #2 */, 0xE3A02001 /* mov r2, #1 */);
		} else {
			l_info("so_patch: running at 30 fps (create %sfps60 for 60 fps)", DATA_PATH);
		}
	}

	// CGameSave::UseCloud(): no cloud on the Vita, use only the local save.
	patch_arm(0x33e940, 0xE92D4800 /* push {r11, lr} */, 0xE3A00000 /* mov r0, #0 */);
	patch_arm(0x33e944, 0xE28DB004 /* add r11, sp, #4 */, 0xE12FFF1E /* bx lr */);
	// Sample hook with symbol name
	// hook_addr((uintptr_t)so_symbol(&so_mod, "_ZN6glitch2os7Printer5printEPKcz"), (uintptr_t)&hookedFunction);
	// Or with offset
	// hook_addr((uintptr_t)so_mod.text_base + 0xdeadbabe, (uintptr_t)&hookedFunction);
	// If you use SO_CONTINUE, define a so_hook before the function and assign to it
	// function_hook = hook_addr(...);
}