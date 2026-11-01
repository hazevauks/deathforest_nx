/* dcr_config.h -- the player's settings, from <game folder>/config.ini
 * (dcr_config.c). */
#ifndef DCR_USER_CONFIG_H
#define DCR_USER_CONFIG_H

typedef struct {
  int res_w, res_h;     /* [display] resolution: 720 / 1080 / auto */
  int boost;            /* [performance] boost_cpu_when_loading */
  int gl_selftest;      /* [debug] gl_selftest */
  int boot_log;         /* [debug] boot_log_on_screen */
  float look_speed;     /* [controls] look_speed: degrees a second, stick fully over */
  int invert_look_y;    /* [controls] invert_look_y */
  float cursor_speed;   /* [controls] cursor_speed: of the screen's height, a second */
  int hide_touch_stick; /* [controls] hide_touch_stick */
  int flashlight_saves_battery; /* [controls] flashlight_saves_battery */
} DcrConfig;

/* Read config.ini (writing it with the defaults, or adding missing options,
 * first). Early in main(); the defaults hold until then. */
void dcr_config_load(void);
const DcrConfig *dcr_config(void);

#endif
