/* df.h -- what the port's own files share: the input, the hooks into the game's
 * C#, the pointer over the menus. MIT. */
#ifndef DF_H
#define DF_H
#include <stdint.h>

/* df_input.c */
void df_input_init(void);
void df_input_frame(void); /* poll the pads and the touch screen (the frame loop) */
/* Seconds since the touch screen was last used: large when it never was. */
float df_input_touch_idle(void);

/* df_game.c: the game's own methods, reached through Mono */
void df_game_frame(uint64_t frame); /* hooks in, once Assembly-CSharp is loaded */
int df_game_in_level(void);         /* the player's scripts ran a moment ago */
void df_game_set_move(float x, float y); /* left stick, -1..1, y up */
void df_game_set_look(float x, float y); /* right stick, -1..1, y up */
void df_game_toggle_flashlight(void);
void df_game_toggle_pause(void);

/* df_cursor.c: the pointer, drawn over the finished frame */
void df_cursor_init(void);
void df_cursor_set(int show, int x, int y);

/* df_ndk.c */
void df_ndk_start(void); /* the Choreographer's frame pump */

#endif
