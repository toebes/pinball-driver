#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <atomic>
#include "wifi_setup.h"
#include "wifi_settings.h"
#include "web_assets.h"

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
WebServer server(80);

void web_task(void *)
{
    const char *headers[] = {"If-None-Match"};
    server.collectHeaders(headers, 1);
    server.onNotFound([]() {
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
    for (;;) {
        if (WiFi.status() == WL_CONNECTED) {
            if (!web_running.load()) {
                server.begin();
                web_running.store(true);
            }
            server.handleClient();
        } else if (web_running.load()) {
            server.stop();
            web_running.store(false);
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

lv_obj_t *button(const char *text, int x, int y, int width, lv_event_cb_t callback)
{
    lv_obj_t *object = lv_btn_create(wifi_screen);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, width, 42);
    lv_obj_add_event_cb(object, callback, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *label = lv_label_create(object);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return object;
}

void refresh_status()
{
    if (WiFi.status() == WL_CONNECTED) {
        const String address = WiFi.localIP().toString();
        lv_label_set_text_fmt(status_label, "%s\nEditor: http://%s/%s",
            save_failed ? "Connected, but settings could not be saved" : "Connected",
            address.c_str(), !task_created ? " (web server unavailable)" :
            !web_running.load() ? " (starting...)" : "");
    } else if (connecting) {
        lv_label_set_text(status_label, "Connecting... (up to 30 seconds)");
    } else if (wifi_settings_valid(saved_settings)) {
        lv_label_set_text(status_label, "Disconnected. Retrying saved network automatically.");
    }
}

void begin_connection(const WifiSettings &settings, bool remember)
{
    pending_settings = settings;
    connecting = true;
    save_on_connect = remember;
    save_failed = false;
    connection_started = last_retry = millis();
    WiFi.disconnect(false, false);
    WiFi.begin(settings.ssid, settings.password);
    refresh_status();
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
    lv_label_set_text(status_label, scanning ? "Scanning for 2.4 GHz networks..." : "Could not start Wi-Fi scan");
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
    }
    lv_dropdown_set_options(networks, network_count != 0 ? options.c_str() : "No networks found");
    lv_dropdown_set_selected(networks, 0);
    select_network(nullptr);
    WiFi.scanDelete();
    scanning = false;
    lv_label_set_text(status_label, network_count != 0 ? "Select a network, enter its password, then Connect" : "No networks found. Tap Scan to try again.");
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

void wifi_setup_begin(lv_obj_t *configuration)
{
    config_screen = configuration;
    wifi_screen = lv_obj_create(nullptr);
    lv_obj_clear_flag(wifi_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *title = lv_label_create(wifi_screen);
    lv_label_set_text(title, "Wi-Fi setup (2.4 GHz)");
    lv_obj_set_pos(title, 24, 16);
    button("Back", 652, 12, 124, back);
    networks = lv_dropdown_create(wifi_screen);
    lv_obj_set_pos(networks, 24, 66);
    lv_obj_set_size(networks, 470, 42);
    lv_dropdown_set_options(networks, "Tap Scan to find networks");
    lv_obj_add_event_cb(networks, select_network, LV_EVENT_VALUE_CHANGED, nullptr);
    button("Scan", 516, 66, 124, scan_networks);
    password_field = lv_textarea_create(wifi_screen);
    lv_textarea_set_one_line(password_field, true);
    lv_textarea_set_max_length(password_field, 64);
    lv_textarea_set_password_mode(password_field, true);
    lv_textarea_set_placeholder_text(password_field, "Network password");
    lv_obj_set_pos(password_field, 24, 124);
    lv_obj_set_size(password_field, 470, 42);
    lv_obj_add_event_cb(password_field, password_focus, LV_EVENT_FOCUSED, nullptr);
    lv_obj_add_event_cb(password_field, password_focus, LV_EVENT_CLICKED, nullptr);
    button("Show / Hide", 516, 124, 124, toggle_password);
    button("Connect", 24, 182, 140, connect_network);
    button("Forget", 184, 182, 140, forget_network);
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
    WiFi.mode(WIFI_STA);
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
    if (scanning) {
        const int count = WiFi.scanComplete();
        if (count >= 0) {
            update_networks(count);
        } else if (count == WIFI_SCAN_FAILED) {
            scanning = false;
            lv_label_set_text(status_label, "Scan failed. Tap Scan to retry.");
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
        last_retry = now;
        lv_label_set_text(status_label, wifi_settings_valid(saved_settings)
            ? "Network disconnected. Will retry saved network automatically."
            : "Disconnected. No saved network.");
    }
    was_connected = connected;
}
