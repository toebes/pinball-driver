#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <freertos/semphr.h>
#include <cJSON.h>
#include <memory>
#include <new>
#include <string.h>
#include "game_runtime.h"
#include "game_program.h"
#include "game_storage.h"
#include "web_assets.h"
#include "firmware_update.h"
#include "game_screen.h"
#include "ring_frame.h"

namespace {
std::unique_ptr<GameProgram> program;
SemaphoreHandle_t mutex;
std::string active_json,status_json,upload_state="idle",upload_message;
char *submitted_json;
uint32_t request_id;
bool published_active;
bool storage_available;
bool ring_available;
bool ready_to_play;
std::string runtime_message="Upload a game from the editor";
unsigned active_slot=1,config_port;
uint32_t saved_sequence,config_sent_at,last_send,last_status;
uint32_t last_screen;
uint32_t configure_after;
bool waiting_port,configuration_failed;
uint8_t sensor_required[4],sensor_present[4],sensor_ready[4];
bool sensor_seen[4];
uint32_t sensor_last[4],stream_requested[4],output_colors[24];

std::string quote(const std::string &text)
{
    std::string result="\"";
    const char *hex="0123456789abcdef";
    for (unsigned char c:text) {
        if (c=='"' || c=='\\') {result+='\\';result+=c;}
        else if (c<32) {result+="\\u00";result+=hex[c>>4];result+=hex[c&15];}
        else result+=c;
    }
    return result+'"';
}
void *json_allocate(size_t bytes)
{
    void *memory=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    return memory ? memory : malloc(bytes);
}
uint64_t random_bits() {return (static_cast<uint64_t>(esp_random())<<32)|esp_random();}

void publish()
{
    if (!mutex) return;
    const bool active=program && program->error.empty() && program->active();
    const std::string message=program && !program->error.empty() ? program->error : runtime_message;
    xSemaphoreTake(mutex,portMAX_DELAY);
    published_active=active;
    status_json="{\"device\":\"PinballDriver\",\"apiVersion\":1,\"loaded\":"+
        std::string(program ? "true":"false")+",\"ready\":"+(ready_to_play ? "true":"false")+
        ",\"active\":"+(active ? "true":"false")+",\"name\":"+quote(program ? program->name : "")+
        ",\"message\":"+quote(message)+",\"upload\":{\"id\":"+std::to_string(request_id)+
        ",\"state\":"+quote(upload_state)+",\"message\":"+quote(upload_message)+"}}";
    xSemaphoreGive(mutex);
}

void update_screen()
{
    if (program) {
        game_screen_set_values(program->display_value("score","ScoreCounter"),
            program->display_value("credits","GameCounter"),program->display_value("ballNumber","BallCounter"),
            program->display_value("bonusDoubler","BonusDoubler")!=0,
            program->display_value("shootAgain","ShootAgain")!=0);
        game_screen_set_active(program->error.empty() && program->active());
    } else game_screen_set_active(false);
    game_screen_set_ready(ready_to_play);
}

void reset_hardware()
{
    config_port=0;waiting_port=false;configuration_failed=false;ready_to_play=false;
    configure_after=millis()+200U;
    memset(sensor_required,0,sizeof sensor_required);memset(sensor_ready,0,sizeof sensor_ready);
    memset(sensor_seen,0,sizeof sensor_seen);memset(stream_requested,0,sizeof stream_requested);
    for (uint32_t &color:output_colors) color=UINT32_MAX;
    if (program) for (const auto &binding:program->hardware)
        if (binding.sensor) sensor_required[binding.port/6]|=1U<<(binding.port%6);
    runtime_message=program ? "Configuring playfield ports" : "Upload a game from the editor";
    update_screen();
}

void start_game()
{
    if (!ready_to_play || !program) return;
    program->tick(millis());program->start();update_screen();publish();
}

void done_game()
{
    if (!ready_to_play || !program || !program->active()) return;
    program->done();update_screen();publish();
}

void finish_upload(bool success,const std::string &message)
{
    xSemaphoreTake(mutex,portMAX_DELAY);
    upload_state=success ? "saved":"error";upload_message=message;
    xSemaphoreGive(mutex);
    publish();
}

void process_upload()
{
    xSemaphoreTake(mutex,portMAX_DELAY);
    char *json=submitted_json;submitted_json=nullptr;
    xSemaphoreGive(mutex);
    if (!json) return;
    std::unique_ptr<char,void(*)(void *)> input(json,free);
    if (game_runtime_active()) {finish_upload(false,"Finish the current game before replacing its definition");return;}
    if (!storage_available) {finish_upload(false,runtime_message);return;}
    std::unique_ptr<GameProgram> candidate(new(std::nothrow) GameProgram);
    if (!candidate) {finish_upload(false,"Not enough memory for a game");return;}
    candidate->random_bits=random_bits;
    if (!candidate->load(json) || !candidate->initialize()) {finish_upload(false,candidate->error);return;}
    const std::string definition(json);
    std::string error;
    if (!game_storage_write(active_slot^1U,saved_sequence+1U,definition,error)) {finish_upload(false,error);return;}
    ++saved_sequence;active_slot^=1U;
    program.swap(candidate);
    xSemaphoreTake(mutex,portMAX_DELAY);active_json=definition;xSemaphoreGive(mutex);
    reset_hardware();
    finish_upload(true,"Game saved and initialized; waiting for playfield configuration");
}

uint8_t expected_type(unsigned port)
{
    for (const auto &binding:program->hardware) if (binding.port==port && binding.sensor) return RING_PORT_LED_HALL;
    return RING_PORT_LED;
}

void configure_hardware(uint32_t now)
{
    if (static_cast<int32_t>(now-configure_after)<0) return;
    if (waiting_port) {
        if (now-config_sent_at>=1500U) {
            configuration_failed=true;waiting_port=false;
            runtime_message="Port configuration timed out; check the ring and assign addresses again";
            ring_game_notice(runtime_message.c_str());
        }
        return;
    }
    if (config_port<24) {
        uint8_t frame[RING_PORT_TYPE_FRAME_SIZE];
        ring_build_port_type(frame,RING_COORDINATOR,config_port/6+1,config_port%6,expected_type(config_port));
        if (ring_game_send(frame,sizeof frame)) {waiting_port=true;config_sent_at=now;last_send=now;}
        return;
    }
    bool complete=true;
    for (unsigned node=0;node<4;++node) {
        if (!sensor_required[node]) continue;
        const bool fresh=sensor_seen[node] && now-sensor_last[node]<1500U &&
            (sensor_ready[node]&sensor_required[node])==sensor_required[node];
        if (!fresh) {
            ready_to_play=false;
            complete=false;
            runtime_message="Waiting for node "+std::to_string(node+1)+" sensor reports (PY32 1.7+ required)";
            if (now-stream_requested[node]>=1000U || stream_requested[node]==0) {
                uint8_t frame[RING_SENSOR_EVENTS_FRAME_SIZE];
                ring_build_sensor_frame(frame,RING_COORDINATOR,node+1,0,1);
                frame[2]=(RING_TTL<<4)|RING_SENSOR_EVENTS;ring_write_crc(frame,sizeof frame);
                if (ring_game_send(frame,sizeof frame)) {stream_requested[node]=now;last_send=now;}
                return;
            }
        }
    }
    ready_to_play=complete;
    if (complete) runtime_message="Game ready";
    for (unsigned port=0;port<24;++port) {
        uint32_t color=0;
        for (const auto &binding:program->hardware) if (binding.port==port && binding.led) color=program->color(binding);
        if (output_colors[port]!=color) {
            uint8_t frame[RING_LED_FRAME_SIZE];
            ring_build_set_led(frame,port/6+1,port%6,color>>16,color>>8,color);
            if (ring_game_send(frame,sizeof frame)) {output_colors[port]=color;last_send=now;}
            return;
        }
    }
}
}

