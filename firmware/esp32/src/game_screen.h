#ifndef PINBALL_GAME_SCREEN_H
#define PINBALL_GAME_SCREEN_H

#include <lvgl.h>
#include <stdint.h>

void game_screen_begin(lv_obj_t *configuration);
void game_screen_show(lv_event_t *event);
void game_screen_poll();
/* Game engine hooks: START invokes the callback; game over calls set_active(false). */
void game_screen_set_start_handler(void (*handler)());
void game_screen_set_active(bool active);
/* Called by the game engine when its displayed state changes. */
void game_screen_set_values(uint32_t score, uint32_t games, uint32_t ball,
                            bool bonus_doubler, bool shoot_again);

#endif
