#ifndef PINBALL_GAME_SCREEN_H
#define PINBALL_GAME_SCREEN_H

#include <lvgl.h>
#include <stdint.h>

void game_screen_begin(lv_obj_t *configuration);
void game_screen_show(lv_event_t *event);
void game_screen_poll();
bool game_screen_reset_high_score();
/* Game engine hooks: START invokes the callback; game over calls set_active(false). */
void game_screen_set_start_handler(void (*handler)());
void game_screen_set_done_handler(void (*handler)());
void game_screen_set_active(bool active);
void game_screen_set_ready(bool ready);
/* Called by the game engine when its displayed state changes. */
void game_screen_set_values(uint64_t score, uint64_t games, uint64_t ball,
                            bool bonus_doubler, bool shoot_again);

#endif
