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
    bool startsWith(const char *prefix) { return compare(0,strlen(prefix),prefix)==0; }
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
(work / 'ping').mkdir(exist_ok=True)
(work / 'ping/ping_sock.h').write_text(r'''
using esp_ping_handle_t=void *;
enum {ESP_OK, ESP_PING_PROF_REPLY};
struct esp_ping_config_t {int count,timeout_ms,target_addr;};
#define ESP_PING_DEFAULT_CONFIG() {}
struct esp_ping_callbacks_t {void (*on_ping_end)(void *,void *);};
static esp_ping_callbacks_t callbacks_mock;
inline void ipaddr_aton(const char *,int *){}
inline int esp_ping_new_session(esp_ping_config_t *,esp_ping_callbacks_t *cb,void **h){
    callbacks_mock=*cb; *h=&callbacks_mock; return ESP_OK;
}
inline int esp_ping_start(void *){return ESP_OK;}
inline void esp_ping_delete_session(void *){}
inline void esp_ping_get_profile(void *,int,uint32_t *n,size_t){*n=3;}
''')
(work / 'WiFi.h').write_text(r'''
#pragma once
#include "Arduino.h"
#include <vector>
enum {WL_CONNECTED=3,WL_DISCONNECTED=6,WIFI_SCAN_RUNNING=-1,WIFI_SCAN_FAILED=-2,WIFI_STA=1,WIFI_AUTH_OPEN=0};
enum {WIFI_AP=2};
enum arduino_event_id_t {ARDUINO_EVENT_WIFI_AP_STACONNECTED, ARDUINO_EVENT_WIFI_AP_STADISCONNECTED,
                         ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED, ARDUINO_EVENT_WIFI_STA_CONNECTED};
struct IPAddress {
    String value;
    IPAddress(const char *s):value(s){}
    IPAddress(int a,int b,int c,int d){
        char ip[32];snprintf(ip,sizeof ip,"%d.%d.%d.%d",a,b,c,d);value=ip;
    }
    String toString() {return value;}
    bool operator==(const IPAddress &other)const{return value==other.value;}
};
struct WiFiClient {
    std::string input,output;
    bool short_write=false;
    operator bool(){return connected();}
    bool connected(){return !input.empty();}
    int available(){return input.size();}
    int read(uint8_t *buf,size_t n){
        n=std::min(n,input.size());memcpy(buf,input.data(),n);input.erase(0,n);return n;
    }
    size_t write(const uint8_t *buf,size_t n){
        if(short_write)--n;
        output.assign(reinterpret_cast<const char *>(buf),n);return n;
    }
    void stop(){}
};
struct WiFiServer {
    WiFiServer(IPAddress,int,int){}
    void begin(){}
    void end(){}
    void setNoDelay(bool){}
    operator bool(){return true;}
    WiFiClient available(){return WiFiClient();}
};
struct MockWifi {
int link=WL_DISCONNECTED,calls=0,scan_result=-1,selected_mode=0;
String ssid;
std::vector<String> found;
int status() {return link;}
void disconnect(bool,bool) {link=WL_DISCONNECTED;}
void begin(const char *s,const char *) {ssid=s;++calls;}
String SSID() {return ssid;}
String SSID(int i) {return found[i];}
IPAddress localIP() {return {"192.168.1.23"};}
IPAddress softAPIP() {return {"192.168.4.1"};}
IPAddress gatewayIP() {return {"192.168.1.1"};}
IPAddress subnetMask() {return {"255.255.255.0"};}
String macAddress(){return "client";}
String softAPmacAddress(){return "access point";}
int softAPgetStationNum(){return 1;}
bool ap_ok=true;
void (*event)(arduino_event_id_t)=nullptr;
void onEvent(void (*cb)(arduino_event_id_t)){event=cb;}
bool softAP(const char *name,const char *pass,int channel){
    return ap_ok && !strcmp(name,"PinballTest") && !pass && channel==1;
}
bool config_ok=true;
bool softAPConfig(IPAddress ip,IPAddress gateway,IPAddress mask){
    return config_ok && ip==softAPIP() && gateway==ip && mask==subnetMask();
}
int getMode(){return selected_mode;}
int channel(int){return 6;}
int scanNetworks(bool,bool) {return WIFI_SCAN_RUNNING;}
int scanComplete() {return scan_result;}
void scanDelete() {}
int encryptionType(int) {return 1;}
void persistent(bool) {}
bool mode(int v) {selected_mode=v;return true;}
void setHostname(const char *) {}
void setAutoReconnect(bool) {}
bool sleep_enabled=true;
bool setSleep(bool enabled){sleep_enabled=enabled;return true;}
int RSSI(int=-1){return -54;}
void setMinSecurity(int) {}
};
static MockWifi WiFi;
''')
(work / 'WebServer.h').write_text(r'''
#pragma once
#include "Arduino.h"
#include <functional>
enum {HTTP_GET=1,HTTP_POST=2};
using HTTPMethod=int;
struct RequestHandler {virtual bool canHandle(int,String){return false;}};
struct WebServer {
bool _server=true;
bool ota=false,short_write=false;
int headers=0;
std::function<void()> fallback,upload,health;
virtual size_t _currentClientWrite(const char *,size_t size){return short_write ? 0 : size;}
void addHandler(RequestHandler *){}
virtual size_t _currentClientWrite_P(const char *,size_t size){return size;}
int request_method=HTTP_GET,code=0;
String request_path="/",match,request_content_type="application/json",request_origin,request_body="{}",response_body;
size_t bytes=0;
WebServer(int) {}
void collectHeaders(const char **,int n) {headers=n;}
void onNotFound(std::function<void()> fn){fallback=fn;}
void on(const char *path,int method,std::function<void()> fn) {
    if(String(path)=="/health")health=fn;
    if(String(path)=="/api/game" && method==HTTP_POST)upload=fn;
}
int method() {return request_method;}
String uri() {return request_path;}
String header(const char *key) {return strcmp(key,"Content-Type")==0 ? request_content_type : strcmp(key,"Origin")==0 ? request_origin : match;}
String hostHeader() {return "192.168.1.23";}
String arg(const char *) {return request_body;}
void sendHeader(const char *,const char *) {}
void send(int c,const char * = nullptr,const char *body = nullptr) {
    code=c;bytes=0;response_body=body ? body : "";
    if(body)_currentClientWrite(body,strlen(body));
}
void send_P(int c,const char *,const char *,size_t n) {code=c;bytes=n;}
void begin() {}
void handleClient() {}
void stop() {}
};
''')
tests = r'''
#include <cassert>
#include "wifi_setup.cpp"
void coordinator_ota_routes(WebServer &s) {s.ota=true;}
static bool accept_upload=true;
static std::string uploaded_body;
bool game_runtime_submit(const char *body,size_t length,uint32_t &id,std::string &error) {
    if(!accept_upload){error="A game upload is already pending";return false;}
    uploaded_body.assign(body,length);id=7;return true;
}
std::string game_runtime_status() {return "{}";}
std::string game_runtime_definition() {return "";}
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
    EditorServer server, diagnostic;
    configure_server(server,true);configure_server(diagnostic,false);
    assert(server.ota && server.headers==5 && !diagnostic.ota && diagnostic.headers==3);
    toggle_routes(nullptr);assert(!wifi_ota_enabled());
    diagnostic.health();assert(diagnostic.response_body=="PinballDriver OK" && health_hits==1 && health_sent==1);
    diagnostic.short_write=true;diagnostic.health();assert(health_hits==2 && health_sent==1);
    toggle_routes(nullptr);assert(wifi_ota_enabled());
    server.health();assert(server.response_body=="PinballDriver OK" && health_hits==3 && health_sent==2);
    auto serve_test_request=server.fallback;
    auto serve_test_upload=server.upload;
    assert(!WiFi.sleep_enabled);
    assert(WiFi.selected_mode == WIFI_STA && WiFi.calls == 0);
    WiFi.found={"Home\nNet","Home\nNet","Other",""};
    scan_networks(nullptr); assert(scanning);
    WiFi.scan_result=4; wifi_setup_poll();
    assert(!scanning && network_count == 2 && strcmp(ssids[0],"Home\nNet") == 0);
    assert(networks->text.find("Home Net") != std::string::npos);
    assert(networks->text.find("ch 6  -54 dBm") != std::string::npos);
    assert(scan_label->text.find("4 access points, 2 network names") != std::string::npos);
    lv_textarea_set_text(password_field,"password123");
    connect_network(nullptr); assert(connecting && stored.empty());
    WiFi.link=WL_CONNECTED; wifi_setup_poll();
    assert(status_label->text.find("-54 dBm")!=std::string::npos);
    web_running=true;last_web_poll=test_now;test_now+=5001;refresh_status();
    assert(status_label->text.find("web task busy")!=std::string::npos);
    last_web_poll=test_now;refresh_status();
    assert(status_label->text.find("web task busy")==std::string::npos);
    test_now-=5001;
    assert(!connecting && wifi_settings_valid(saved_settings) && !stored.empty());
    const auto good=stored;
    ping_gateway(nullptr);assert(gateway_replies==-2);
    callbacks_mock.on_ping_end(nullptr,nullptr);refresh_status();
    assert(details_label->text.find("3/3 replies")!=std::string::npos);
    RequestCounter counter;
    assert(!counter.canHandle(HTTP_GET,"/health") && requests==1);
    toggle_direct(nullptr);
    assert(direct && WiFi.selected_mode==WIFI_AP && stored==good);
    WiFiClient probe;
    probe_client(probe);
    assert(probe_connections==1 && probe_data==0 && probe_sent==0);
    probe.input="GET / HTTP/1.1\r\n";
    probe_client(probe);
    assert(probe_connections==2 && probe_data==1 && probe_sent==0);
    probe.input=std::string(254,'x')+"\r\n\r\n";
    probe_client(probe);
    assert(probe_connections==3 && probe_data==2 && probe_sent==1);
    assert(probe.output.find("Content-Length: 11\r\n")!=std::string::npos);
    assert(probe.output.substr(probe.output.find("\r\n\r\n")+4)=="TCP 8080 OK");
    probe.short_write=true;probe.input="GET / HTTP/1.1\r\nHost: test\r\n\r\n";
    probe_client(probe);
    assert(probe_connections==4 && probe_data==3 && probe_sent==1);
    refresh_status();assert(details_label->text.find("TCP 4   Data 3   Sent 1")!=std::string::npos);
    assert(status_label->text.find("192.168.4.1")!=std::string::npos);
    assert(status_label->text.find("Join PinballTest")!=std::string::npos);
    assert(status_label->text.find("no password")!=std::string::npos);
    WiFi.event(ARDUINO_EVENT_WIFI_STA_CONNECTED);
    WiFi.event(ARDUINO_EVENT_WIFI_AP_STACONNECTED);
    WiFi.event(ARDUINO_EVENT_WIFI_AP_STADISCONNECTED);
    refresh_status();
    assert(scan_label->text.find("Joins 1   Disconnects 1   DHCP 0")!=std::string::npos);
    WiFi.event(ARDUINO_EVENT_WIFI_AP_STACONNECTED);
    WiFi.event(ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED);
    refresh_status();
    assert(scan_label->text.find("Joins 2   Disconnects 1   DHCP 1")!=std::string::npos);
    const int before=WiFi.calls;test_now+=31000;wifi_setup_poll();back(nullptr);
    assert(direct && WiFi.calls==before && details_label->text.find("Clients 1")!=std::string::npos);
    test_now-=31000;toggle_direct(nullptr);
    assert(!direct && connecting && WiFi.selected_mode==WIFI_STA && stored==good);
    toggle_direct(nullptr);assert(direct && status_label->text.find("PinballTest")!=std::string::npos);
    toggle_direct(nullptr);assert(!direct && stored==good);
    WiFi.config_ok=false;toggle_direct(nullptr);assert(!direct && connecting && stored==good);
    WiFi.config_ok=true;
    WiFi.ap_ok=false;toggle_direct(nullptr);assert(!direct && connecting && stored==good);
    WiFi.link=WL_CONNECTED;wifi_setup_poll();
    scan_networks(nullptr);WiFi.scan_result=WIFI_SCAN_FAILED;wifi_setup_poll();refresh_status();
    assert(scan_label->text.find("Scan failed")!=std::string::npos);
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
    server.request_content_type="text/plain";serve_test_upload();assert(server.code==403);
    server.request_content_type="application/json";server.request_origin="http://unrelated.example";
    serve_test_upload();assert(server.code==403);
    server.request_origin="http://192.168.1.23";serve_test_upload();
    assert(server.code==202 && uploaded_body=="{}" && server.response_body.find("requestId")!=std::string::npos);
    accept_upload=false;serve_test_upload();assert(server.code==409);
    puts("PASS: validation, scan/dedup, save after connection, reconnect timing, bad-password fallback, forget, saved startup, storage failure, HTTP assets/cache/404/405");
}
'''
harness = work / 'wifi-test.cpp'
harness.write_text(tests)
executable = work / 'wifi-test.exe'
subprocess.run(['g++','-std=c++11','-I',str(work),'-I',str(root / 'firmware/esp32/src'),
                str(harness),str(root / 'firmware/esp32/src/web_assets.cpp'),'-o',str(executable)],check=True)
subprocess.run([str(executable)],check=True)
