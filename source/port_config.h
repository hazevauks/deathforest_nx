/* port_config.h -- Death Forest's settings for the android32 runtime.
 *
 * Macros only: the runtime's C files, its assembly and the launcher all read
 * this (runtime/source/rt_settings.h). What each setting does is next to its
 * default in the runtime; runtime/docs/ lists them all. MIT.
 */
#ifndef PORT_CONFIG_H
#define PORT_CONFIG_H

/* ------------------------------------------------------------------ the game */
#define PORT_TITLE    "Death Forest"
#define PORT_NAME     "deathforest_nx"
#define PORT_PACKAGE  "com.Copygame.TheDeathForest"
#define PORT_BANNER   "deathforest_nx: Death Forest (Unity 6000.0.46f1 / Mono, armeabi-v7a)"
/* The six modules are about 28 MB mapped end to end; each is staged on its own
 * and must fit this. Under-reserving shows up as so_load() -3. */
#define PORT_SO_REGION_BYTES (64u * 1024 * 1024)

/* The APK, by what is in it (any file name): it becomes game.apk. */
#define PORT_APK_DESC "Death Forest (com.Copygame.TheDeathForest, armeabi-v7a)"
#define PORT_APK_ROLES                                       \
  {.what = "the game", .name = "game.apk",                   \
   .need = (const char *const[]){"lib/armeabi-v7a/libunity.so", NULL}, \
   .package = "com.Copygame.TheDeathForest", .flags = RT_APK_ADOPT}
#define PORT_LAUNCHER_START_NOTE "(the first start unpacks the game's libraries from the APK)"

/* ------------------------------------------------------------------ libc */
#define RT_PROC_COMM "com.Copygame.Th"
/* explicit-null-checks is load-bearing: Mono without SIGSEGV. MONO_CPU_ARCH:
 * the JIT would otherwise ask for a CPU description this platform has not got. */
#define RT_EXTRA_ENV "MONO_DEBUG=explicit-null-checks", "MONO_CPU_ARCH=armv7 thumb2"
#define RT_ZLIB_HOLDBACK 0

/* ------------------------------------------------------------------ sound */
/* FMOD inside libunity plays through its Java device at API 26 (df_audio.c). If
 * Unity ever asks for OpenSL ES instead, the runtime's is there. */
#define RT_OPENSLES 1

/* ------------------------------------------------------------------ JNI, NDK */
#define RT_JNI_UNHANDLED_INSTANCE_SINGLETON   1 /* Unity's C# plugins */
#define RT_JNI_UNHANDLED_BUILDER_RETURNS_SELF 1
/* The main thread plays UnityMain, which Java gives a looper (Looper.prepare). */
#define RT_LOOPER_MAIN_IMPLICIT               1

/* ------------------------------------------------------------------ frames */
#define RT_GL_SWAP_ENDS_FRAME 0 /* the frame is nativeRender (df_boot.c) */
#define RT_BOOST_LAUNCH_AFTER_PICTURE_MS 25000
#define RT_MAIN_THREAD_NAME   "UnityMain"

/* ------------------------------------------------------------------ input */
#define RT_PAD_MAX_PLAYERS 8

/* ------------------------------------------------------------------ watchdog */
#define RT_WATCHDOG_PRIO 0x1C
#define RT_WATCHDOG_CORE 2
#define RT_WATCHDOG_BOOT 1

/* ------------------------------------------------------------------ files */
#define RT_PATH_CWD_RELATIVE   0
#define RT_DIRCACHE            0 /* Mono probes and writes under data/ */
#define RT_MANIFEST_LOG_PREFIX "unity"
#define RT_EMU_FIXUPS          0

#endif
