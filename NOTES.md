# deathforest_nx: notes

How the port works and what was learned. The player-facing page is
[README.md](README.md).

## The game

The Android (armeabi-v7a) build of Death Forest, `com.Copygame.TheDeathForest`:
Unity 6000.0.46f1, Mono backend, URP. The game's scripts are small: legacy
`Input`, IMGUI for the menus, and a `FixedJoystick` on a canvas in the level.

## Layout

| Part | What it is |
| --- | --- |
| `source/df_*` | The port's own: boot order, input, the hooks into the game's C#, the pointer, the libc and NDK the runtime lacks. |
| `source/` (the rest) | The Mono JIT, GC and Unity layers, from [dcr_sea_nx](https://github.com/aks796/dcr_sea_nx), adapted to Unity 6. |
| `runtime/` | [android32](https://github.com/aks796/android32), a git submodule. |
| `launcher/` | The 64-bit NRO that installs the 32-bit program for a sphaira forwarder. |
| `tools/` | The import table's inputs. Symbol names only. |

## How Unity 6 differs from the Unity 5.6 port it grew from

| Area | Unity 5.6 (dcr_sea_nx) | Unity 6 (this port) |
| --- | --- | --- |
| Mono | `libmono.so`, DT_NEEDED by libunity | `libmonobdwgc-2.0.so`, opened by libunity; `libmono-native.so`, `libMonoPosixHelper.so` and `lib_burst_generated.so` opened when asked for (`df_main.c`: constructors run at `dlopen`, as on Android) |
| Offsets | everything by guard-checked offset | none: this Mono exports `GC_*` and the JIT's functions (`mono_rt.c`) |
| Boehm's stop-the-world | signals 30 and 24, `stop_info.signal` | signals asked of `GC_get_suspend_signal()`; `GC_retry_signals` on, so the restart also acknowledges and marks `THREAD_RESTARTED` |
| Natives | all on `UnityPlayer` | the frame's on `UnityPlayerForActivityOrService`, `initJni(context, int)` on `UnityPlayer` (`df_boot.c`) |
| C# proxies | `ReflectionHelper` handle is an int | a long (`jni_proxy.c`) |
| Frame pacing | Choreographer patched out, vsync pumped | an Activity's player always takes the Java Choreographer, on a `HandlerThread`, and waits at start-up for its first message: `HandlerThread`, `Handler`, `Message` and `doFrame` are real (`jni_proxy.c`) |
| Sound | FMOD's Java device, driven natively | FMOD's OpenSL ES output on the runtime's `opensles.c`. Above API 26 Unity only asks for AAudio, so the port says 26, with the low-latency feature and a burst size |
| WWW | Java class | native |
| Threads | `JNI_OnLoad` and `initJni` on the frame-loop thread | on a real UI thread: libunity takes its `ALooper` in `JNI_OnLoad` and posts to it through pipes, and crashes on the first post without one |
| boot.config | read from the APK by the engine | through Java: `AssetManager.open` and `java.util.Scanner` (`jni_android.c`) |

## The controller

There is no gamepad path in the game's scripts, and it never needed one, so the
sticks go directly to what the touch controls feed (`df_game.c`):

- `Joystick.get_Horizontal` / `get_Vertical` return the left stick when it is
  pushed, the on-screen stick's own value otherwise. The player and the motorbike
  both read these.
- `MobileFPSController.Update` calls `ApplyLook` with the right stick, then
  `HandleLook` as before, so fingers still work.
- `playerControl.StartMoveForward` runs every Update of a level with the player at
  hand: the flashlight is switched there, and the battery held while it is off.

What the game does **not** have, for anyone planning controls: an interact button
(`OnTriggerEnter` picks items up and opens doors on contact) and a flashlight
switch (the light `playerControl.PL` stays on until the batteries are gone; the
switch here is the port's addition).

The menus are IMGUI, read through `Input.mousePosition` and
`GetMouseButtonDown`, which Unity makes from the first finger, so the pointer
(`df_input.c`, `df_cursor.c`) sends a real touch. It is drawn with scissored
clears, so the engine's GL state has nothing to recover from but the scissor, the
clear colour, the colour mask and the framebuffer binding, all put back.

## Status

| What | State |
| --- | --- |
| Build (GitHub Actions) | see the Actions tab |
| Boot on hardware | Unity, Mono, the game's assemblies and GLES 3.2 up; first picture not yet seen |
| JIT, GC | run on hardware: JIT self-tests pass, collections stop the world in about 1 ms |
| Sound (FMOD on OpenSL ES) | not yet run |
| Controller, pointer | not yet run |

Methods the engine calls and nothing answers are logged once (`[jni]` lines in
`debug.log`): that list is the to-do list after each run.

## When something goes wrong

Everything is in `sd:/switch/deathforest_nx/`: `debug.log`, `crash.log` (the port's
own exception handler) and Atmosphère's report in `sd:/atmosphere/crash_reports/`.
`[exc]` lines name the C# method behind the first managed exceptions. A hang gets
a `[watchdog]` report after 10 s.
