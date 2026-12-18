#include <Arduino.h>
#include <Preferences.h>
#include "game_screen.h"

extern "C" const lv_img_dsc_t starwars_1_artwork;

namespace {
lv_obj_t *game_screen;
lv_obj_t *config_screen;
lv_obj_t *score_label;
lv_obj_t *games_label;
lv_obj_t *ball_label;
lv_obj_t *bonus_window;
lv_obj_t *shoot_window;
lv_obj_t *bonus_text;
lv_obj_t *shoot_text;
lv_obj_t *setup_label;
bool setup_pressed;
uint32_t setup_started;
lv_indev_t *setup_input;
constexpr uint32_t setup_hold_ms = 3000;
constexpr uint32_t score_period_ms = 2000;
bool game_active;
bool showing_high;
bool current_bonus;
bool current_shoot_again;
uint32_t current_score;
uint32_t current_games;
uint32_t high_score;
uint32_t score_changed;
void (*start_handler)();
Preferences preferences;
bool preferences_ready;

lv_obj_t *window(lv_coord_t x, lv_coord_t y, lv_coord_t width, lv_coord_t height)
{
    lv_obj_t *object = lv_obj_create(game_screen);
    lv_obj_remove_style_all(object);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, width, height);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(object, lv_color_black(), 0);
    lv_obj_clear_flag(object, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return object;
}

lv_obj_t *number(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0xFFDD33), 0);
    lv_label_set_text(label, "0");
    lv_obj_center(label);
    return label;
}

void setup_touch(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) {
        setup_started = millis();
        setup_input = lv_indev_get_act();
        setup_pressed = true;
        lv_label_set_text(setup_label, "HOLD...");
    } else if (lv_event_get_code(event) == LV_EVENT_RELEASED ||
               lv_event_get_code(event) == LV_EVENT_PRESS_LOST) {
        setup_pressed = false;
        lv_label_set_text(setup_label, "SETUP");
    }
}

void indicator(lv_obj_t *object, bool on)
{
    lv_obj_set_style_bg_color(object, on ? lv_color_hex(0xFFDD33) : lv_color_black(), 0);
    lv_obj_set_style_text_opa(object, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
}

void refresh_game_state()
{
    if (score_label == nullptr) {
        return;
    }
    lv_label_set_text_fmt(score_label, "%lu", static_cast<unsigned long>(
        !game_active && showing_high ? high_score : current_score));
    lv_obj_center(score_label);
    lv_label_set_text(bonus_text, !game_active && showing_high ? "HIGH" : "2x");
    lv_obj_center(bonus_text);
    indicator(bonus_window, game_active ? current_bonus : showing_high);
    lv_label_set_text(shoot_text, game_active ? "SHOOT\nAGAIN" : "START");
    lv_obj_center(shoot_text);
    indicator(shoot_window, !game_active || current_shoot_again);
    if (game_active) {
        lv_obj_clear_flag(shoot_window, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_add_flag(shoot_window, LV_OBJ_FLAG_CLICKABLE);
    }
}

void start_game(lv_event_t *)
{
    if (game_active) {
        return;
    }
    game_screen_set_active(true);
    game_screen_set_values(0, current_games, 1, false, false);
    if (start_handler != nullptr) {
        start_handler();
    }
}
}

void game_screen_set_start_handler(void (*handler)())
{
    start_handler = handler;
}

void game_screen_set_active(bool active)
{
    if (game_active == active) {
        return;
    }
    game_active = active;
    showing_high = false;
    score_changed = millis();
    if (!active && current_score > high_score) {
        high_score = current_score;
        if (preferences_ready) {
            preferences.putULong("high-score", high_score);
        }
    }
    refresh_game_state();
}

void game_screen_set_values(uint32_t score, uint32_t games, uint32_t ball,
                            bool bonus_doubler, bool shoot_again)
{
    if (game_screen == nullptr) {
        return;
    }
    current_score = score;
    current_games = games;
    current_bonus = bonus_doubler;
    current_shoot_again = shoot_again;
    lv_label_set_text_fmt(games_label, "%lu", static_cast<unsigned long>(games));
    lv_obj_center(games_label);
    lv_label_set_text_fmt(ball_label, "%lu", static_cast<unsigned long>(ball));
    lv_obj_center(ball_label);
    refresh_game_state();
}

void game_screen_show(lv_event_t *)
{
    setup_pressed = false;
    lv_label_set_text(setup_label, "SETUP");
    lv_scr_load(game_screen);
}

void game_screen_poll()
{
    if (!game_active && millis() - score_changed >= score_period_ms) {
        const uint32_t periods = (millis() - score_changed) / score_period_ms;
        score_changed += periods * score_period_ms;
        if ((periods & 1U) != 0U) {
            showing_high = !showing_high;
            refresh_game_state();
        }
    }
    if (setup_pressed && millis() - setup_started >= setup_hold_ms) {
        setup_pressed = false;
        lv_label_set_text(setup_label, "SETUP");
        lv_scr_load(config_screen);
        /* Do not deliver the held press to a newly revealed setup control. */
        if (setup_input != nullptr) {
            lv_indev_wait_release(setup_input);
        }
    }
}

void game_screen_begin(lv_obj_t *configuration)
{
    config_screen = configuration;
    game_screen = lv_obj_create(nullptr);
    lv_obj_clear_flag(game_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(game_screen, lv_color_white(), 0);
    lv_obj_t *image = lv_img_create(game_screen);
    lv_img_set_src(image, &starwars_1_artwork);
    lv_obj_set_pos(image, 0, 0);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_CLICKABLE);

    score_label = number(window(144, 176, 250, 76), &lv_font_montserrat_40);
    games_label = number(window(127, 426, 35, 37), &lv_font_montserrat_24);
    ball_label = number(window(244, 427, 35, 37), &lv_font_montserrat_24);
    bonus_window = window(320, 266, 74, 38);
    bonus_text = number(bonus_window, &lv_font_montserrat_24);
    lv_label_set_text(bonus_text, "2x");
    lv_obj_set_style_text_color(bonus_text, lv_color_black(), 0);
    lv_obj_center(bonus_text);
    shoot_window = window(704, 12, 84, 52);
    shoot_text = number(shoot_window, &lv_font_montserrat_14);
    lv_label_set_text(shoot_text, "SHOOT\nAGAIN");
    lv_obj_set_style_text_align(shoot_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(shoot_text, lv_color_black(), 0);
    lv_obj_center(shoot_text);
    lv_obj_add_event_cb(shoot_window, start_game, LV_EVENT_CLICKED, nullptr);
    lv_obj_clear_flag(shoot_text, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *setup = lv_btn_create(game_screen);
    lv_obj_set_pos(setup, 694, 428);
    lv_obj_set_size(setup, 94, 42);
    lv_obj_clear_flag(setup, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(setup, setup_touch, LV_EVENT_ALL, nullptr);
    setup_label = lv_label_create(setup);
    lv_label_set_text(setup_label, "SETUP");
    lv_obj_center(setup_label);
    preferences_ready = preferences.begin("pinball-game", false);
    high_score = preferences_ready ? preferences.getULong("high-score", 0) : 0;
    score_changed = millis();
    game_screen_set_values(0, 0, 0, false, false);
    game_screen_show(nullptr);
}
