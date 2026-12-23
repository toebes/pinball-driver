#include <Arduino.h>
#include <LittleFS.h>
#include <esp_partition.h>
#include "game_storage.h"
#include "firmware_update.h"
#include <stddef.h>
#include <algorithm>

namespace {
constexpr uint32_t record_magic=0x50474A31U;
struct Record { uint32_t magic,sequence,size,body_crc,header_crc; };
const char *slot_path(unsigned slot) {return slot ? "/pinball-game-1.bin" : "/pinball-game-0.bin";}
uint32_t header_crc(const Record &record) {return firmware_crc32(reinterpret_cast<const uint8_t *>(&record),offsetof(Record,header_crc));}
}

bool game_storage_begin(std::string &error)
{
    if (LittleFS.begin(false)) return true;
    const esp_partition_t *partition=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_SPIFFS,"spiffs");
    if (!partition) {error="Game storage partition not found";return false;}
    uint8_t block[512];
    for (size_t offset=0;offset<partition->size;offset+=sizeof block) {
        const size_t bytes=std::min(sizeof block,partition->size-offset);
        if (esp_partition_read(partition,offset,block,bytes)!=ESP_OK) {error="Cannot inspect game storage";return false;}
        for (size_t i=0;i<bytes;++i) if (block[i]!=0xFF) {
            error="Game storage contains an unrecognized filesystem; it was not erased";return false;
        }
    }
    if (!LittleFS.format() || !LittleFS.begin(false)) {error="Could not initialize empty game storage";return false;}
    return true;
}

bool game_storage_read(unsigned slot,uint32_t &sequence,std::string &json)
{
    File file=LittleFS.open(slot_path(slot),"r");
    Record record;
    if (!file || file.read(reinterpret_cast<uint8_t *>(&record),sizeof record)!=sizeof record ||
        record.magic!=record_magic || record.size==0 || record.size>32768 ||
        record.header_crc!=header_crc(record) || file.size()!=sizeof record+record.size) return false;
    json.resize(record.size);
    if (file.read(reinterpret_cast<uint8_t *>(&json[0]),record.size)!=record.size ||
        firmware_crc32(reinterpret_cast<const uint8_t *>(json.data()),json.size())!=record.body_crc ||
        json.find('\0')!=std::string::npos) {json.clear();return false;}
    sequence=record.sequence;
    return true;
}

bool game_storage_write(unsigned slot,uint32_t sequence,const std::string &json,std::string &error)
{
    Record record={record_magic,sequence,static_cast<uint32_t>(json.size()),
        firmware_crc32(reinterpret_cast<const uint8_t *>(json.data()),json.size()),0};
    record.header_crc=header_crc(record);
    const char *temporary="/pinball-game.tmp";
    File file=LittleFS.open(temporary,"w");
    if (!file || file.write(reinterpret_cast<const uint8_t *>(&record),sizeof record)!=sizeof record ||
        file.write(reinterpret_cast<const uint8_t *>(json.data()),json.size())!=json.size()) {
        error="Game storage write failed; previous game retained";return false;
    }
    file.flush();file.close();
    /* Only the inactive, application-owned slot is replaced. */
    if (LittleFS.exists(slot_path(slot)) && !LittleFS.remove(slot_path(slot))) {
        error="Cannot replace inactive game slot";return false;
    }
    if (!LittleFS.rename(temporary,slot_path(slot))) {error="Cannot commit game file";return false;}
    uint32_t verified_sequence;
    std::string verified;
    if (!game_storage_read(slot,verified_sequence,verified) || verified_sequence!=sequence || verified!=json) {
        error="Saved game failed readback verification";return false;
    }
    return true;
}
