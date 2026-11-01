/* df_cursor.c -- the pointer over the menus.
 *
 * The game's menus are made for a finger and have no selection to move with a
 * D-pad, so a controller gets a pointer: a stick moves it, a button touches the
 * screen under it (df_input.c).
 *
 * It is drawn right before the frame is presented, with nothing but scissored
 * clears of the default framebuffer: no shader, no texture, no vertex state the
 * engine would have to get back. A cross with a dark rim shows on any
 * background. What it does change (the scissor, the clear colour, the colour
 * mask, the framebuffer binding) is put back. MIT.
 */
#include <GLES2/gl2.h>
#include <stdint.h>

#include "df.h"
#include "gl_layer.h"
#include "rt_window.h"
#include "util.h"

/* GLES 3, not in gl2.h; Unity 6 asks for nothing less. */
#define GL_DRAW_FRAMEBUFFER_ 0x8CA9
#define GL_DRAW_FRAMEBUFFER_BINDING_ 0x8CA6

static volatile int g_show, g_x, g_y;
static int g_ready; /* 0 not tried, 1 fine, -1 not there */
static int g_view_h = 720;

static void (*gl_get_integerv)(GLenum, GLint *);
static void (*gl_get_booleanv)(GLenum, GLboolean *);
static void (*gl_get_floatv)(GLenum, GLfloat *);
static GLboolean (*gl_is_enabled)(GLenum);
static void (*gl_enable)(GLenum);
static void (*gl_disable)(GLenum);
static void (*gl_scissor)(GLint, GLint, GLsizei, GLsizei);
static void (*gl_clear_color)(GLfloat, GLfloat, GLfloat, GLfloat);
static void (*gl_clear)(GLbitfield);
static void (*gl_color_mask)(GLboolean, GLboolean, GLboolean, GLboolean);
static void (*gl_bind_framebuffer)(GLenum, GLuint);

static int ready(void) {
  if (g_ready)
    return g_ready == 1;
#define GET(var, name) *(void **)&var = (void *)dcr_gl_lookup(name)
  GET(gl_get_integerv, "glGetIntegerv");
  GET(gl_get_booleanv, "glGetBooleanv");
  GET(gl_get_floatv, "glGetFloatv");
  GET(gl_is_enabled, "glIsEnabled");
  GET(gl_enable, "glEnable");
  GET(gl_disable, "glDisable");
  GET(gl_scissor, "glScissor");
  GET(gl_clear_color, "glClearColor");
  GET(gl_clear, "glClear");
  GET(gl_color_mask, "glColorMask");
  GET(gl_bind_framebuffer, "glBindFramebuffer");
#undef GET
  g_ready = gl_get_integerv && gl_get_booleanv && gl_get_floatv && gl_is_enabled && gl_enable && gl_disable &&
                    gl_scissor && gl_clear_color && gl_clear && gl_color_mask && gl_bind_framebuffer
                ? 1
                : -1;
  if (g_ready < 0)
    debugPrintf("[cursor] GL calls missing: no pointer\n");
  return g_ready == 1;
}

/* A box in screen coordinates, top-left origin. */
static void box(int x, int y, int w, int h) {
  gl_scissor(x, g_view_h - y - h, w, h);
  gl_clear(GL_COLOR_BUFFER_BIT);
}

/* The present hook: on the thread whose GL context it is. */
static void draw(void) {
  if (!g_show || !ready())
    return;
  const int cx = g_x, cy = g_y;
  const int arm = 13 * g_view_h / 720, thin = g_view_h >= 1080 ? 3 : 2, rim = 2;

  GLint fb = 0, box_was[4] = {0, 0, 0, 0};
  GLfloat colour[4] = {0, 0, 0, 0};
  GLboolean mask[4] = {1, 1, 1, 1};
  const GLboolean scissor_was = gl_is_enabled(GL_SCISSOR_TEST);
  gl_get_integerv(GL_DRAW_FRAMEBUFFER_BINDING_, &fb);
  gl_get_integerv(GL_SCISSOR_BOX, box_was);
  gl_get_floatv(GL_COLOR_CLEAR_VALUE, colour);
  gl_get_booleanv(GL_COLOR_WRITEMASK, mask);

  gl_bind_framebuffer(GL_DRAW_FRAMEBUFFER_, 0);
  gl_enable(GL_SCISSOR_TEST);
  gl_color_mask(1, 1, 1, 1);
  gl_clear_color(0.0f, 0.0f, 0.0f, 1.0f);
  box(cx - arm - rim, cy - thin / 2 - rim, 2 * (arm + rim), thin + 2 * rim);
  box(cx - thin / 2 - rim, cy - arm - rim, thin + 2 * rim, 2 * (arm + rim));
  gl_clear_color(1.0f, 1.0f, 1.0f, 1.0f);
  box(cx - arm, cy - thin / 2, 2 * arm, thin);
  box(cx - thin / 2, cy - arm, thin, 2 * arm);

  gl_clear_color(colour[0], colour[1], colour[2], colour[3]);
  gl_color_mask(mask[0], mask[1], mask[2], mask[3]);
  gl_scissor(box_was[0], box_was[1], box_was[2], box_was[3]);
  if (!scissor_was)
    gl_disable(GL_SCISSOR_TEST);
  gl_bind_framebuffer(GL_DRAW_FRAMEBUFFER_, (GLuint)fb);
}

void df_cursor_init(void) {
  int w = 1280;
  dcr_window_size(&w, &g_view_h);
  dcr_present_hook = draw;
}

void df_cursor_set(int show, int x, int y) {
  g_x = x;
  g_y = y;
  g_show = show;
}
