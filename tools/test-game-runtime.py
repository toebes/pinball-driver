"""Exercise actual runtime, storage, and sensor integration with fake flash/ring.
Requires native G++ and .local/game-tests/cJSON.c (matching SDK cJSON 1.7.17).
"""
from pathlib import Path
import subprocess
root=Path(__file__).resolve().parents[1]
work=root/'.local/game-runtime-tests'
work.mkdir(parents=True,exist_ok=True)
(work/'freertos').mkdir(exist_ok=True)
(work/'Arduino.h').write_text(r'''
#pragma once
#include <stdint.h>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <algorithm>
static uint32_t test_now;
static struct { void printf(const char *, ...) {} } Serial;
inline uint32_t millis(){return test_now;}
''')
(work/'lvgl.h').write_text('#pragma once\nstruct lv_obj_t {};struct lv_event_t {};\n')
(work/'esp_heap_caps.h').write_text('#pragma once\n#include <cstdlib>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\ninline void *heap_caps_malloc(size_t n,int){return malloc(n);}\n')
(work/'esp_system.h').write_text('#pragma once\n#include <stdint.h>\ninline uint32_t esp_random(){return 0;}\n')
(work/'freertos/semphr.h').write_text(r'''
#pragma once
#include <mutex>
typedef std::mutex *SemaphoreHandle_t;
#define portMAX_DELAY 0
inline SemaphoreHandle_t xSemaphoreCreateMutex(){return new std::mutex;}
inline void xSemaphoreTake(SemaphoreHandle_t m,int){m->lock();}
inline void xSemaphoreGive(SemaphoreHandle_t m){m->unlock();}
''')
(work/'LittleFS.h').write_text(r'''
#pragma once
#include "Arduino.h"
#include <map>
#include <string>
#include <vector>
#include <memory>
static bool fail_write;
class File {
    std::shared_ptr<std::vector<uint8_t>> data;size_t position=0;
public:
    File(){} File(std::shared_ptr<std::vector<uint8_t>> d):data(d){}
    operator bool()const{return bool(data);}
    size_t size(){return data ? data->size():0;}
    size_t read(uint8_t *out,size_t n){if(!data)return 0;n=std::min(n,data->size()-position);memcpy(out,data->data()+position,n);position+=n;return n;}
    size_t write(const uint8_t *in,size_t n){if(!data)return 0;if(fail_write)n=std::min(n,size_t(5));data->insert(data->end(),in,in+n);position+=n;return n;}
    void flush(){} void close(){data.reset();}
};
struct FakeFS {
    bool mounted=true;int formats=0;
    std::map<std::string,std::shared_ptr<std::vector<uint8_t>>> files;
    bool begin(bool){return mounted;}
    bool format(){++formats;mounted=true;files.clear();return true;}
    File open(const char *name,const char *mode){
        if(*mode=='w'){auto data=std::make_shared<std::vector<uint8_t>>();files[name]=data;return File(data);}
        auto found=files.find(name);return found==files.end() ? File():File(found->second);
    }
    bool exists(const char *path){return files.count(path);}
    bool remove(const char *path){return files.erase(path);}
    bool rename(const char *from,const char *to){if(!exists(from))return false;files[to]=files[from];files.erase(from);return true;}
};
static FakeFS LittleFS;
''')
(work/'esp_partition.h').write_text(r'''
#pragma once
#include <vector>
#define ESP_PARTITION_TYPE_DATA 1
#define ESP_PARTITION_SUBTYPE_DATA_SPIFFS 1
#define ESP_OK 0
struct esp_partition_t {size_t size;};
static std::vector<uint8_t> partition_data(1024,255);
inline const esp_partition_t *esp_partition_find_first(int,int,const char *){static esp_partition_t p={1024};return &p;}
inline int esp_partition_read(const esp_partition_t *,size_t offset,void *out,size_t n){memcpy(out,partition_data.data()+offset,n);return 0;}
''')
harness=r'''
#include <cassert>
#include <fstream>
#include <sstream>
#include "game_runtime.cpp"
#include "game_storage.cpp"
static bool ui_active,ui_ready;
static uint64_t ui_score;
static void (*start_callback)();
static void (*done_callback)();
void game_screen_set_done_handler(void (*handler)()){done_callback=handler;}
static std::vector<std::vector<uint8_t>> frames;
void game_screen_set_start_handler(void (*handler)()){start_callback=handler;}
void game_screen_set_ready(bool v){ui_ready=v;}
void game_screen_set_active(bool v){ui_active=v;}
void game_screen_set_values(uint64_t s,uint64_t,uint64_t,bool,bool){ui_score=s;}
bool ring_game_send(const uint8_t *frame,size_t size){
    assert(ring_crc16(frame,size-2)==((unsigned(frame[size-2])<<8)|frame[size-1]));
    frames.emplace_back(frame,frame+size);return true;
}
void ring_game_notice(const char *){}
static void reboot(){
    program.reset();active_json.clear();active_slot=1;saved_sequence=0;ring_available=false;ready_to_play=false;
    submitted_json=nullptr;upload_state="idle";request_id=0;published_active=false;
    delete mutex;mutex=nullptr;game_runtime_begin();
}
static void bring_up(){
    game_runtime_ring_ready(true);
    for(unsigned i=0;i<100 && config_port<24;++i){
        test_now+=20;game_runtime_poll();
        if(waiting_port)game_runtime_port_reply(config_port/6+1,config_port%6,expected_type(config_port));
    }
    assert(config_port==24);
    for(unsigned node=1;node<=4;++node)game_runtime_sensors(node,0,63);
    test_now+=60;game_runtime_poll();assert(ready_to_play && ui_ready);
}
int main(int argc,char **argv){
    assert(argc==2);std::ifstream input(argv[1]);std::ostringstream text;text<<input.rdbuf();const std::string json=text.str();
    std::string error;LittleFS.mounted=false;partition_data[0]=1;
    assert(!game_storage_begin(error) && LittleFS.formats==0);
    partition_data[0]=255;error.clear();assert(game_storage_begin(error) && LittleFS.formats==1);
    game_runtime_begin();assert(program && !ui_ready && active_json==bundled_game);
    assert(program->hardware.size()==13 && program->hardware[0].port==0);
    uint32_t id;assert(game_runtime_submit(json.c_str(),json.size(),id,error));game_runtime_poll();
    assert(program && upload_state=="saved" && game_runtime_definition()==json);
    bring_up();start_callback();assert(program->active() && ui_active);
    assert(!game_runtime_submit(json.c_str(),json.size(),id,error));
    const int spinner=program->object_index("LeftPropeller");unsigned spinner_port=24;
    for(const auto &b:program->hardware)if(b.object==spinner)spinner_port=b.port;
    assert(spinner_port<24);const unsigned node=spinner_port/6+1,bit=1U<<(spinner_port%6);
    game_runtime_sensors(node,bit,63);const int64_t first_score=program->value("ScoreCounter");
    assert(first_score>0);game_runtime_sensors(node,bit,63);assert(program->value("ScoreCounter")==first_score);
    game_runtime_sensors(node,0,63);game_runtime_sensors(node,bit,63);assert(program->value("ScoreCounter")==first_score);
    test_now+=99;game_runtime_sensors(node,0,63);game_runtime_sensors(node,bit,63);
    assert(program->value("ScoreCounter")==first_score);
    test_now+=1;game_runtime_sensors(node,bit,63);assert(program->value("ScoreCounter")==first_score);
    game_runtime_sensors(node,0,63);game_runtime_sensors(node,bit,63);assert(program->value("ScoreCounter")==2*first_score);
    const auto set_value=[](const char *name,int value){program->objects[program->object_index(name)].value=value;};
    set_value("BonusCounter",3000);set_value("BonusDoubler",1);set_value("ShootAgain",1);
    done_callback();
    assert(!program->active() && !ui_active && !published_active && program->error.empty());
    assert(program->value("ScoreCounter")==2*first_score+6000 && !program->value("BonusCounter"));
    assert(!program->value("ShootAgain") && !program->value("BonusDoubler"));
    start_callback();set_value("BallCounter",5);set_value("BonusCounter",2000);
    for(const auto &b:program->hardware)if(b.object==program->object_index("BallDrain"))program->arrival(b.port);
    assert(program->active() && program->value("BonusCounter")==2000);
    done_callback();done_callback();
    assert(!ui_active && program->value("ScoreCounter")==2000 && program->value("BallCounter")==6);
    const std::string original=game_runtime_definition();
    assert(game_runtime_submit("{bad}",5,id,error));game_runtime_poll();assert(upload_state=="error" && active_json==original);
    fail_write=true;assert(game_runtime_submit(json.c_str(),json.size(),id,error));game_runtime_poll();
    assert(upload_state=="error" && active_json==original);fail_write=false;
    assert(game_runtime_submit(json.c_str(),json.size(),id,error));game_runtime_poll();assert(upload_state=="saved");
    const unsigned newer=active_slot;const uint32_t sequence=saved_sequence;
    (*LittleFS.files[slot_path(newer)])[sizeof(Record)]^=1;
    reboot();assert(program && saved_sequence==sequence-1 && active_json==json && !program->active());
    bring_up();
    game_runtime_sensors(1,1U<<3,63);start_callback();
    game_runtime_sensors(1,1U<<3,63);assert(program->value("ScoreCounter")==0);
    game_runtime_sensors(1,0,63);game_runtime_sensors(1,1U<<3,63);assert(program->value("ScoreCounter")==1000);
    test_now+=2000;game_runtime_poll();assert(!ready_to_play && !ui_ready);
    puts("PASS: preserve foreign filesystem, blank initialization, validated save/load, active-game rejection, per-port rearming, bad JSON/write rollback, CRC fallback, startup initialization, ball-at-boot suppression, lost sensor stream");
}
'''
(work/'runtime-test.cpp').write_text(harness)
cjson=root/'.local/game-tests'
exe=work/'runtime-test.exe'
subprocess.run(['g++','-std=c++11','-DCJSON_HIDE_SYMBOLS','-I',str(work),'-I',str(root/'firmware/esp32/src'),
    '-I',str(root/'shared/protocol'),'-I',str(cjson),str(work/'runtime-test.cpp'),str(root/'firmware/esp32/src/game_program.cpp'),
    str(root/'firmware/esp32/src/web_assets.cpp'),str(cjson/'cJSON.o'),'-o',str(exe)],check=True)
subprocess.run([str(exe),str(root.parent/'PinballEditor/public/red-baron.game.json')],check=True)
