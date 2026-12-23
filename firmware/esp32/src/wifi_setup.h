#ifndef PINBALL_WIFI_SETUP_H
#define PINBALL_WIFI_SETUP_H
#include <lvgl.h>
void wifi_setup_begin(lv_obj_t *configuration);
void wifi_setup_show(lv_event_t *event);
void wifi_setup_poll();
bool wifi_ota_enabled();
#endif
