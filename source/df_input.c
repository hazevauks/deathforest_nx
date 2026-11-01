/* df_input.c -- the touch screen and the controllers.
 *
 * Unity takes input as UnityPlayer.nativeInjectEvent(InputEvent) and reads the
 * event back through JNI getters (jni_android.c serves those from the DcrMotion
 * payload). Events are injected on the main thread just before nativeRender,
 * which is where the engine drains its input queue.
 *
 * TOUCH: every panel finger is a pointer, with Android's action protocol:
 * ACTION_DOWN for the first finger, ACTION_POINTER_DOWN/UP (index in bits 8-15)
 * for the others, ACTION_MOVE carrying all pointers, ACTION_UP for the last. The
 * panel is 1280x720; touches are scaled to the view, top-left origin, as on a
 * phone. So the game's touch controls work as they do on a phone.
 *
 * CONTROLLERS: the game has touch controls and no others, so what a controller
 * does depends on where the player is:
 *
 *   in a level (df_game.c)   left stick / D-pad   walk (the on-screen stick's value)
 *                            right stick          look (the camera's own method)
 *                            A, B, L, R           flashlight on / off
 *                            +                    pause
 *   anywhere else            sticks / D-pad       move the pointer (df_cursor.c)
 *                            A, X, Y, ZL, ZR      touch the screen under it
 *
 * The title screen reads Input.mousePosition and GetMouseButtonDown, which
 * Unity makes from the first finger, so a pointer and one finger are all its
 * menus need. X, Y, ZL and ZR do nothing in a level: there is nothing to press,
 * the game picks items up and opens doors when the player walks into them.
 *
 * ONE PLAYER: the first connected of player 1, the attached Joy-Cons, players
 * 2-8 plays; so a controller connecting as player 1 takes over from the attached
 * Joy-Cons, as on a Switch. MIT.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "dcr_config.h"
#include "dcr_input.h"
#include "dcr_jni_unity.h"
#include "dcr_time.h"
#include "df.h"
#include "rt_pad.h"
#include "rt_window.h"
#include "util.h"

#define AM_DOWN 0
#define AM_UP 1
#define AM_MOVE 2
#define AM_POINTER_DOWN 5
#define AM_POINTER_UP 6
#define SRC_TOUCH 0x1002

#define STICK_DEADZONE 0.15f
#define POINTER_FINGER 90       /* the pointer's own finger id */
#define POINTER_IDLE_HIDE 5.0f  /* seconds without use before the pointer hides */

/* jni_android.c lists the gamepad's axes, for InputDevice.getMotionRanges(). */
const int dcr_pad_axes[] = {0, 1, 11, 14, 15, 16, 17, 18, 22, 23};
const int dcr_pad_naxes = sizeof dcr_pad_axes / sizeof dcr_pad_axes[0];

typedef jboolean (*fn_inject)(void *env, void *thiz, void *event);
static fn_inject g_inject;
static void *g_thiz;
static PadState g_pads[RT_PAD_SLOTS];
static int g_ready;
static int g_view_w = 1280, g_view_h = 720;
static float g_view_sx = 1.0f, g_view_sy = 1.0f; /* panel -> view */

/* current pointers as the engine last saw them */
static DcrMotion g_cur;
static int64_t g_down_ms;
static u64 g_last_touch_ns;

/* the pointer over the menus */
static float g_px, g_py;
static float g_pointer_idle;
static int g_pointer_down;
static u64 g_last_frame_ns;
static u64 g_prev_buttons;

static int64_t now_ms(void) { return (int64_t)(dcr_monotonic_ns() / 1000000ull); }

float df_input_touch_idle(void) {
  if (!g_last_touch_ns)
    return 1e9f;
  return (float)(dcr_monotonic_ns() - g_last_touch_ns) / 1e9f;
}

void df_input_init(void) {
  rt_pad_setup(RT_PAD_MAX_PLAYERS, 1);
  for (int i = 0; i < RT_PAD_SLOTS; i++)
    rt_pad_slot(&g_pads[i], i);
  hidInitializeTouchScreen();
  g_inject = (fn_inject)jni_native("com/unity3d/player/UnityPlayer", "nativeInjectEvent");
  g_thiz = jni_singleton("com/unity3d/player/UnityPlayerForActivityOrService");
  g_ready = g_inject != NULL;
  dcr_window_size(&g_view_w, &g_view_h);
  g_view_sx = (float)g_view_w / 1280.0f;
  g_view_sy = (float)g_view_h / 720.0f;
  g_px = (float)g_view_w * 0.5f;
  g_py = (float)g_view_h * 0.5f;
  debugPrintf("[input] %s; view %dx%d\n", g_ready ? "ready (nativeInjectEvent)" : "nativeInjectEvent not registered",
              g_view_w, g_view_h);
}

