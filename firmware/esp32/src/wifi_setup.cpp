#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <atomic>
#include <ping/ping_sock.h>
#include "wifi_setup.h"
#include "wifi_settings.h"
#include "web_assets.h"
#include "game_runtime.h"
#include "coordinator_ota.h"

namespace {
constexpr size_t max_networks = 20;
constexpr uint32_t connect_timeout_ms = 30000;
constexpr uint32_t retry_period_ms = 30000;
lv_obj_t *wifi_screen;
lv_obj_t *config_screen;
lv_obj_t *networks;
lv_obj_t *password_field;
lv_obj_t *keyboard;
lv_obj_t *status_label;
lv_obj_t *details_label;
lv_obj_t *scan_label;
lv_obj_t *direct_label;
lv_obj_t *routes_label;
std::atomic<bool> want_ota{true}, serving_ota{true};
std::atomic<unsigned> health_hits{0}, health_sent{0};
lv_obj_t *station_buttons[5];
constexpr char direct_ssid[] = "PinballTest";
constexpr int direct_channel = 1;
std::atomic<unsigned> ap_joins{0}, ap_disconnects{0}, ap_assignments{0};

// Capture brief connections between screen refreshes. LVGL stays on the main loop.
void count_ap_event(arduino_event_id_t event)
{
    switch (event) {
        case ARDUINO_EVENT_WIFI_AP_STACONNECTED: ++ap_joins; break;
        case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED: ++ap_disconnects; break;
        case ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED: ++ap_assignments; break;
        default: break;
    }
}

std::atomic<bool> direct{false};
bool probe_created;
std::atomic<bool> probe_ready{false};
std::atomic<unsigned> probe_connections{0}, probe_data{0}, probe_sent{0};
std::atomic<int> gateway_replies{-1};
std::atomic<unsigned> requests{0}, short_writes{0};
char ssids[max_networks][33];
size_t network_count;
Preferences preferences;
WifiSettings saved_settings = {};
WifiSettings pending_settings = {};
bool storage_ready;
bool scanning;
bool connecting;
bool save_on_connect;
bool was_connected;
bool save_failed;
bool task_created;
uint32_t connection_started;
uint32_t last_retry;
uint32_t last_status;
std::atomic<bool> web_running{false};
std::atomic<uint32_t> last_web_poll{0};
// Count requests before routing, including the OTA handler and static files.
class RequestCounter : public RequestHandler {
public:
    bool canHandle(HTTPMethod, String) override
    {
        ++requests;
        return false;
    }
};

class EditorServer : public WebServer {
public:
    EditorServer() : WebServer(80) {}
    bool listening() { return _server; }
    void send_health()
    {
        ++health_hits;
        complete = true;
        sendHeader("Cache-Control", "no-store");
        send(200, "text/plain", "PinballDriver OK");
        if (complete) ++health_sent;
    }
protected:
    bool complete = true;
    size_t _currentClientWrite(const char *data, size_t size) override
    {
        const size_t sent = WebServer::_currentClientWrite(data, size);
        if (sent != size) complete = false;
        return sent;
    }
    size_t _currentClientWrite_P(const char *data, size_t size) override
    {
        const size_t sent = WebServer::_currentClientWrite_P(data, size);
        if (sent != size) ++short_writes;
        return sent;
    }
};
void configure_server(EditorServer &server, bool ota)
{
    const char *headers[] = {"If-None-Match", "Content-Type", "Origin", "X-Pinball-Code", "Content-Length"};
    server.collectHeaders(headers, ota ? sizeof headers / sizeof headers[0] : 3);
    server.addHandler(new RequestCounter);
    server.on("/health", HTTP_GET, [&server]() { server.send_health(); });
    if (ota) coordinator_ota_routes(server);
    server.on("/api/game/status", HTTP_GET, [&server]() {
        const std::string status=game_runtime_status();
        server.sendHeader("Cache-Control", "no-store");
        server.send(200,"application/json",status.c_str());
    });
    server.on("/api/game", HTTP_GET, [&server]() {
        const std::string json=game_runtime_definition();
        server.sendHeader("Cache-Control", "no-store");
        server.send(json.empty() ? 404:200,"application/json",json.empty() ? "{\"error\":\"No saved game\"}":json.c_str());
    });
    server.on("/api/game", HTTP_POST, [&server]() {
        const String origin=server.header("Origin");
        if (!server.header("Content-Type").startsWith("application/json") ||
            (origin.length()!=0 && origin!=String("http://")+server.hostHeader())) {
            server.send(403,"application/json","{\"error\":\"Use the editor served by this machine\"}");
            return;
        }
        const String body=server.arg("plain");
        std::string error;uint32_t id;
        if (!game_runtime_submit(body.c_str(),body.length(),id,error)) {
            /* Error strings here are fixed validation messages, never game source. */
            const std::string response="{\"error\":\""+error+"\"}";
            server.send(409,"application/json",response.c_str());
            return;
        }
        char response[64];snprintf(response,sizeof response,"{\"requestId\":%lu}",static_cast<unsigned long>(id));
        server.sendHeader("Cache-Control","no-store");
        server.send(202,"application/json",response);
    });
    server.onNotFound([&server]() {
        if (server.method() != HTTP_GET) {
            server.sendHeader("Allow", "GET");
            server.send(405, "text/plain", "GET only");
            return;
        }
        const WebAsset *asset = find_web_asset(server.uri().c_str());
        if (asset == nullptr) {
            server.send(404, "text/plain", "Not found");
            return;
        }
        server.sendHeader("ETag", asset->etag);
        server.sendHeader("Cache-Control", "no-cache");
        server.sendHeader("X-Content-Type-Options", "nosniff");
        if (server.header("If-None-Match") == asset->etag) {
            server.send(304);
            return;
        }
        server.sendHeader("Content-Encoding", "gzip");
        server.send_P(200, asset->mime, reinterpret_cast<const char *>(asset->data), asset->size);
    });
}

// Separate socket and task so even a blocked WebServer cannot stall this test.
void probe_client(WiFiClient &client)
{
    ++probe_connections;
    const uint32_t start = millis();
    uint32_t tail = 0;
    unsigned received = 0;
    while (direct && millis() - start < 2000U && received < 8192U) {
        if (!client.available()) {
            if (!client.connected()) break;
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        uint8_t buf[256];
        const int count = client.read(buf, sizeof buf);
        if (count <= 0) break;
        if (!received) ++probe_data;
        received += count;
        for (int i = 0; i < count; ++i) {
            tail = (tail << 8) | buf[i];
            if (tail == 0x0d0a0d0aU) {
                static const char reply[] =
                    "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nCache-Control: no-store\r\n"
                    "Content-Length: 11\r\nConnection: close\r\n\r\nTCP 8080 OK";
                const size_t size = sizeof reply - 1;
                if (client.write(reinterpret_cast<const uint8_t *>(reply), size) == size) ++probe_sent;
                return;
            }
        }
    }
}

void probe_task(void *)
{
    for (;;) {
        if (!direct) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        WiFiServer listener(WiFi.softAPIP(), 8080, 2);
        listener.begin();
        if (!listener) {
            listener.end();
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        listener.setNoDelay(true);
        probe_ready.store(true);
        while (direct) {
            WiFiClient client = listener.available();
            if (client) {
                probe_client(client);
                client.stop();
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        probe_ready.store(false);
        listener.end();
    }
}

void web_task(void *)
{
    // Only the web task owns the sockets. Switch between requests.
    static EditorServer normal, diagnostic;
    configure_server(normal, true);
    configure_server(diagnostic, false);
    EditorServer *active = &normal;
    bool serving_direct = false;
    for (;;) {
        const bool ap = direct.load();
        const bool ota = want_ota.load();
        EditorServer *next = ota ? &normal : &diagnostic;
        if (ap != serving_direct || active != next) {
            active->stop();
            web_running.store(false);
            if (active != next) {
                requests.store(0);
                short_writes.store(0);
                health_hits.store(0);
                health_sent.store(0);
                active = next;
                serving_ota.store(ota);
            }
            serving_direct = ap;
        }
        EditorServer &server = *active;
        if (ap || WiFi.status() == WL_CONNECTED) {
            if (!web_running.load()) {
                server.begin();
                web_running.store(server.listening());
                if (!web_running.load()) {
                    vTaskDelay(pdMS_TO_TICKS(1000));
                    continue;
                }
            }
            server.handleClient();
            last_web_poll.store(millis());
        } else if (web_running.load()) {
            server.stop();
            web_running.store(false);
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

lv_obj_t *button(const char *text, int x, int y, int width, lv_event_cb_t callback, lv_obj_t **caption = nullptr)
{
    lv_obj_t *object = lv_btn_create(wifi_screen);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, width, 42);
    lv_obj_add_event_cb(object, callback, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *label = lv_label_create(object);
    lv_label_set_text(label, text);
    if (caption) *caption = label;
    lv_obj_center(label);
    return object;
}

void toggle_routes(lv_event_t *)
{
    want_ota.store(!want_ota.load());
    lv_label_set_text(routes_label, want_ota ? "Disable OTA" : "Enable OTA");
    lv_obj_center(routes_label);
}

void ping_gateway(lv_event_t *)
{
    if (direct || WiFi.status() != WL_CONNECTED || gateway_replies == -2) return;
    esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();
    config.count = 3;
    config.timeout_ms = 800;
    ipaddr_aton(WiFi.gatewayIP().toString().c_str(), &config.target_addr);
    esp_ping_callbacks_t callbacks = {};
    callbacks.on_ping_end = [](esp_ping_handle_t session, void *) {
        uint32_t replies = 0;
        esp_ping_get_profile(session, ESP_PING_PROF_REPLY, &replies, sizeof replies);
        esp_ping_delete_session(session);
        gateway_replies.store(static_cast<int>(replies));
    };
    esp_ping_handle_t session = nullptr;
    gateway_replies.store(-2);
    if (esp_ping_new_session(&config, &callbacks, &session) != ESP_OK ||
        esp_ping_start(session) != ESP_OK) {
        if (session) esp_ping_delete_session(session);
        gateway_replies.store(-3);
    }
}

void refresh_status()
{
    if (direct || WiFi.status() == WL_CONNECTED) {
        const String address = (direct ? WiFi.softAPIP() : WiFi.localIP()).toString();
        const uint32_t last_poll = last_web_poll.load();
        const uint32_t now = millis();
        const char *suffix = !task_created ? " (web server unavailable)" :
            !web_running.load() ? " (starting...)" :
            now - last_poll > 5000U ? " (web task busy)" : "";
        char link[150];
        if (direct) {
            lv_label_set_text_fmt(status_label, "Join %s   Open (no password)   Channel %d\nEditor: http://%s/%s",
                                  direct_ssid, direct_channel, address.c_str(), suffix);
            lv_label_set_text_fmt(scan_label, "Joins %u   Disconnects %u   DHCP %u\nOpen network. Back leaves it on. Tap Stop Direct after testing.",
                                  ap_joins.load(), ap_disconnects.load(), ap_assignments.load());
            snprintf(link, sizeof link, "Direct Wi-Fi   Clients %u   MAC %s\n8080 %s   TCP %u   Data %u   Sent %u",
                     static_cast<unsigned>(WiFi.softAPgetStationNum()), WiFi.softAPmacAddress().c_str(),
                     !probe_created ? "unavailable" : probe_ready ? "ready" : "starting",
                     probe_connections.load(), probe_data.load(), probe_sent.load());
        } else {
            lv_label_set_text_fmt(status_label, "%s   %d dBm   Up %u s\nEditor: http://%s/%s",
                save_failed ? "Connected, but settings could not be saved" : "Connected",
                static_cast<int>(WiFi.RSSI()), static_cast<unsigned>(now / 1000U), address.c_str(), suffix);
            const int replies = gateway_replies.load();
            char ping[20];
            if (replies >= 0) snprintf(ping, sizeof ping, "%d/3 replies", replies);
            snprintf(link, sizeof link, "Gateway %s   Mask %s\nMAC %s   Ping: %s",
                     WiFi.gatewayIP().toString().c_str(), WiFi.subnetMask().toString().c_str(),
                     WiFi.macAddress().c_str(), replies >= 0 ? ping :
                     replies == -2 ? "testing" : replies == -3 ? "failed to start" : "not tested");
        }
        lv_label_set_text_fmt(details_label, "%s\nHTTP requests %u   Short file writes %u   OTA %s\n/health hits %u   Sent %u",
                              link, requests.load(), short_writes.load(), serving_ota ? "ON" : "OFF",
                              health_hits.load(), health_sent.load());
    } else if (connecting) {
        lv_label_set_text(status_label, "Connecting... (up to 30 seconds)");
    } else if (wifi_settings_valid(saved_settings)) {
        lv_label_set_text(status_label, "Disconnected. Retrying saved network automatically.");
    }
}

void begin_connection(const WifiSettings &settings, bool remember)
{
    if (gateway_replies != -2) gateway_replies.store(-1);
    pending_settings = settings;
    connecting = true;
    save_on_connect = remember;
    save_failed = false;
    connection_started = last_retry = millis();
    WiFi.disconnect(false, false);
    WiFi.begin(settings.ssid, settings.password);
    refresh_status();
}

void toggle_direct(lv_event_t *)
{
    if (scanning || gateway_replies == -2) {
        lv_label_set_text(scan_label, "Wait for the scan or gateway test to finish.");
        return;
    }
    lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_textarea_set_password_mode(password_field, true);
    const bool start = !direct.load();
    connecting = save_on_connect = was_connected = false;
    if (start) {
        WiFi.disconnect(false, false);
        const IPAddress address(192, 168, 4, 1);
        if (WiFi.mode(WIFI_AP) && WiFi.softAP(direct_ssid, nullptr, direct_channel) &&
            WiFi.softAPConfig(address, address, IPAddress(255, 255, 255, 0)) &&
            WiFi.softAPIP() == address) {
            if (!probe_created) {
                probe_created = xTaskCreatePinnedToCore(probe_task, "pinball-probe", 4096, nullptr,
                                                       1, nullptr, 0) == pdPASS;
            }
            direct.store(true);
            lv_obj_add_flag(networks, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(password_field, LV_OBJ_FLAG_HIDDEN);
            for (auto *control : station_buttons) lv_obj_add_flag(control, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(direct_label, "Stop Direct");
            lv_obj_center(direct_label);
            refresh_status();
            return;
        }
    }
    direct.store(false);
    WiFi.mode(WIFI_STA);
    lv_obj_clear_flag(networks, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(password_field, LV_OBJ_FLAG_HIDDEN);
    for (auto *control : station_buttons) lv_obj_clear_flag(control, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(direct_label, "Direct Wi-Fi");
    lv_obj_center(direct_label);
    lv_label_set_text(scan_label, start ? "Could not start Direct Wi-Fi." : "");
    lv_label_set_text(details_label, "");
    if (wifi_settings_valid(saved_settings)) begin_connection(saved_settings, false);
    else lv_label_set_text(status_label, "Tap Scan to find networks.");
}

void select_network(lv_event_t *)
{
    const size_t index = lv_dropdown_get_selected(networks);
    const bool saved = index < network_count &&
        strcmp(ssids[index], saved_settings.ssid) == 0;
    lv_textarea_set_text(password_field, saved ? saved_settings.password : "");
}

void connect_network(lv_event_t *)
{
    if (scanning) {
        lv_label_set_text(status_label, "Wait for the network scan to finish");
        return;
    }
    const size_t index = lv_dropdown_get_selected(networks);
    if (index >= network_count) {
        lv_label_set_text(status_label, "Scan and select a network first");
        return;
    }
    const char *password = lv_textarea_get_text(password_field);
    if (!wifi_password_valid(password)) {
        lv_label_set_text(status_label, "Use 8-63 characters, 64 hex digits, or blank for an open network");
        return;
    }
    WifiSettings settings = {};
    settings.magic = wifi_settings_magic;
    strlcpy(settings.ssid, ssids[index], sizeof settings.ssid);
    strlcpy(settings.password, password, sizeof settings.password);
    begin_connection(settings, true);
    lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
}

void scan_networks(lv_event_t *)
{
    if (scanning || connecting) {
        lv_label_set_text(status_label, "Wait for the current scan or connection attempt");
        return;
    }
    WiFi.scanDelete();
    const int result = WiFi.scanNetworks(true, false);
    scanning = result == WIFI_SCAN_RUNNING;
    lv_label_set_text(scan_label, scanning ? "Scanning for 2.4 GHz networks..." : "Could not start Wi-Fi scan");
}

void update_networks(int count)
{
    network_count = 0;
    String options;
    for (int i = 0; i < count && network_count < max_networks; ++i) {
        const String ssid = WiFi.SSID(i);
        if (ssid.length() == 0 || ssid.length() > 32) {
            continue;
        }
        bool duplicate = false;
        for (size_t j = 0; j < network_count; ++j) {
            duplicate |= ssid == ssids[j];
        }
        if (duplicate) {
            continue;
        }
        strlcpy(ssids[network_count++], ssid.c_str(), sizeof ssids[0]);
        String label = ssid;
        label.replace('\n', ' ');
        label.replace('\r', ' ');
        if (options.length() != 0) {
            options += '\n';
        }
        options += label;
        options += WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? " (open)" : " (secured)";
        char info[40];
        snprintf(info, sizeof info, "  ch %d  %d dBm", static_cast<int>(WiFi.channel(i)), static_cast<int>(WiFi.RSSI(i)));
        options += info;
    }
    lv_dropdown_set_options(networks, network_count != 0 ? options.c_str() : "No networks found");
    lv_dropdown_set_selected(networks, 0);
    select_network(nullptr);
    WiFi.scanDelete();
    scanning = false;
    lv_label_set_text_fmt(scan_label, "Scan: %d access points, %u network names shown (max 20)",
                          count, static_cast<unsigned>(network_count));
}

void forget_network(lv_event_t *)
{
    if (!storage_ready || (preferences.isKey("settings") && !preferences.remove("settings"))) {
        lv_label_set_text(status_label, "Could not erase saved Wi-Fi settings");
        return;
    }
    saved_settings = {};
    pending_settings = {};
    connecting = save_on_connect = false;
    if (scanning) {
        WiFi.scanDelete();
        scanning = false;
    }
    WiFi.disconnect(false, false);
    lv_textarea_set_text(password_field, "");
    lv_label_set_text(status_label, "Saved network forgotten");
}

void back(lv_event_t *)
{
    lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_textarea_set_password_mode(password_field, true);
    lv_scr_load(config_screen);
}

void password_focus(lv_event_t *)
{
    lv_obj_clear_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
}

void keyboard_done(lv_event_t *)
{
    lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
}

void toggle_password(lv_event_t *)
{
    lv_textarea_set_password_mode(password_field, !lv_textarea_get_password_mode(password_field));
}
}

bool wifi_ota_enabled()
{
    return want_ota.load() && serving_ota.load();
}

void wifi_setup_begin(lv_obj_t *configuration)
{
    config_screen = configuration;
    wifi_screen = lv_obj_create(nullptr);
    lv_obj_clear_flag(wifi_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *title = lv_label_create(wifi_screen);
    lv_label_set_text(title, "Wi-Fi setup (2.4 GHz)");
    lv_obj_set_pos(title, 24, 16);
    button("Back", 652, 12, 124, back);
    button("Disable OTA", 426, 12, 214, toggle_routes, &routes_label);
    networks = lv_dropdown_create(wifi_screen);
    lv_obj_set_pos(networks, 24, 66);
    lv_obj_set_size(networks, 470, 42);
    lv_dropdown_set_options(networks, "Tap Scan to find networks");
    lv_obj_add_event_cb(networks, select_network, LV_EVENT_VALUE_CHANGED, nullptr);
    station_buttons[0] = button("Scan", 516, 66, 124, scan_networks);
    password_field = lv_textarea_create(wifi_screen);
    lv_textarea_set_one_line(password_field, true);
    lv_textarea_set_max_length(password_field, 64);
    lv_textarea_set_password_mode(password_field, true);
    lv_textarea_set_placeholder_text(password_field, "Network password");
    lv_obj_set_pos(password_field, 24, 124);
    lv_obj_set_size(password_field, 470, 42);
    lv_obj_add_event_cb(password_field, password_focus, LV_EVENT_FOCUSED, nullptr);
    lv_obj_add_event_cb(password_field, password_focus, LV_EVENT_CLICKED, nullptr);
    station_buttons[1] = button("Show / Hide", 516, 124, 124, toggle_password);
    station_buttons[2] = button("Connect", 24, 182, 140, connect_network);
    station_buttons[3] = button("Forget", 184, 182, 140, forget_network);
    station_buttons[4] = button("Ping gateway", 344, 182, 170, ping_gateway);
    button("Direct Wi-Fi", 534, 182, 180, toggle_direct, &direct_label);
    details_label = lv_label_create(wifi_screen);
    lv_obj_set_pos(details_label, 24, 293);
    lv_label_set_text(details_label, "");
    scan_label = lv_label_create(wifi_screen);
    lv_obj_set_pos(scan_label, 24, 410);
    lv_obj_set_width(scan_label, 752);
    lv_label_set_text(scan_label, "");
    status_label = lv_label_create(wifi_screen);
    lv_obj_set_pos(status_label, 24, 240);
    lv_obj_set_width(status_label, 752);
    lv_label_set_text(status_label, "No saved network. Tap Scan to get started.");
    keyboard = lv_keyboard_create(wifi_screen);
    lv_keyboard_set_textarea(keyboard, password_field);
    lv_obj_set_size(keyboard, 800, 180);
    lv_obj_align(keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_event_cb(keyboard, keyboard_done, LV_EVENT_READY, nullptr);
    lv_obj_add_event_cb(keyboard, keyboard_done, LV_EVENT_CANCEL, nullptr);
    lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);

    storage_ready = preferences.begin("pinball-wifi", false);
    if (storage_ready && preferences.getBytesLength("settings") == sizeof saved_settings) {
        preferences.getBytes("settings", &saved_settings, sizeof saved_settings);
    }
    WiFi.persistent(false);
    WiFi.onEvent(count_ap_event);
    WiFi.mode(WIFI_STA);
    // Keep the radio listening for LAN traffic between browser requests.
    if (!WiFi.setSleep(false)) Serial.printf("Wi-Fi: could not change modem sleep setting\n");
    WiFi.setHostname("pinball-driver");
    WiFi.setAutoReconnect(false); // Explicit retry policy preserves the last working credentials.
    WiFi.setMinSecurity(WIFI_AUTH_OPEN);
    task_created = xTaskCreatePinnedToCore(web_task, "pinball-web", 8192, nullptr, 1, nullptr, 0) == pdPASS;
    if (wifi_settings_valid(saved_settings)) {
        strlcpy(ssids[0], saved_settings.ssid, sizeof ssids[0]);
        network_count = 1;
        String label = saved_settings.ssid;
        label.replace('\n', ' ');
        label.replace('\r', ' ');
        lv_dropdown_set_options(networks, label.c_str());
        lv_textarea_set_text(password_field, saved_settings.password);
        begin_connection(saved_settings, false);
    } else {
        saved_settings = {};
    }
}

void wifi_setup_show(lv_event_t *)
{
    lv_scr_load(wifi_screen);
    refresh_status();
}

void wifi_setup_poll()
{
    const uint32_t now = millis();
    if (direct) {
        if (now - last_status >= 1000U) {
            refresh_status();
            last_status = now;
        }
        return;
    }
    if (scanning) {
        const int count = WiFi.scanComplete();
        if (count >= 0) {
            update_networks(count);
        } else if (count == WIFI_SCAN_FAILED) {
            scanning = false;
            lv_label_set_text(scan_label, "Scan failed. Tap Scan to retry.");
        }
    }
    const bool connected = WiFi.status() == WL_CONNECTED;
    if (connected && connecting && WiFi.SSID() == pending_settings.ssid) {
        if (save_on_connect && WiFi.SSID() == pending_settings.ssid) {
            const bool written = storage_ready && preferences.putBytes("settings", &pending_settings,
                sizeof pending_settings) == sizeof pending_settings;
            if (written) {
                saved_settings = pending_settings;
            }
            save_failed = !written;
        }
        connecting = save_on_connect = false;
        Serial.printf("Wi-Fi connected; editor: http://%s/\n", WiFi.localIP().toString().c_str());
        refresh_status();
    } else if (connecting && now - connection_started >= connect_timeout_ms) {
        connecting = save_on_connect = false;
        WiFi.disconnect(false, false);
        last_retry = now;
        lv_label_set_text(status_label, "Connection failed. Check the password and network, then retry.");
    } else if (!connected && !connecting && !scanning && wifi_settings_valid(saved_settings) &&
               now - last_retry >= retry_period_ms) {
        begin_connection(saved_settings, false);
    }
    if (connected && (now - last_status >= 1000U || connected != was_connected)) {
        refresh_status();
        last_status = now;
    } else if (!connected && was_connected && !connecting) {
        Serial.printf("Wi-Fi disconnected at %u ms, status %d\n",
                      static_cast<unsigned>(now), static_cast<int>(WiFi.status()));
        last_retry = now;
        lv_label_set_text(status_label, wifi_settings_valid(saved_settings)
            ? "Network disconnected. Will retry saved network automatically."
            : "Disconnected. No saved network.");
    }
    was_connected = connected;
}
