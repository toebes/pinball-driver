"""Host-test real Wi-Fi callbacks/polling with mock radio, storage and LVGL.

Run: python tools/test-wifi-setup.py (native G++ required, no network access).
"""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
work = root / '.local/wifi-tests'
work.mkdir(parents=True, exist_ok=True)
(work / 'Arduino.h').write_text(r'''
#pragma once
#include <stdint.h>
#include <cstring>
#include <string>
#include <algorithm>
#include <cstdio>
#include <cstdarg>
class String : public std::string {
public:
    using std::string::string;
    String(const std::string &s):std::string(s) {}
    void replace(char a,char b) { std::replace(begin(),end(),a,b); }
};
static uint32_t test_now;
inline uint32_t millis() { return test_now; }
inline size_t strlcpy(char *d,const char *s,size_t n) { size_t l=strlen(s); if(n){memcpy(d,s,std::min(l,n-1));d[std::min(l,n-1)]=0;}return l; }
struct SerialMock { std::string log; void printf(const char *f,...) {char b[512];va_list a;va_start(a,f);vsnprintf(b,sizeof b,f,a);va_end(a);log+=b;} };
static SerialMock Serial;
enum { pdPASS=1 };
#define pdMS_TO_TICKS(x) (x)
inline void vTaskDelay(int) {}
inline int xTaskCreatePinnedToCore(void (*)(void *),const char *,int,void *,int,void *,int) {return pdPASS;}
''')
(work / 'lvgl.h').write_text(r'''
#pragma once
#include "Arduino.h"
struct lv_obj_t {std::string text;unsigned selected=0;bool secret=true;};
struct lv_event_t {};
typedef void (*lv_event_cb_t)(lv_event_t *);
enum {LV_EVENT_CLICKED,LV_EVENT_VALUE_CHANGED,LV_EVENT_FOCUSED,LV_EVENT_READY,
LV_EVENT_CANCEL,LV_OBJ_FLAG_HIDDEN,LV_OBJ_FLAG_SCROLLABLE,LV_ALIGN_BOTTOM_MID};
inline lv_obj_t *lv_obj_create(lv_obj_t *) {return new lv_obj_t;}
inline lv_obj_t *lv_btn_create(lv_obj_t *p) {return lv_obj_create(p);}
inline lv_obj_t *lv_label_create(lv_obj_t *p) {return lv_obj_create(p);}
inline lv_obj_t *lv_dropdown_create(lv_obj_t *p) {return lv_obj_create(p);}
inline lv_obj_t *lv_textarea_create(lv_obj_t *p) {return lv_obj_create(p);}
inline lv_obj_t *lv_keyboard_create(lv_obj_t *p) {return lv_obj_create(p);}
inline void lv_label_set_text(lv_obj_t *o,const char *s) {o->text=s;}
inline void lv_label_set_text_fmt(lv_obj_t *o,const char *f,...) {char b[1024];va_list a;va_start(a,f);vsnprintf(b,sizeof b,f,a);va_end(a);o->text=b;}
inline void lv_dropdown_set_options(lv_obj_t *o,const char *s) {o->text=s;o->selected=0;}
inline unsigned lv_dropdown_get_selected(lv_obj_t *o) {return o->selected;}
inline void lv_dropdown_set_selected(lv_obj_t *o,unsigned s) {o->selected=s;}
inline void lv_textarea_set_text(lv_obj_t *o,const char *s) {o->text=s;}
inline const char *lv_textarea_get_text(lv_obj_t *o) {return o->text.c_str();}
inline bool lv_textarea_get_password_mode(lv_obj_t *o) {return o->secret;}
inline void lv_textarea_set_password_mode(lv_obj_t *o,bool b) {o->secret=b;}
#define lv_obj_set_pos(...) ((void)0)
#define lv_obj_set_size(...) ((void)0)
#define lv_obj_set_width(...) ((void)0)
#define lv_obj_add_event_cb(...) ((void)0)
#define lv_obj_clear_flag(...) ((void)0)
#define lv_obj_add_flag(...) ((void)0)
#define lv_obj_center(...) ((void)0)
#define lv_obj_align(...) ((void)0)
#define lv_scr_load(...) ((void)0)
#define lv_textarea_set_one_line(...) ((void)0)
#define lv_textarea_set_max_length(...) ((void)0)
#define lv_textarea_set_placeholder_text(...) ((void)0)
#define lv_keyboard_set_textarea(...) ((void)0)
''')
(work / 'Preferences.h').write_text(r'''
#pragma once
#include "Arduino.h"
#include <vector>
static std::vector<uint8_t> stored;
static bool fail_save;
struct Preferences {
bool begin(const char *,bool) {return true;}
size_t getBytesLength(const char *) {return stored.size();}
size_t getBytes(const char *,void *p,size_t n) {memcpy(p,stored.data(),n);return n;}
size_t putBytes(const char *,const void *p,size_t n) {if(fail_save)return 0;stored.assign((const uint8_t *)p,(const uint8_t *)p+n);return n;}
bool isKey(const char *) {return !stored.empty();}
bool remove(const char *) {stored.clear();return true;}
};
''')
(work / 'WiFi.h').write_text(r'''
#pragma once
#include "Arduino.h"
#include <vector>
enum {WL_CONNECTED=3,WL_DISCONNECTED=6,WIFI_SCAN_RUNNING=-1,WIFI_SCAN_FAILED=-2,WIFI_STA=1,WIFI_AUTH_OPEN=0};
struct IPAddress {String toString() {return "192.168.1.23";}};
struct MockWifi {
int link=WL_DISCONNECTED,calls=0,scan_result=-1,selected_mode=0;
String ssid;
std::vector<String> found;
int status() {return link;}
void disconnect(bool,bool) {link=WL_DISCONNECTED;}
void begin(const char *s,const char *) {ssid=s;++calls;}
String SSID() {return ssid;}
String SSID(int i) {return found[i];}
IPAddress localIP() {return {};}
int scanNetworks(bool,bool) {return WIFI_SCAN_RUNNING;}
int scanComplete() {return scan_result;}
void scanDelete() {}
int encryptionType(int) {return 1;}
void persistent(bool) {}
void mode(int v) {selected_mode=v;}
void setHostname(const char *) {}
void setAutoReconnect(bool) {}
void setMinSecurity(int) {}
};
static MockWifi WiFi;
''')
(work / 'WebServer.h').write_text(r'''
#pragma once
#include "Arduino.h"
#include <functional>
enum {HTTP_GET=1,HTTP_POST=2};
struct WebServer {
int request_method=HTTP_GET,code=0;
String request_path="/",match;
size_t bytes=0;
WebServer(int) {}
void collectHeaders(const char **,int) {}
void onNotFound(std::function<void()>){ }
int method() {return request_method;}
String uri() {return request_path;}
String header(const char *) {return match;}
void sendHeader(const char *,const char *) {}
void send(int c,const char * = nullptr,const char * = nullptr) {code=c;bytes=0;}
void send_P(int c,const char *,const char *,size_t n) {code=c;bytes=n;}
void begin() {}
void handleClient() {}
void stop() {}
};
''')
source = (root / 'firmware/esp32/src/wifi_setup.cpp').read_text()
start = source.index('    server.onNotFound([]() {') + len('    server.onNotFound([]() {')
end = source.index('    });', start)
handler = '\nstatic void serve_test_request() {\n' + source[start:end] + '\n}\n'
tests = r'''
#include <cassert>
#include "wifi_setup.cpp"
int main()
{
    WifiSettings bad; memset(&bad,255,sizeof bad);bad.magic=wifi_settings_magic;
    assert(!wifi_settings_valid(bad));
    assert(wifi_password_valid("") && wifi_password_valid("password123"));
    assert(!wifi_password_valid("short"));
    assert(wifi_password_valid(std::string(64,'a').c_str()));
    assert(!wifi_password_valid(std::string(64,'z').c_str()));
    lv_obj_t configuration;
    wifi_setup_begin(&configuration);
    assert(WiFi.selected_mode == WIFI_STA && WiFi.calls == 0);
    WiFi.found={"Home\nNet","Home\nNet","Other",""};
    scan_networks(nullptr); assert(scanning);
    WiFi.scan_result=4; wifi_setup_poll();
    assert(!scanning && network_count == 2 && strcmp(ssids[0],"Home\nNet") == 0);
    assert(networks->text.find("Home Net") != std::string::npos);
    lv_textarea_set_text(password_field,"password123");
    connect_network(nullptr); assert(connecting && stored.empty());
    WiFi.link=WL_CONNECTED; wifi_setup_poll();
    assert(!connecting && wifi_settings_valid(saved_settings) && !stored.empty());
    const auto good=stored;
    assert(Serial.log.find("password123") == std::string::npos);
    WiFi.link=WL_DISCONNECTED; wifi_setup_poll();
    int calls=WiFi.calls;
    test_now=29999;wifi_setup_poll();assert(WiFi.calls == calls);
    test_now=30000;wifi_setup_poll();assert(WiFi.calls == calls+1);
    lv_dropdown_set_selected(networks,1);lv_textarea_set_text(password_field,"wrongpass");
    connect_network(nullptr);test_now+=30000;wifi_setup_poll();
    assert(!connecting && stored == good);
    test_now+=30000;wifi_setup_poll();assert(WiFi.ssid == "Home\nNet");
    forget_network(nullptr);assert(stored.empty() && !wifi_settings_valid(saved_settings));
    calls=WiFi.calls;test_now+=60000;wifi_setup_poll();assert(WiFi.calls == calls);
    stored=good;saved_settings={};connecting=false;was_connected=false;
    wifi_setup_begin(&configuration);assert(connecting && WiFi.ssid == "Home\nNet");
    lv_dropdown_set_selected(networks,0);lv_textarea_set_text(password_field,"newpassword");
    fail_save=true;connect_network(nullptr);WiFi.link=WL_CONNECTED;wifi_setup_poll();
    assert(save_failed && stored == good);
    server.request_path="/";serve_test_request();assert(server.code == 200 && server.bytes > 0);
    server.match=web_assets[0].etag;server.request_path=web_assets[0].path;
    serve_test_request();assert(server.code == 304);
    server.match="";server.request_path="/../password";
    serve_test_request();assert(server.code == 404);
    server.request_method=HTTP_POST;serve_test_request();assert(server.code == 405);
    puts("PASS: validation, scan/dedup, save after connection, reconnect timing, bad-password fallback, forget, saved startup, storage failure, HTTP assets/cache/404/405");
}
'''
harness = work / 'wifi-test.cpp'
# Include actual UI/state-machine code, and extract its real request callback for direct tests.
tests = tests.replace('int main()', handler + '\nint main()')
harness.write_text(tests)
executable = work / 'wifi-test.exe'
subprocess.run(['g++','-std=c++11','-I',str(work),'-I',str(root / 'firmware/esp32/src'),
                str(harness),str(root / 'firmware/esp32/src/web_assets.cpp'),'-o',str(executable)],check=True)
subprocess.run([str(executable)],check=True)
