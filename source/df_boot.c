/* df_boot.c -- plays the part of the APK's Java side, for Unity 6000.0.46f1.
 *
 * The order is the APK's own (UnityPlayerActivity, UnityPlayer and
 * UnityPlayerForActivityOrService in classes.dex):
 *
 *   UnityPlayer.loadNative    System.load(libmain.so)   -> libmain JNI_OnLoad
 *                             NativeLoader.load(nativeLibraryDir)
 *                               libmain: dlopen("<dir>/libunity.so") and call
 *                               its JNI_OnLoad, which RegisterNatives the
 *                               natives (captured by jni_core.c)
 *   UnityPlayer.initialize    initJni(context, contextType): 0, ActivityOrService
 *   surfaceChanged            nativeRecreateGfxState(0, surface)
 *                             nativeSendSurfaceChangedEvent()
 *   onResume                  nativeResume()
 *   onWindowFocusChanged      nativeFocusChanged(true)
 *   UnityMain thread          nativeRender() while it returns true
 *
 * Which thread matters as much. The first two lines run on the UI thread
 * (jni_proxy.c), since libunity's JNI_OnLoad takes that thread's ALooper and
 * posts work to it for the rest of the game. The others run on this thread, the
 * main one, which plays UnityMain.
 *
 * The natives that drive the frame are registered on
 * com/unity3d/player/UnityPlayerForActivityOrService, the ones common to both
 * player kinds (initJni, nativeInjectEvent) on com/unity3d/player/UnityPlayer.
 *
 * Applet lifecycle: on losing focus (HOME, sleep) the engine is paused and the
 * port's clock stops (bionic_time); on regaining focus that reverses. MIT.
 */
#include <string.h>
#include <switch.h>

#include "config.h"
#include "dcr_apkcache.h"
#include "dcr_boost.h"
#include "dcr_config.h"
#include "dcr_input.h"
#include "dcr_jni_unity.h"
#include "dcr_path.h"
#include "df.h"
#include "error.h"
#include "gl_layer.h"
#include "rt_applet.h"
#include "rt_window.h"
#include "so_util.h"
#include "util.h"
#include "watchdog.h"

extern so_module main_mod, unity_mod, mono_mod;
extern volatile int g_dcr_quit_requested;

void dcr_mono_report(void);
void dcr_watch_counters(void);
void dcr_jit_emu_frame_end(void);
void dcr_looper_run_main(int timeout_ms); /* android_ndk.c */

#define C_PLAYER "com/unity3d/player/UnityPlayer"
#define C_PLAYER_ACT "com/unity3d/player/UnityPlayerForActivityOrService"
#define C_ACTIVITY "com/unity3d/player/UnityPlayerActivity"
#define C_LOADER "com/unity3d/player/NativeLoader"
#define LIB_DIR "/data/app/" DCR_PKG_NAME "-1/lib/arm"
#define CONTEXT_ACTIVITY_OR_SERVICE 0

typedef jint (*fn_onload)(void *vm, void *reserved);
typedef jboolean (*fn_nl_load)(void *env, void *clazz, void *path);
typedef void (*fn_initjni)(void *env, void *thiz, void *ctx, jint type);
typedef void (*fn_recreate)(void *env, void *thiz, jint index, void *surface);
typedef void (*fn_v)(void *env, void *thiz);
typedef jboolean (*fn_z)(void *env, void *thiz);
typedef void (*fn_vz)(void *env, void *thiz, jboolean b);

static struct {
  fn_initjni initJni;
  fn_recreate recreateGfxState;
  fn_v surfaceChanged, resume;
  fn_z render, pause, done;
  fn_vz focusChanged;
} U;

static void *g_thiz, *g_ctx, *g_surface;
static volatile uint64_t g_frames_done;

/* For the watchdog (the runtime's watchdog.c): frames completed. */
uint64_t dcr_boot_frames(void) { return g_frames_done; }

