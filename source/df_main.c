/* df_main.c -- Death Forest's part of the boot (the runtime's main.c runs the
 * rest: runtime/source/main.c).
 *
 * port_load() goes from the APK to the game's first code: setup, the modules
 * loaded and bound, the hooks. port_run() runs the constructors in Android's
 * order and then the player. The order here matters; each step says why it is
 * where it is. MIT.
 */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "config.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "error.h"
#include "imports.h"
#include "jit_arena.h"
#include "rt_boot.h"
#include "so_util.h"
#include "util.h"

int dcr_mono_install(void);
int dcr_boot_run(void);
void dcr_mono_hook_exceptions(void);

so_module main_mod, unity_mod, mono_mod;
static so_module native_mod, posix_mod, burst_mod;

static const struct {
  so_module *mod;
  const char *name;
} k_mods[] = {
    {&main_mod, "libmain.so"},
    {&unity_mod, "libunity.so"},
    {&mono_mod, "libmonobdwgc-2.0.so"},
    {&native_mod, "libmono-native.so"},
    {&posix_mod, "libMonoPosixHelper.so"},
    {&burst_mod, "lib_burst_generated.so"},
};
#define N_MODS (sizeof k_mods / sizeof k_mods[0])

const char *port_apk_help(void) {
  return "Copy the APK of your own Death Forest (armeabi-v7a) into that folder,\n"
         "under any name: the game reads its data from it, and the libraries are\n"
         "unpacked from it on the first launch.";
}

/* The paths worth a log line: the game's reads inside the APK. */
int dcr_path_traced(const char *p) {
  if (!p || strstr(p, "/assets/bin/Data/"))
    return 0;
  return strstr(p, "jar:") || strstr(p, ".apk/") || strstr(p, ".apk!") || strstr(p, "StreamingAssets");
}

/* jit_arena.c's debug aid (the emulator's flush log): off. */
int dcr_jitlog_on(void) { return 0; }

/* ----------------------------------------------------------------- modules */
static int load_module(so_module *mod, const char *name) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dcr_game_root(), name);
  int rc = so_load(mod, path, NULL, PORT_SO_REGION_BYTES);
  if (rc < 0) {
    const char *why = rc == -1 ? "cannot open it, or it is not a 32-bit ARM ELF"
                    : rc == -2 ? "out of memory"
                    : rc == -3 ? "larger than PORT_SO_REGION_BYTES"
                    : rc == -4 ? "too many program headers" : "?";
    debugPrintf("[boot] so_load(%s) failed rc=%d: %s\n", path, rc, why);
    return -1;
  }
  so_relocate(mod);
  return 0;
}

/* Imports are bound once every module is loaded: libmono-native imports
 * Mono's exports directly. */
static void resolve_module(so_module *mod, const char *name) {
  int missing = so_resolve(mod, dcr_imports, dcr_imports_count, 1);
  debugPrintf("[boot] %-24s %6u KB  staged %p -> code %p  (%d unresolved imports)\n", name,
              (unsigned)(mod->load_size >> 10), mod->load_base, mod->load_virtbase, missing);
}

int port_load(const char *apk) {
  dcr_setup_from_apk(apk);
  for (unsigned i = 0; i < N_MODS; i++)
    if (load_module(k_mods[i].mod, k_mods[i].name) < 0)
      fatal_error("Could not load %s from %s.\n\n"
                  "The libraries are unpacked from the APK (lib/armeabi-v7a/) on launch: delete\n"
                  "the .so files and .setup there to unpack them again.",
                  k_mods[i].name, dcr_game_root());
  for (unsigned i = 0; i < N_MODS; i++)
    resolve_module(k_mods[i].mod, k_mods[i].name);
  for (unsigned i = 0; i < N_MODS; i++)
    so_finalize(k_mods[i].mod);
  for (unsigned i = 0; i < N_MODS; i++)
    so_flush_caches(k_mods[i].mod);
  debugPrintf("[boot] modules mapped RX/RW\n");

  /* Android runs a library's constructors when it is loaded: libmain first
   * (System.load), libunity and libmono in the dlopen that asks for them, and
   * libmono-native (whose constructor needs a running Mono) only when a P/Invoke
   * opens it. The runtime's dlopen does that (bionic_dl.c). */
  for (unsigned i = 1; i < N_MODS; i++)
    k_mods[i].mod->init_on_dlopen = 1;

  /* Before any engine code runs. */
  dcr_mono_install();
  if (jit_arena_init() != 0)
    fatal_error("Could not reserve executable memory for Mono's JIT.");
  dcr_mono_hook_exceptions(); /* names the scripts behind "NullReferenceException" lines */
  return 0;
}

void port_run(void) {
  so_execute_init_array(&main_mod);
  debugPrintf("[boot] libmain's constructors done\n");
  dcr_boot_run();
}