static void free_payload(JObj *o) {
  free(o->p);
  o->p = NULL;
}

/* Hand one event to the engine. The engine may DeleteLocalRef its argument, so
 * it is retained across the call; it queues a copy of a MotionEvent
 * (MotionEvent.obtain), whose local ref a JVM would drop when the native call
 * returns: jni_release_obtained() does. */
static void inject(const char *cls, void *payload) {
  JObj *ev = jni_new(cls);
  ev->p = payload;
  ev->finalize = free_payload;
  jni_retain(ev);
  g_inject(g_jni_env, g_thiz, ev);
  jni_release_obtained();
  jni_release(ev);
  jni_release(ev);
}

/* ---------------------------------------------------------------- touch */
static void send_motion(int action) {
  DcrMotion *m = malloc(sizeof *m);
  if (!m)
    return;
  *m = g_cur;
  m->action = action;
  m->down_time_ms = g_down_ms;
  m->event_time_ms = now_ms();
  m->source = SRC_TOUCH;
  static int logged;
  if (logged < 6 && ((action & 0xff) == AM_DOWN || (action & 0xff) == AM_UP)) {
    logged++;
    debugPrintf("[input] touch %s at (%.0f, %.0f)\n", (action & 0xff) == AM_DOWN ? "down" : "up", (double)m->x[0],
                (double)m->y[0]);
  }
  inject("android/view/MotionEvent", m);
}

static int find_ptr(int id) {
  for (int i = 0; i < g_cur.count; i++)
    if (g_cur.id[i] == id)
      return i;
  return -1;
}

static void ptr_down(int id, float x, float y) {
  if (g_cur.count >= DCR_MAX_POINTERS)
    return;
  int i = g_cur.count++;
  g_cur.id[i] = id;
  g_cur.x[i] = x;
  g_cur.y[i] = y;
  if (g_cur.count == 1) {
    g_down_ms = now_ms();
    send_motion(AM_DOWN);
  } else {
    send_motion(AM_POINTER_DOWN | (i << 8));
  }
}

static void ptr_up(int id) {
  int i = find_ptr(id);
  if (i < 0)
    return;
  send_motion(g_cur.count == 1 ? AM_UP : (AM_POINTER_UP | (i << 8)));
  for (int k = i; k < g_cur.count - 1; k++) {
    g_cur.id[k] = g_cur.id[k + 1];
    g_cur.x[k] = g_cur.x[k + 1];
    g_cur.y[k] = g_cur.y[k + 1];
  }
  g_cur.count--;
}

static void touch_frame(void) {
  HidTouchScreenState ts = {0};
  hidGetTouchScreenStates(&ts, 1);
  int seen[DCR_MAX_POINTERS] = {0};
  int moved = 0;
  if (ts.count)
    g_last_touch_ns = dcr_monotonic_ns();
  for (int k = 0; k < ts.count && k < 8; k++) {
    int id = (int)ts.touches[k].finger_id;
    /* panel space (1280x720) -> view space (the rendering size) */
    float x = (float)ts.touches[k].x * g_view_sx, y = (float)ts.touches[k].y * g_view_sy;
    int i = find_ptr(id);
    if (i < 0) {
      ptr_down(id, x, y);
      i = find_ptr(id);
    } else if (g_cur.x[i] != x || g_cur.y[i] != y) {
      g_cur.x[i] = x;
      g_cur.y[i] = y;
      moved = 1;
    }
    if (i >= 0)
      seen[i] = 1;
  }
  if (moved)
    send_motion(AM_MOVE);
  for (int i = g_cur.count - 1; i >= 0; i--)
    if (!seen[i] && g_cur.id[i] != POINTER_FINGER)
      ptr_up(g_cur.id[i]);
}

/* -------------------------------------------------------------- the pad */
/* player 1, the attached Joy-Cons, then players 2-8 */
static PadState *active_pad(void) {
  static const int order[RT_PAD_SLOTS] = {0, RT_PAD_HANDHELD, 1, 2, 3, 4, 5, 6, 7};
  for (int i = 0; i < RT_PAD_SLOTS; i++)
    padUpdate(&g_pads[i]);
  for (int i = 0; i < RT_PAD_SLOTS; i++)
    if (padIsConnected(&g_pads[order[i]]))
      return &g_pads[order[i]];
  return NULL;
}

