/* dcr_config.c -- Death Forest's settings: config.ini's options, on the
 * runtime's INI engine (runtime/source/rt_cfg.c). MIT.
 */
#include <stdio.h>
#include <switch.h>

#include "dcr_config.h"
#include "rt_cfg.h"
#include "util.h"

static DcrConfig g_cfg = {
    .res_w = 1280,
    .res_h = 720,
    .boost = 1,
    .look_speed = 120.0f,
    .cursor_speed = 1.1f,
    .hide_touch_stick = 1,
    .flashlight_saves_battery = 1,
};

const DcrConfig *dcr_config(void) { return &g_cfg; }

static const CfgOpt k_opts[] = {
    {"controls", "look_speed", "120",
     "How fast the right stick turns the camera: degrees a second, stick fully\n"
     "# over (30 to 360).",
     CFG_FLOAT, NULL, &g_cfg.look_speed, 30.0f, 360.0f},
    {"controls", "invert_look_y", "false", "The right stick's up and down swapped.", CFG_BOOL, NULL,
     &g_cfg.invert_look_y},
    {"controls", "cursor_speed", "1.1",
     "How fast the sticks move the menus' pointer: screen heights a second (0.3 to 3).",
     CFG_FLOAT, NULL, &g_cfg.cursor_speed, 0.3f, 3.0f},
    {"controls", "hide_touch_stick", "true",
     "Hide the game's on-screen stick until the touch screen is used.",
     CFG_BOOL, NULL, &g_cfg.hide_touch_stick},
    {"controls", "flashlight_saves_battery", "true",
     "The battery does not run down while the flashlight is off.",
     CFG_BOOL, NULL, &g_cfg.flashlight_saves_battery},
    {"display", "resolution", "720",
     "The picture the game renders: 720, 1080, or auto (1080 docked, 720 handheld).",
     CFG_CHOICE, "720,1080,auto", NULL},
    {"performance", "boost_cpu_when_loading", "true",
     "Speed the CPU up during loads and long frames (the GPU slows down while it does).",
     CFG_BOOL, NULL, &g_cfg.boost},
    {"debug", "gl_selftest", "false", "Test the graphics driver at start-up, into debug.log.", CFG_BOOL, NULL,
     &g_cfg.gl_selftest},
    {"debug", "boot_log_on_screen", "false", "Show the log on screen until the game's first picture.", CFG_BOOL,
     NULL, &g_cfg.boot_log},
    {"debug", "log_java_calls", "false", "Write every Java call the game makes to debug.log (very long).", CFG_BOOL,
     NULL, NULL},
};

static void apply(void) {
  const RtConfig *rt = rt_config();
  g_cfg.res_w = rt->res_w;
  g_cfg.res_h = rt->res_h;
  const int docked = appletGetOperationMode() == AppletOperationMode_Console;
  debugPrintf("[config] %dx%d (%s, %s), CPU boost %s, look %.0f deg/s, pointer %.2f screens/s, touch stick %s, "
              "flashlight saves battery: %s\n",
              g_cfg.res_w, g_cfg.res_h, rt_config_get("display", "resolution"), docked ? "docked" : "handheld",
              g_cfg.boost ? "on" : "off", (double)g_cfg.look_speed, (double)g_cfg.cursor_speed,
              g_cfg.hide_touch_stick ? "hidden until touched" : "shown", g_cfg.flashlight_saves_battery ? "yes" : "no");
}

static const CfgTable k_table = {
    .opts = k_opts,
    .nopts = CFG_COUNT(k_opts),
    .version = 1,
    .apply = apply,
};

void dcr_config_load(void) { rt_config_load(&k_table); }