// Only supersede the two known pre-13-port saves. Keep user uploads and
// both LittleFS records intact until the next explicit Studio save.
static bool legacy_red_baron(const std::string &json, uint32_t sequence)
{
    const uint32_t crc=firmware_crc32(reinterpret_cast<const uint8_t *>(json.data()),json.size());
    return (sequence==1 && json.size()==6668 && crc==3492098792U) ||
           (sequence==2 && json.size()==6749 && crc==2645856473U);
}

void game_runtime_begin()
{
    mutex=xSemaphoreCreateMutex();
    if (!mutex) {game_screen_set_ready(false);return;}
    cJSON_Hooks hooks={json_allocate,free};cJSON_InitHooks(&hooks);
    game_screen_set_start_handler(start_game);game_screen_set_ready(false);
    game_screen_set_done_handler(done_game);
    storage_available=game_storage_begin(runtime_message);
    if (storage_available) {
        std::string definitions[2];uint32_t sequences[2]={};
        bool valid[2]={game_storage_read(0,sequences[0],definitions[0]),game_storage_read(1,sequences[1],definitions[1])};
        unsigned first=valid[1] && (!valid[0] || sequences[1]-sequences[0]<UINT32_MAX/2U) ? 1:0;
        if (valid[first]) {active_slot=first;saved_sequence=sequences[first];}
        if (!valid[first] || legacy_red_baron(definitions[first],saved_sequence)) {
            definitions[first]=bundled_game;
            valid[first]=true;
            Serial.printf("Bundled Red Baron CRC %08lx\n",static_cast<unsigned long>(
                firmware_crc32(reinterpret_cast<const uint8_t *>(bundled_game),definitions[first].size())));
        }
        for (unsigned attempt=0;attempt<2 && !program;++attempt) {
            const unsigned slot=first^attempt;
            if (!valid[slot]) continue;
            std::unique_ptr<GameProgram> candidate(new(std::nothrow) GameProgram);
            if (!candidate) break;
            candidate->random_bits=random_bits;
            if (candidate->load(definitions[slot].c_str()) && candidate->initialize()) {
                program.swap(candidate);active_slot=slot;saved_sequence=sequences[slot];active_json=definitions[slot];
            } else runtime_message="Saved game validation failed";
        }
        reset_hardware();
    }
    publish();
}