static float deadzone(float v) {
  float a = fabsf(v);
  if (a < STICK_DEADZONE)
    return 0.0f;
  a = (a - STICK_DEADZONE) / (1.0f - STICK_DEADZONE);
  if (a > 1.0f)
    a = 1.0f;
  return v < 0.0f ? -a : a;
}

static void level_frame(u64 held, u64 pressed, const float *sticks) {
  float mx = deadzone(sticks[0]), my = deadzone(sticks[1]);
  if (held & HidNpadButton_Left)
    mx = -1.0f;
  if (held & HidNpadButton_Right)
    mx = 1.0f;
  if (held & HidNpadButton_Up)
    my = 1.0f;
  if (held & HidNpadButton_Down)
    my = -1.0f;
  df_game_set_move(mx, my);
  df_game_set_look(deadzone(sticks[2]), deadzone(sticks[3]));
  if (pressed & (HidNpadButton_A | HidNpadButton_B | HidNpadButton_L | HidNpadButton_R))
    df_game_toggle_flashlight();
  if (pressed & HidNpadButton_Plus)
    df_game_toggle_pause();
}

static void menu_frame(u64 held, const float *sticks, float dt) {
  float dx = deadzone(sticks[0]), dy = deadzone(sticks[1]);
  if (dx == 0.0f && dy == 0.0f) {
    dx = deadzone(sticks[2]);
    dy = deadzone(sticks[3]);
  }
  if (held & HidNpadButton_Left)
    dx = -1.0f;
  if (held & HidNpadButton_Right)
    dx = 1.0f;
  if (held & HidNpadButton_Up)
    dy = 1.0f;
  if (held & HidNpadButton_Down)
    dy = -1.0f;
  const float speed = dcr_config()->cursor_speed * (float)g_view_h;
  g_px += dx * fabsf(dx) * speed * dt;
  g_py -= dy * fabsf(dy) * speed * dt;
  if (g_px < 0.0f)
    g_px = 0.0f;
  if (g_py < 0.0f)
    g_py = 0.0f;
  if (g_px > (float)(g_view_w - 1))
    g_px = (float)(g_view_w - 1);
  if (g_py > (float)(g_view_h - 1))
    g_py = (float)(g_view_h - 1);

  const u64 touch_buttons = HidNpadButton_A | HidNpadButton_X | HidNpadButton_Y | HidNpadButton_ZL | HidNpadButton_ZR;
  const int want_down = (held & touch_buttons) != 0;
  if (dx != 0.0f || dy != 0.0f || want_down)
    g_pointer_idle = 0.0f;
  else
    g_pointer_idle += dt;
  if (want_down && !g_pointer_down) {
    ptr_down(POINTER_FINGER, g_px, g_py);
    g_pointer_down = 1;
  } else if (!want_down && g_pointer_down) {
    ptr_up(POINTER_FINGER);
    g_pointer_down = 0;
  } else if (g_pointer_down && (dx != 0.0f || dy != 0.0f)) {
    int i = find_ptr(POINTER_FINGER);
    if (i >= 0) {
      g_cur.x[i] = g_px;
      g_cur.y[i] = g_py;
      send_motion(AM_MOVE);
    }
  }
  df_cursor_set(g_pointer_idle < POINTER_IDLE_HIDE, (int)g_px, (int)g_py);
}

void df_input_frame(void) {
  if (!g_ready)
    return;
  const u64 now = dcr_monotonic_ns();
  float dt = g_last_frame_ns ? (float)(now - g_last_frame_ns) / 1e9f : 0.0f;
  if (dt > 0.1f)
    dt = 0.1f;
  g_last_frame_ns = now;

  touch_frame();
  PadState *pad = active_pad();
  float sticks[4] = {0, 0, 0, 0};
  u64 held = pad ? rt_pad_read(pad, sticks) : 0;
  u64 pressed = held & ~g_prev_buttons;
  g_prev_buttons = held;

  if (df_game_in_level()) {
    /* a press on the way in does not stay down */
    if (g_pointer_down) {
      ptr_up(POINTER_FINGER);
      g_pointer_down = 0;
    }
    df_cursor_set(0, (int)g_px, (int)g_py);
    level_frame(held, pressed, sticks);
    g_pointer_idle = 0.0f;
  } else {
    df_game_set_move(0.0f, 0.0f);
    df_game_set_look(0.0f, 0.0f);
    menu_frame(held, sticks, dt);
  }
}
