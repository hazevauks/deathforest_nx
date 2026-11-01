/* df_game.c -- the controller, on the game's own C#, through Mono.
 *
 * The game (Assembly-CSharp) is a phone game with touch controls and nothing
 * else: playerControl.StartMoveForward copies an on-screen FixedJoystick's value
 * into the walking input each Update, motorBike steers from the same stick, and
 * MobileFPSController.HandleLook turns the camera from fingers on the right half
 * of the screen through its ApplyLook(x, y). So instead of pretending to be a
 * finger, the sticks go straight to those three places.
 *
 * HOOKS. A method is compiled (mono_compile_method: the JIT's code, in the JIT
 * arena) and its first two instructions become
 *     ldr pc, [pc, #-4] ; .word <replacement>
 * so every caller reaches the C function, which has the method's signature (an
 * instance method's `this` as its first parameter). Float returns come back in
 * r0: armeabi-v7a is softfp, for the JIT as for this program. Each hook goes in
 * between two frames, on the engine's main thread.
 *
 *   Joystick.get_Horizontal / get_Vertical
 *       the stick when it is pushed, else the touch stick's own value. The base
 *       class's fields, so the Fixed/Floating/Dynamic kinds alike.
 *   playerControl.StartMoveForward
 *       what it did, plus: this is the one place called every Update of a level
 *       with the player at hand, so the flashlight is switched here.
 *   MobileFPSController.Update
 *       ApplyLook from the right stick, then HandleLook as before (the fingers).
 *
 * THE FLASHLIGHT. The game has no switch for it: the light (playerControl.PL, a
 * Light) is on from the start, power runs down by one a second with it, and when
 * the batteries are gone the game turns it off and the level ends. The port adds
 * the switch the buttons ask for: PL active or not, and, unless config.ini says
 * otherwise, no running down while it is off (the seconds counter held at 0).
 *
 * PAUSE is the game's own static playerControl.pause, which only a keyboard's P
 * could reach. MIT.
 */
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <switch.h>

#include "dcr_config.h"
#include "dcr_time.h"
#include "df.h"
#include "jit_arena.h"
#include "so_util.h"
#include "util.h"

extern so_module mono_mod;

static struct {
  void *(*root_domain)(void);
  void (*assembly_foreach)(void (*cb)(void *assembly, void *user), void *user);
  void *(*get_image)(void *assembly);
  const char *(*image_name)(void *image);
  void *(*class_from_name)(void *image, const char *ns, const char *name);
  void *(*method_from_name)(void *klass, const char *name, int nargs);
  void *(*field_from_name)(void *klass, const char *name);
  uint32_t (*field_offset)(void *field);
  void *(*vtable)(void *domain, void *klass);
  void (*static_set)(void *vtable, void *field, void *value);
  void (*static_get)(void *vtable, void *field, void *value);
  void *(*invoke)(void *method, void *obj, void **params, void **exc);
  void *(*compile)(void *method);
  void *(*object_class)(void *obj);
  void *(*class_parent)(void *klass);
} M;

static int g_api_ok;
static void *g_game_image;
static int g_hooked;

static volatile uint64_t g_frame;
static volatile uint64_t g_level_frame; /* the frame a level's script last ran in */
static volatile float g_move_x, g_move_y, g_look_x, g_look_y;
static volatile int g_toggle_light, g_toggle_pause;

/* the fields and methods the hooks use */
static uint32_t off_joy_input, off_pc_joystick, off_pc_vertical, off_pc_horizontal, off_pc_time, off_pc_PL, off_pc_death;
static void *g_pause_field, *g_pause_vtable;
static void *m_apply_look, *m_handle_look;
/* found on the first objects seen */
static void *m_set_active, *m_get_game_object;

static int g_light_on = 1;
static void *g_light_player; /* the player whose flashlight g_light_on is */
static void *g_hidden_joystick;

int df_game_in_level(void) { return g_hooked && g_frame - g_level_frame < 8; }
void df_game_set_move(float x, float y) { g_move_x = x, g_move_y = y; }
void df_game_set_look(float x, float y) { g_look_x = x, g_look_y = y; }
void df_game_toggle_flashlight(void) { g_toggle_light = 1; }
void df_game_toggle_pause(void) { g_toggle_pause = 1; }

/* -------------------------------------------------------------- calling C# */
static void *invoke(void *method, void *obj, void **args) {
  void *exc = NULL;
  void *r = M.invoke(method, obj, args, &exc);
  if (exc) {
    static int logged;
    if (logged++ < 8)
      debugPrintf("[game] a managed exception from a method the port called (%p)\n", method);
    return NULL;
  }
  return r;
}