static void *native(const char *cls, const char *name, int required) {
  void *p = jni_native(cls, name);
  if (!p && required)
    debugPrintf("[boot] MISSING required native %s\n", name);
  else if (p)
    debugPrintf("[boot]   %-30s libunity+0x%lx\n", name,
                (unsigned long)((uintptr_t)p - (uintptr_t)unity_mod.load_virtbase));
  return p;
}

/* ---------------------------------------------------------- applet focus
 * The runtime (rt_applet.c) takes the HOME menu and sleep messages, flushes
 * the log and holds the clocks; the player is paused and resumed here. Both
 * run from rt_applet_poll() in the frame loop, on this thread. */
void port_focus_lost(void) {
  if (U.focusChanged)
    U.focusChanged(g_jni_env, g_thiz, 0);
  if (U.pause)
    U.pause(g_jni_env, g_thiz);
}

void port_focus_gained(void) {
  if (U.resume)
    U.resume(g_jni_env, g_thiz);
  if (U.focusChanged)
    U.focusChanged(g_jni_env, g_thiz, 1);
}

/* ------------------------------------------------------------------ boot */
static int g_engine_rc;
static void *g_ctx_for_ui;

static int load_engine(void) {
  fn_onload main_onload = (fn_onload)so_try_find_addr_rx(&main_mod, "JNI_OnLoad");
  if (!main_onload) {
    debugPrintf("[boot] libmain has no JNI_OnLoad\n");
    return -1;
  }
  jint ver = main_onload(g_jni_vm, NULL);
  debugPrintf("[boot] libmain JNI_OnLoad -> 0x%lx\n", (unsigned long)ver);

  fn_nl_load nl_load = (fn_nl_load)jni_native(C_LOADER, "load");
  if (!nl_load) {
    debugPrintf("[boot] NativeLoader.load was not registered by libmain\n");
    return -1;
  }
  JObj *dir = jni_str(LIB_DIR);
  jboolean ok = nl_load(g_jni_env, jni_class(C_LOADER)->obj, dir);
  jni_release(dir);
  debugPrintf("[boot] NativeLoader.load(\"%s\") -> %d\n", LIB_DIR, ok);
  return ok ? 0 : -1;
}

static void load_engine_on_ui(void *arg) { g_engine_rc = load_engine(); }

static void init_jni_on_ui(void *arg) {
  U.initJni(g_jni_env, g_thiz, g_ctx_for_ui, CONTEXT_ACTIVITY_OR_SERVICE);
}

static int resolve_natives(void) {
  debugPrintf("[boot] the player's natives:\n");
  U.initJni = (fn_initjni)native(C_PLAYER, "initJni", 1);
  U.recreateGfxState = (fn_recreate)native(C_PLAYER_ACT, "nativeRecreateGfxState", 1);
  U.surfaceChanged = (fn_v)native(C_PLAYER_ACT, "nativeSendSurfaceChangedEvent", 0);
  U.render = (fn_z)native(C_PLAYER_ACT, "nativeRender", 1);
  U.resume = (fn_v)native(C_PLAYER_ACT, "nativeResume", 0);
  U.pause = (fn_z)native(C_PLAYER_ACT, "nativePause", 0);
  U.done = (fn_z)native(C_PLAYER_ACT, "nativeDone", 0);
  U.focusChanged = (fn_vz)native(C_PLAYER_ACT, "nativeFocusChanged", 0);
  return (U.initJni && U.recreateGfxState && U.render) ? 0 : -1;
}

/* The presented frames per second since the last report, into the log. */
static void report_frame(uint64_t frames, int alive) {
  static u64 last_tick;
  static unsigned long last_presented;
  u64 tick = armGetSystemTick();
  unsigned long presented = (unsigned long)dcr_gl_frames();
  double fps = last_tick ? (double)(presented - last_presented) * 1e9 / (double)armTicksToNs(tick - last_tick) : 0.0;
  last_tick = tick;
  last_presented = presented;
  debugPrintf("[boot] frame %llu (alive=%d, presented %lu, %.1f fps)\n", (unsigned long long)frames, alive, presented,
              fps);
  dcr_mono_report();
}

