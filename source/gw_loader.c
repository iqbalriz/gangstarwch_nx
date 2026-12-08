/* gw_loader.c -- loading Gangstar: West Coast Hustle's one module,
 * libsanangeles.so.
 *
 * The APK's lib/armeabi holds the game as one library (Irrlicht with gameswf
 * menus: ARMv5TE, soft-float, OpenGL ES 1). Its imports (222: libc, libm and
 * gl*) are all served by the shims; it starts no thread.
 *
 * Its natives are exported by name (Java_com_gameloft_..._GameRenderer_
 * nativeInit and so on) and are looked up once into g_n. MIT. */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "gw.h"
#include "codespace.h"
#include "config.h"
#include "dcr_path.h"
#include "error.h"
#include "imports.h"
#include "so_util.h"
#include "util.h"

static so_module g_mod;
HxNatives g_n;

#define P "Java_com_gameloft_android_GAND_GloftGANG_"

static const struct {
  const char *sym;
  size_t off;
  int required;
} k_natives[] = {
#define NAT(s, f, req) {P s, offsetof(HxNatives, f), req}
    NAT("GameRenderer_nativeGetJNIEnv", RendererGetEnv, 1),
    NAT("GameRenderer_nativeInit", RendererInit, 1),
    NAT("GameRenderer_nativeResize", RendererResize, 0),
    NAT("GameRenderer_nativeRender", RendererRender, 1),
    NAT("GameRenderer_nativeDone", RendererDone, 0),
    NAT("GameGLSurfaceView_nativeOnTouch", Touch, 1),
    NAT("GameGLSurfaceView_nativePause", ViewPause, 0),
    NAT("GameGLSurfaceView_nativeResume", ViewResume, 0),
    NAT("Gangstar_nativeInit", GameInit, 1),
    NAT("Gangstar_nativeOnKeyDown", KeyDown, 0),
    NAT("Gangstar_nativeOnKeyUp", KeyUp, 0),
    NAT("Gangstar_nativeCanInterrupt", CanInterrupt, 0),
    NAT("Gangstar_nativeAccelerometer", Accelerometer, 0),
    NAT("GLMediaPlayer_nativeInit", MediaInit, 0),
    NAT("GLMediaPlayer_nativeGetTotalSounds", MediaTotalSounds, 0),
    NAT("GLMediaPlayer_nativeGetTotalSoundsOfSameInstance", MediaTotalSame, 0),
    NAT("GLMediaPlayer_nativeSetStopOnMusic", MediaSetStopOnMusic, 0),
#undef NAT
};

static int bind_natives(void) {
  int missing = 0;
  for (unsigned i = 0; i < sizeof k_natives / sizeof k_natives[0]; i++) {
    uintptr_t a = so_try_find_addr_rx(&g_mod, k_natives[i].sym);
    memcpy((uint8_t *)&g_n + k_natives[i].off, &a, sizeof a); /* a function pointer's slot */
    if (!a) {
      debugPrintf("[boot] %s native %s%s\n", k_natives[i].required ? "MISSING" : "no", k_natives[i].sym,
                  k_natives[i].required ? "" : " (optional)");
      missing += k_natives[i].required;
    }
  }
  return missing;
}

uintptr_t gw_engine_sym(const char *name) { return so_try_find_addr_rx(&g_mod, name); }

/* Write one word of the loaded library (a vtable slot): directly in a data
 * segment, through so_patch_code in code. 0 if addr is not the library's. */
int gw_engine_write_word(uint32_t *addr, uint32_t value) {
  const Elf32_Phdr *ph = so_segment_of(&g_mod, (uintptr_t)addr);
  if (!ph)
    return 0;
  if (ph->p_flags & PF_X)
    return so_patch_code(addr, &value, sizeof value) == 0;
  *addr = value;
  return 1;
}

int gw_load_engine(void) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dcr_game_root(), GW_LIB);
  int rc = so_load(&g_mod, path, NULL, PORT_SO_REGION_BYTES);
  if (rc < 0) {
    const char *why = rc == -1 ? "cannot open it, or it is not a 32-bit ARM ELF"
                    : rc == -2 ? "out of memory"
                    : rc == -3 ? "larger than PORT_SO_REGION_BYTES"
                    : rc == -4 ? "too many program headers" : "?";
    debugPrintf("[boot] so_load(%s) failed rc=%d: %s\n", path, rc, why);
    return -1;
  }
  so_relocate(&g_mod);
  gw_shims_install(); /* gw_shims.c: chdir */
  const int missing = so_resolve(&g_mod, dcr_imports, dcr_imports_count, 1);
  debugPrintf("[boot] %s %u KB  staged %p -> %p  (%d unresolved imports)\n", g_mod.base_name,
              (unsigned)(g_mod.load_size >> 10), g_mod.load_base, g_mod.load_virtbase, missing);
  so_fix_kuser_helpers(&g_mod);
  so_finalize(&g_mod);
  so_flush_caches(&g_mod);
  if (bind_natives()) {
    debugPrintf("[boot] %s is not the Gangstar: West Coast Hustle library this port knows\n", GW_LIB);
    return -2;
  }
  debugPrintf("[boot] engine: Gangstar WCH, mapped at %p\n", g_mod.load_virtbase);
  return 0;
}

/* Android runs a library's constructors inside System.loadLibrary. */
void gw_run_constructors(void) {
  so_execute_init_array(&g_mod);
  debugPrintf("[boot] %s constructors done\n", GW_LIB);
}