/* Mono's lookup by name stays in the class it is given: up the hierarchy by hand
 * (Component.get_gameObject, asked of a FixedJoystick). */
static void *method_on(void *obj, const char *name, int nargs) {
  for (void *k = M.object_class(obj); k; k = M.class_parent(k)) {
    void *m = M.method_from_name(k, name, nargs);
    if (m)
      return m;
  }
  return NULL;
}

static void set_active(void *gameobject, int on) {
  if (!gameobject)
    return;
  if (!m_set_active && !(m_set_active = method_on(gameobject, "SetActive", 1))) {
    debugPrintf("[game] GameObject.SetActive not found\n");
    return;
  }
  uint8_t v = on ? 1 : 0;
  void *args[1] = {&v};
  invoke(m_set_active, gameobject, args);
}

/* ------------------------------------------------------------------- hooks */
static float joy_value(void *self, float stick, int axis) {
  g_level_frame = g_frame;
  if (fabsf(stick) > 0.001f)
    return stick;
  return ((const float *)((const char *)self + off_joy_input))[axis];
}

static float h_joy_horizontal(void *self) { return joy_value(self, g_move_x, 0); }
static float h_joy_vertical(void *self) { return joy_value(self, g_move_y, 1); }

/* The on-screen stick stays out of sight until the touch screen is used. */
static void show_or_hide_touch_stick(void *joystick) {
  if (!dcr_config()->hide_touch_stick || !joystick)
    return;
  const int hide = df_input_touch_idle() > 15.0f;
  if (hide == (g_hidden_joystick == joystick))
    return;
  if (!m_get_game_object && !(m_get_game_object = method_on(joystick, "get_gameObject", 0)))
    return;
  void *go = invoke(m_get_game_object, joystick, NULL);
  set_active(go, !hide);
  g_hidden_joystick = hide ? joystick : NULL;
}

static void h_start_move_forward(void *self) {
  char *pc = self;
  void *joystick = *(void **)(pc + off_pc_joystick);
  g_level_frame = g_frame;
  *(float *)(pc + off_pc_vertical) = joystick ? h_joy_vertical(joystick) : g_move_y;
  *(float *)(pc + off_pc_horizontal) = joystick ? h_joy_horizontal(joystick) : g_move_x;
  show_or_hide_touch_stick(joystick);

  if (g_light_player != self) { /* a new level: the light is on */
    g_light_player = self;
    g_light_on = 1;
  }
  const int dead = *(uint8_t *)(pc + off_pc_death) != 0;
  if (g_toggle_light) {
    g_toggle_light = 0;
    if (!dead) {
      g_light_on = !g_light_on;
      set_active(*(void **)(pc + off_pc_PL), g_light_on);
      debugPrintf("[game] flashlight %s\n", g_light_on ? "on" : "off");
    }
  }
  /* playerControl.Update adds this frame's time to it next, and takes one
   * power off at a whole second. */
  if (!g_light_on && !dead && dcr_config()->flashlight_saves_battery)
    *(float *)(pc + off_pc_time) = 0.0f;
}

static void h_fps_update(void *self) {
  static u64 last_ns;
  const u64 now = dcr_monotonic_ns();
  float dt = last_ns ? (float)(now - last_ns) / 1e9f : 0.0f;
  last_ns = now;
  if (dt > 0.1f)
    dt = 0.1f;
  g_level_frame = g_frame;
  uint8_t paused = 0;
  if (g_pause_field)
    M.static_get(g_pause_vtable, g_pause_field, &paused);
  float sx = g_look_x, sy = g_look_y;
  if (!paused && (sx != 0.0f || sy != 0.0f)) {
    const DcrConfig *c = dcr_config();
    /* a gentle curve: fine aim near the centre, full speed at the rim */
    float x = sx * fabsf(sx) * c->look_speed * dt, y = sy * fabsf(sy) * c->look_speed * dt;
    if (c->invert_look_y)
      y = -y;
    void *args[2] = {&x, &y};
    invoke(m_apply_look, self, args);
  }
  invoke(m_handle_look, self, NULL);
}

/* ------------------------------------------------------------- putting them in */
static int hook(void *klass, const char *name, int nargs, void *replacement) {
  void *m = klass ? M.method_from_name(klass, name, nargs) : NULL;
  if (!m) {
    debugPrintf("[game] %s (%d arguments) not found: no hook\n", name, nargs);
    return 0;
  }
  uint32_t *code = M.compile(m);
  if (!code || !jit_contains(code)) {
    debugPrintf("[game] %s: compiled to %p, not in the JIT arena: no hook\n", name, (void *)code);
    return 0;
  }
  uint32_t *w = jit_rw(code);
  w[0] = 0xE51FF004u; /* ldr pc, [pc, #-4] */
  w[1] = (uint32_t)(uintptr_t)replacement;
  jit_flush(code, 8);
  debugPrintf("[game] hooked %s at %p\n", name, (void *)code);
  return 1;
}