void game_runtime_poll()
{
    if (!mutex) return;
    process_upload();
    const uint32_t now=millis();
    if (program && !program->error.empty()) {ready_to_play=false;runtime_message=program->error;}
    else if (program && ring_available && !configuration_failed) {
        if (now-last_send>=10U) configure_hardware(now);
        if (ready_to_play) program->tick(now);
    } else ready_to_play=false;
    if (now-last_screen>=50U) {update_screen();last_screen=now;}
    if (now-last_status>=250U) {publish();last_status=now;}
}
void game_runtime_ring_ready(bool ready)
{
    ring_available=ready;reset_hardware();publish();
}
void game_runtime_port_reply(uint8_t node,uint8_t port,uint8_t type)
{
    if (program && waiting_port && node==config_port/6+1 && port==config_port%6) {
        waiting_port=false;
        if (type!=expected_type(config_port)) {
            configuration_failed=true;runtime_message="Node could not save its game port type";
            ring_game_notice(runtime_message.c_str());
        } else ++config_port;
    }
}
void game_runtime_sensors(uint8_t node,uint8_t present,uint8_t ready)
{
    if (!program || node<1 || node>4) return;
    const unsigned index=node-1;
    const uint8_t rising=present&~sensor_present[index]&sensor_required[index]&ready;
    if (sensor_seen[index] && ready_to_play) for (unsigned port=0;port<6;++port)
        if (rising&(1U<<port)) program->arrival(index*6+port,millis());
    sensor_present[index]=present;sensor_ready[index]=ready;sensor_seen[index]=true;sensor_last[index]=millis();
}
bool game_runtime_active() {return program && program->error.empty() && program->active();}
bool game_runtime_ready() {return ready_to_play;}

bool game_runtime_submit(const char *json,size_t length,uint32_t &id,std::string &error)
{
    if (!mutex) {error="Game service is unavailable";return false;}
    if (!json || !length || length>32768 || memchr(json,0,length)) {error="Upload must be a JSON game of 1-32768 bytes";return false;}
    xSemaphoreTake(mutex,portMAX_DELAY);
    if (published_active || submitted_json || upload_state=="pending") {
        error=published_active ? "Finish the current game before replacing it":"A game upload is already pending";
        xSemaphoreGive(mutex);return false;
    }
    submitted_json=static_cast<char *>(json_allocate(length+1));
    if (!submitted_json) {error="Not enough memory for upload";xSemaphoreGive(mutex);return false;}
    memcpy(submitted_json,json,length);submitted_json[length]=0;
    id=++request_id;upload_state="pending";upload_message="Validating and saving game";
    xSemaphoreGive(mutex);return true;
}
std::string game_runtime_status()
{
    if (!mutex) return "{\"device\":\"PinballDriver\",\"apiVersion\":1,\"message\":\"Game service unavailable\"}";
    xSemaphoreTake(mutex,portMAX_DELAY);std::string result=status_json;xSemaphoreGive(mutex);return result;
}
std::string game_runtime_definition()
{
    if (!mutex) return "";
    xSemaphoreTake(mutex,portMAX_DELAY);std::string result=active_json;xSemaphoreGive(mutex);return result;
}
