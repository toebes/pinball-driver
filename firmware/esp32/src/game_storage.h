#ifndef PINBALL_GAME_STORAGE_H
#define PINBALL_GAME_STORAGE_H
#include <stdint.h>
#include <string>
bool game_storage_begin(std::string &error);
bool game_storage_read(unsigned slot, uint32_t &sequence, std::string &json);
bool game_storage_write(unsigned slot, uint32_t sequence, const std::string &json, std::string &error);
#endif
