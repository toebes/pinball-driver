"""Run after test-wifi-setup.py to reuse the Arduino, LVGL and Wi-Fi host mocks."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
work = root / '.local/ota-tests'
work.mkdir(parents=True, exist_ok=True)
wifi = root / '.local/wifi-tests'
if not (wifi / 'Arduino.h').exists():
    subprocess.run(['py',str(root / 'tools/test-wifi-setup.py')],check=True)
(work / 'Arduino.h').write_text((wifi / 'Arduino.h').read_text().replace(
    'using std::string::string;', '''using std::string::string;
    String(uint32_t n):std::string(std::to_string(n)) {}
    long toInt() {return std::stol(*this);}'''))
for name in ('WiFi.h','lvgl.h'):
    (work / name).write_text((wifi / name).read_text())
(work / 'esp_image_format.h').write_text('')
(work / 'esp_ota_ops.h').write_text(r'''
#include <cassert>
enum {ESP_OK, ESP_IMAGE_VERIFY, OTA_WITH_SEQUENTIAL_WRITES, ESP_OTA_IMG_PENDING_VERIFY};
using esp_ota_img_states_t=int;
using esp_ota_handle_t=unsigned;
using esp_err_t=int;
struct esp_image_header_t {char buf[24];};
struct esp_image_segment_header_t {char buf[8];};
struct esp_app_desc_t {char buf[256];};
struct esp_partition_t {unsigned address,size;};
using esp_partition_pos_t=esp_partition_t;
struct esp_image_metadata_t {size_t image_len;};
static esp_partition_t current{0x10000,0x300000}, next{0x400000,0x300000};
static size_t written;
static int begins, boots, aborts, confirmed, invalid;
static esp_partition_t *esp_ota_get_running_partition(){return &current;}
static esp_partition_t *esp_ota_get_next_update_partition(void *){return &next;}
static int esp_ota_begin(const esp_partition_t *p,int,unsigned *h){
    assert(p==&next);++begins;*h=1;written=0;return 0;
}
static void esp_ota_abort(unsigned){++aborts;}
static int esp_ota_write(unsigned,const void *,size_t n){written+=n;return 0;}
static int esp_ota_end(unsigned){return invalid;}
static int esp_image_verify(int,const esp_partition_pos_t *,esp_image_metadata_t *m){m->image_len=written;return 0;}
static int esp_ota_set_boot_partition(const esp_partition_t *p){assert(p==&next);++boots;return 0;}
static int esp_ota_get_state_partition(const esp_partition_t *,int *s){*s=ESP_OTA_IMG_PENDING_VERIFY;return 0;}
static int esp_ota_mark_app_valid_cancel_rollback(){++confirmed;return 0;}
static void esp_ota_mark_app_invalid_rollback_and_reboot(){assert(false);}
static unsigned esp_random(){return 42;}
struct MockESP {int restarts=0;void restart(){++restarts;}} ESP;
#define lv_scr_act() nullptr
#define lv_obj_set_style_text_align(...) ((void)0)
''')
(work / 'WebServer.h').write_text(r'''
#include "WiFi.h"
enum HTTPMethod {HTTP_GET, HTTP_POST};
enum RawStatus {RAW_START,RAW_WRITE,RAW_ABORTED,RAW_END};
struct HTTPRaw {RawStatus status;size_t currentSize,totalSize;unsigned char buf[1436];};
class WebServer;
struct RequestHandler {
    virtual bool canHandle(HTTPMethod,String)=0;
    virtual bool canRaw(String)=0;
    virtual void raw(WebServer &,String,HTTPRaw &)=0;
    virtual bool handle(WebServer &,HTTPMethod,String)=0;
};
struct WebServer {
    int status=0;
    std::string body;
    WiFiClient client(){WiFiClient c;c.input=body;return c;}
    int clientContentLength(){return length.toInt();}
    String pin="10000042",origin="http://host",length="1600";
    String hostHeader(){return "host";}
    String header(String k){
        if(k=="Origin")return origin;
        if(k=="Content-Length")return length;
        if(k=="Content-Type")return "application/octet-stream";
        return pin;
    }
    void send(int code,const char *,const char *){status=code;}
    void sendHeader(const char *,const char *){}
    void send_P(int,const char *,const char *,size_t){}
    void addHandler(RequestHandler *){}
    template<class F>void on(const char *,HTTPMethod,F){}
};
''')
(work / 'test.cpp').write_text(r'''
#include "coordinator_ota.cpp"
int main(){
    WebServer server;
    FirmwareUpload upload;
    WiFi.mode(WIFI_AP);coordinator_ota_open();
    assert(message->text.find("192.168.4.1/update")!=std::string::npos);
    close_panel(nullptr);WiFi.mode(WIFI_STA);WiFi.link=WL_CONNECTED;
    HTTPRaw data={};
    auto start=[&](){
        data={};data.status=RAW_START;upload.raw(server,"/update",data);
        assert(data.totalSize==1600);
    };
    auto finish=[&](){
        data.status=RAW_END;upload.raw(server,"/update",data);
        upload.handle(server,HTTP_POST,"/update");
    };
    server.body.assign(1600,0);
    coordinator_ota_poll();
    start();finish();assert(server.status==403 && !begins);
    coordinator_ota_open();server.pin="12345678";start();finish();assert(!begins);
    server.pin="10000042";server.origin="http://other";start();finish();assert(!begins);
    server.origin="http://host";test_now=120000;coordinator_ota_poll();assert(confirmed==1);
    start();finish();assert(!begins);
    coordinator_ota_open();close_panel(nullptr);start();finish();assert(!begins);
    coordinator_ota_open();start();finish();assert(!begins && state==failed);
    server.body[0]=char(0xe9);server.body[23]=1;memcpy(&server.body[288],&identity,sizeof identity);
    server.body.resize(1500);
    coordinator_ota_open();start();finish();assert(aborts==1 && !boots && written==1436);
    server.body.resize(1600);
    coordinator_ota_open();start();data.status=RAW_ABORTED;upload.raw(server,"/update",data);
    assert(aborts==2 && !boots);
    invalid=1;coordinator_ota_open();start();finish();assert(!boots && server.status!=200);
    invalid=0;coordinator_ota_open();start();close_panel(nullptr);assert(state==writing);
    finish();assert(boots==1 && server.status==200 && state==restarting && written==1600);
    coordinator_ota_poll();test_now+=1000;coordinator_ota_poll();assert(ESP.restarts==1);
    puts("PASS: OTA authorization, expiry, cancel, wrong image, abort, truncation, validation, boot selection, reboot and confirmation");
}
''')
exe = work / 'ota-test.exe'
subprocess.run(['g++','-std=c++11','-I',str(work),'-I',str(root / 'firmware/esp32/src'),
                str(work / 'test.cpp'),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)