static uint32_t field_off(void *klass, const char *name, int *ok) {
  void *f = klass ? M.field_from_name(klass, name) : NULL;
  if (!f) {
    debugPrintf("[game] field %s not found\n", name);
    *ok = 0;
    return 0;
  }
  return M.field_offset(f);
}

static void install_hooks(void) {
  void *joystick = M.class_from_name(g_game_image, "", "Joystick");
  void *player = M.class_from_name(g_game_image, "", "playerControl");
  void *fps = M.class_from_name(g_game_image, "", "MobileFPSController");
  int ok = 1;
  off_joy_input = field_off(joystick, "input", &ok);
  off_pc_joystick = field_off(player, "joystick", &ok);
  off_pc_vertical = field_off(player, "mobileVertical", &ok);
  off_pc_horizontal = field_off(player, "mobileHorizontal", &ok);
  off_pc_time = field_off(player, "time", &ok);
  off_pc_PL = field_off(player, "PL", &ok);
  off_pc_death = field_off(player, "death", &ok);
  m_apply_look = fps ? M.method_from_name(fps, "ApplyLook", 2) : NULL;
  m_handle_look = fps ? M.method_from_name(fps, "HandleLook", 0) : NULL;
  if (!ok || !m_apply_look || !m_handle_look) {
    debugPrintf("[game] this is not the game the port knows: the controller's in-level part is off\n");
    return;
  }
  g_pause_field = M.field_from_name(player, "pause");
  g_pause_vtable = g_pause_field ? M.vtable(M.root_domain(), player) : NULL;
  if (!g_pause_vtable)
    g_pause_field = NULL;

  /* HandleLook and ApplyLook go through mono_runtime_invoke, which needs no
   * compiled address here. Each hook replaces the method's whole body. */
  hook(joystick, "get_Horizontal", 0, (void *)h_joy_horizontal);
  hook(joystick, "get_Vertical", 0, (void *)h_joy_vertical);
  hook(player, "StartMoveForward", 0, (void *)h_start_move_forward);
  hook(fps, "Update", 0, (void *)h_fps_update);
  g_hooked = 1;
}

static void find_image(void *assembly, void *user) {
  void *image = M.get_image(assembly);
  const char *name = image ? M.image_name(image) : NULL;
  if (name && !strcmp(name, "Assembly-CSharp"))
    g_game_image = image;
}

static void resolve_api(void) {
#define API(field, sym) *(void **)&M.field = (void *)so_try_find_addr_rx(&mono_mod, sym), g_api_ok &= M.field != NULL
  g_api_ok = 1;
  API(root_domain, "mono_get_root_domain");
  API(assembly_foreach, "mono_assembly_foreach");
  API(get_image, "mono_assembly_get_image");
  API(image_name, "mono_image_get_name");
  API(class_from_name, "mono_class_from_name");
  API(method_from_name, "mono_class_get_method_from_name");
  API(field_from_name, "mono_class_get_field_from_name");
  API(field_offset, "mono_field_get_offset");
  API(vtable, "mono_class_vtable");
  API(static_set, "mono_field_static_set_value");
  API(static_get, "mono_field_static_get_value");
  API(invoke, "mono_runtime_invoke");
  API(compile, "mono_compile_method");
  API(object_class, "mono_object_get_class");
  API(class_parent, "mono_class_get_parent");
#undef API
  if (!g_api_ok)
    debugPrintf("[game] Mono's API is not all there: no controller in levels\n");
}

void df_game_frame(uint64_t frame) {
  g_frame = frame;
  static int tried_api;
  if (!tried_api) {
    tried_api = 1;
    resolve_api();
  }
  if (!g_api_ok)
    return;
  if (!g_game_image) {
    if (M.root_domain() && frame % 8 == 0)
      M.assembly_foreach(find_image, NULL);
    if (!g_game_image)
      return;
    debugPrintf("[game] Assembly-CSharp is in (frame %llu)\n", (unsigned long long)frame);
    install_hooks();
  }
  if (g_toggle_pause) {
    g_toggle_pause = 0;
    if (g_pause_field) {
      uint8_t paused = 0;
      M.static_get(g_pause_vtable, g_pause_field, &paused);
      paused = !paused;
      M.static_set(g_pause_vtable, g_pause_field, &paused);
      debugPrintf("[game] %s\n", paused ? "paused" : "resumed");
    }
  }
}