int dcr_boot_run(void) {
  jni_init();
  jni_looper_bind_engine(); /* this thread plays UnityMain: Handler() here posts to it */
  dcr_watchdog_start();     /* log flushing + hang reports from here on */
  dcr_watch_counters();     /* JIT, signal and GC counters in its reports (dcr_watch.c) */
  jni_looper_call_on_ui(load_engine_on_ui, NULL);
  if (g_engine_rc != 0 || resolve_natives() != 0)
    fatal_error("The engine did not start (see debug.log).\n\n"
                "Check that the .so files in the game's folder come from the same\n"
                "copy of Death Forest as game.apk.");

  df_input_init();
  df_cursor_init();
  df_ndk_start();
  g_thiz = jni_singleton(C_PLAYER_ACT);
  g_ctx = jni_singleton(C_ACTIVITY);
  g_surface = jni_singleton("android/view/Surface");

  debugPrintf("[boot] initJni\n");
  g_ctx_for_ui = g_ctx;
  jni_looper_call_on_ui(init_jni_on_ui, NULL);
  debugPrintf("[boot] initJni returned\n");

  debugPrintf("[boot] nativeRecreateGfxState(0, surface)\n");
  U.recreateGfxState(g_jni_env, g_thiz, 0, g_surface);
  if (U.surfaceChanged)
    U.surfaceChanged(g_jni_env, g_thiz);

  /* The focus messages (HOME, sleep) are the runtime's from boot on
   * (rt_applet.c); they reach the player from the frame loop. */
  if (U.resume)
    U.resume(g_jni_env, g_thiz);
  if (U.focusChanged)
    U.focusChanged(g_jni_env, g_thiz, 1);

  debugPrintf("[boot] entering the frame loop\n");
  uint64_t frames = 0;
  while (appletMainLoop() && !g_dcr_quit_requested) {
    rt_applet_poll();
    if (!rt_focused()) {
      svcSleepThread(50000000ll);
      continue;
    }
    df_game_frame(frames); /* the game's C#, once its assemblies are in (df_game.c) */
    df_input_frame();
    jni_looper_run_engine(); /* what the engine posted to its own looper */
    dcr_looper_run_main(0);  /* and to this thread's native one */
    dcr_boost_frame_begin();
    jboolean alive = U.render(g_jni_env, g_thiz);
    dcr_jit_emu_frame_end(); /* emulator only: JIT code patched this frame (jit_arena.c) */
    dcr_boost_frame_end(frames + 1);
    frames++;
    /* the start-up boost goes on through the logos (dcr_boost.c) */
    static int s_started;
    if (!s_started && (dcr_gl_frames() > 0 || frames >= 600)) {
      s_started = 1;
      dcr_boost_first_picture();
    }
    dcr_boost_launch_tick();
    g_frames_done = frames;
    if (frames % 60 == 0)
      log_console_update();
    if (frames <= 3 || frames % 600 == 0) {
      report_frame(frames, alive);
      if (frames % 600 == 0) {
        dcr_boost_report();
        if (frames == 600 || frames % 3600 == 0) /* the first call only takes a snapshot */
          dcr_boost_cpu_report();
        dcr_apkcache_report();
      }
    }
    /* From here the log goes to a RAM ring, written out every 300 frames (and
     * on HOME / exit / crash): a line flushed to the SD card per call, every
     * frame, costs real frame time. */
    if (frames == 3)
      log_set_quiet(1);
    else if (frames % 300 == 0)
      log_flush_ring();
    if (!alive && frames > 1) {
      debugPrintf("[boot] nativeRender reported the player finished\n");
      break;
    }
  }
  debugPrintf("[boot] leaving the frame loop after %llu frames\n", (unsigned long long)frames);
  log_set_quiet(0);
  log_flush_ring();
  rt_applet_stop();
  if (U.pause)
    U.pause(g_jni_env, g_thiz);
  if (U.done)
    U.done(g_jni_env, g_thiz);
  return 0;
}
