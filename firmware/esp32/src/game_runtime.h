#ifndef PINBALL_GAME_RUNTIME_H
#define PINBALL_GAME_RUNTIME_H
#include <stddef.h>
#include <stdint.h>
#include <string>
void game_runtime_begin();
void game_runtime_poll();
void game_runtime_ring_ready(bool ready);
void game_runtime_port_reply(uint8_t node,uint8_t port,uint8_t type);
void game_runtime_sensors(uint8_t node,uint8_t present,uint8_t ready);
bool game_runtime_active();
bool game_runtime_ready();
/* The HTTP task only exchanges protected messages; it never runs rules/LVGL. */
bool game_runtime_submit(const char *json,size_t length,uint32_t &id,std::string &error);
std::string game_runtime_status();
std::string game_runtime_definition();
bool ring_game_send(const uint8_t *frame,size_t size);
void ring_game_notice(const char *message);
#endif
