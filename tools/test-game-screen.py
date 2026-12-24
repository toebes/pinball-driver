"""Exercise the real screen navigation code against a small host LVGL mock.

Run: python tools/test-game-screen.py (requires native g++ on PATH).
This verifies event/timer behavior, not LVGL rendering or physical touch.
"""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
work = root / '.local/game-screen-tests'
work.mkdir(parents=True, exist_ok=True)
(work / 'Arduino.h').write_text('''#include <stdint.h>
extern uint32_t test_now;
inline uint32_t millis() { return test_now; }
''')
(work / 'Preferences.h').write_text('''#include <stdint.h>
static uint64_t test_high_score = 300000;
struct Preferences {
    bool begin(const char *, bool) { return true; }
    uint32_t getULong(const char *, uint32_t) { return test_high_score; }
    unsigned putULong(const char *, uint32_t value) { test_high_score=value; return 4; }
    uint64_t getULong64(const char *, uint64_t) { return test_high_score; }
    unsigned putULong64(const char *, uint64_t value) { test_high_score=value; return 8; }
};
''')
(work / 'lvgl.h').write_text(r'''
#pragma once
#include <stdint.h>
#include <cstdio>
#include <cstdarg>
typedef int lv_coord_t;
struct lv_font_t {};
struct lv_img_dsc_t {};
struct lv_indev_t {};
struct lv_obj_t { char text[128] = {}; uint32_t background = 0; int opacity = 255; };
struct lv_event_t { int code; };
enum { LV_OPA_TRANSP=0, LV_OPA_COVER=255, LV_OBJ_FLAG_SCROLLABLE=1,
       LV_OBJ_FLAG_CLICKABLE=2, LV_OBJ_FLAG_PRESS_LOCK=4,
       LV_EVENT_PRESSED=10, LV_EVENT_RELEASED=11, LV_EVENT_PRESS_LOST=12,
       LV_EVENT_ALL=13, LV_TEXT_ALIGN_CENTER=14, LV_EVENT_CLICKED=15 };
static lv_font_t lv_font_montserrat_14, lv_font_montserrat_24, lv_font_montserrat_40;
static lv_obj_t *test_screen;
static lv_indev_t test_input;
static int test_wait_release;
inline lv_obj_t *lv_obj_create(lv_obj_t *) { return new lv_obj_t; }
inline lv_obj_t *lv_label_create(lv_obj_t *p) { return lv_obj_create(p); }
inline lv_obj_t *lv_img_create(lv_obj_t *p) { return lv_obj_create(p); }
inline lv_obj_t *lv_btn_create(lv_obj_t *p) { return lv_obj_create(p); }
inline uint32_t lv_color_hex(uint32_t color) { return color; }
inline uint32_t lv_color_black() { return 0; }
inline uint32_t lv_color_white() { return 0xffffff; }
inline void lv_obj_set_style_bg_color(lv_obj_t *o, uint32_t c, int) { o->background=c; }
inline void lv_obj_set_style_text_opa(lv_obj_t *o, int v, int) { o->opacity=v; }
inline void lv_scr_load(lv_obj_t *screen) { test_screen=screen; }
inline lv_indev_t *lv_indev_get_act() { return &test_input; }
inline void lv_indev_wait_release(lv_indev_t *p) { if(p) ++test_wait_release; }
inline int lv_event_get_code(lv_event_t *event) { return event->code; }
inline void lv_label_set_text(lv_obj_t *o, const char *text) { snprintf(o->text,128,"%s",text); }
inline void lv_label_set_text_fmt(lv_obj_t *o, const char *format, ...) {
    va_list args; va_start(args,format); vsnprintf(o->text,128,format,args); va_end(args);
}
#define lv_obj_remove_style_all(...) ((void)0)
#define lv_obj_set_pos(...) ((void)0)
#define lv_obj_set_size(...) ((void)0)
#define lv_obj_set_style_bg_opa(...) ((void)0)
#define lv_obj_clear_flag(...) ((void)0)
#define lv_obj_add_flag(...) ((void)0)
#define lv_obj_set_style_text_font(...) ((void)0)
#define lv_obj_set_style_text_color(...) ((void)0)
#define lv_obj_set_style_text_align(...) ((void)0)
#define lv_obj_center(...) ((void)0)
#define lv_img_set_src(...) ((void)0)
#define lv_obj_add_event_cb(...) ((void)0)
''')
harness = r'''
#include <cassert>
#include <cstring>
#include <cstdio>
#include "game_screen.cpp"
uint32_t test_now;
extern "C" const lv_img_dsc_t starwars_1_artwork = {};
static void event(int code) { lv_event_t e = {code}; setup_touch(&e); }
static int starts;
static void on_start() { ++starts; game_screen_set_active(true);game_screen_set_values(0,3,1,false,false); }
int main()
{
    lv_obj_t configuration;
    game_screen_begin(&configuration);
    assert(test_screen == game_screen);
    assert(strcmp(score_label->text,"0") == 0 && bonus_window->opacity == 0);
    assert(strcmp(shoot_text->text,"START") == 0);
    game_screen_set_ready(false);start_game(nullptr);assert(!game_active);
    game_screen_set_ready(true);
    start_game(nullptr);
    assert(game_active && strcmp(ball_label->text,"1") == 0);
    game_screen_set_values(135000,3,2,true,true);
    assert(strcmp(score_label->text,"135000") == 0);
    assert(strcmp(games_label->text,"3") == 0 && strcmp(ball_label->text,"2") == 0);
    assert(bonus_window->background == 0xffdd33 && shoot_window->opacity == 255);
    test_now=100; event(LV_EVENT_PRESSED);
    test_now=3099; game_screen_poll(); assert(test_screen == game_screen);
    event(LV_EVENT_RELEASED);
    test_now=4000; game_screen_poll(); assert(test_screen == game_screen);
    event(LV_EVENT_PRESSED); test_now=6000; event(LV_EVENT_PRESS_LOST);
    test_now=8000; game_screen_poll(); assert(test_screen == game_screen);
    event(LV_EVENT_PRESSED); test_now=11000; game_screen_poll();
    assert(test_screen == &configuration && test_wait_release == 1);
    game_screen_show(nullptr); assert(test_screen == game_screen);
    assert(strcmp(score_label->text,"135000") == 0);
    test_now=UINT32_MAX-1000; event(LV_EVENT_PRESSED);
    test_now=1998; game_screen_poll(); assert(test_screen == game_screen);
    test_now=1999; game_screen_poll(); assert(test_screen == &configuration);
    game_screen_show(nullptr);
    game_screen_set_values(0,0,0,false,false);
    assert(strcmp(shoot_text->text,"DONE")==0 && shoot_window->opacity == 255 && bonus_window->background == 0);
    game_screen_set_values(200000,3,3,false,false);
    test_now=10000; game_screen_set_active(false);
    assert(strcmp(shoot_text->text,"START") == 0);
    test_now=11999; game_screen_poll(); assert(strcmp(score_label->text,"200000") == 0);
    test_now=12000; game_screen_poll();
    assert(strcmp(score_label->text,"300000") == 0 && strcmp(bonus_text->text,"HIGH") == 0);
    test_now=14000; game_screen_poll();
    assert(strcmp(score_label->text,"200000") == 0 && bonus_window->opacity == 0);
    game_screen_set_start_handler(on_start);
    start_game(nullptr); start_game(nullptr);
    assert(starts == 1 && game_active && strcmp(shoot_text->text,"START") == 0);
    test_now=14999; game_screen_poll(); start_game(nullptr); assert(game_active && !done_ready);
    test_now=15000; game_screen_poll(); assert(strcmp(shoot_text->text,"DONE")==0);
    game_screen_set_ready(false); start_game(nullptr); assert(game_active);
    game_screen_set_ready(true);
    assert(strcmp(games_label->text,"3") == 0 && strcmp(ball_label->text,"1") == 0);
    game_screen_set_values(400000,3,3,true,true);
    assert(strcmp(shoot_text->text,"SHOOT\nAGAIN\nDONE")==0);
    start_game(nullptr); assert(!game_active && strcmp(shoot_text->text,"START")==0);
    assert(test_high_score == 400000);
    test_now=UINT32_MAX-1000; game_screen_set_active(true); game_screen_set_active(false);
    test_now=998; game_screen_poll(); assert(!showing_high);
    test_now=999; game_screen_poll(); assert(showing_high);
    preferences_ready=false;
    assert(!game_screen_reset_high_score() && high_score==400000 && test_high_score==400000);
    preferences_ready=true;
    assert(game_screen_reset_high_score() && high_score==0 && test_high_score==0);
    assert(strcmp(score_label->text,"0")==0 && current_score==400000);
    test_now+=2000; game_screen_poll(); assert(strcmp(score_label->text,"400000")==0);
    game_screen_set_active(true);
    game_screen_set_values(100,3,1,false,false);
    game_screen_set_active(false);
    assert(test_high_score==100);
    puts("PASS: navigation, hold cancellation/wrap, START, game state, score cycle, high score save and reset");
}
'''
(work / 'game-screen-test.cpp').write_text(harness)
executable = work / 'game-screen-test.exe'
subprocess.run(['g++', '-std=c++11', '-I', str(work), '-I',
                str(root / 'firmware/esp32/src'), str(work / 'game-screen-test.cpp'),
                '-o', str(executable)], check=True)
subprocess.run([str(executable)], check=True)
