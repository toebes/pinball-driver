#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>
#include <atomic>
#include <lvgl.h>
#include <esp_ota_ops.h>
#include <esp_image_format.h>
#include "coordinator_ota.h"

// Arduino 2.0.17 otherwise confirms an OTA image before setup() runs.
extern "C" bool verifyRollbackLater() { return true; }

namespace {
// The ESP32-S3 linker places this immediately after esp_app_desc_t.
struct Identity {
    char target[24];
    char version[8];
};
const Identity identity __attribute__((section(".rodata_custom_desc"), used)) =
    {"PinballDriver-S3-OTA1", "1.0.12"};
constexpr size_t identity_offset = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t)
                                   + sizeof(esp_app_desc_t);
constexpr uint32_t window_ms = 120000;
enum : uint32_t { closed, writing, failed, restarting, first_code = 10000000 };
std::atomic<uint32_t> state{closed};
std::atomic<unsigned> progress{0};
std::atomic<uint32_t> opened{0};
lv_obj_t *panel, *message, *previous;

const char page[] = R"HTML(<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Pinball Driver | ESP32 update</title>
<style>body{background:#101923;color:#f1f6fa;font:17px/1.5 system-ui;margin:8vh auto;padding:0 1rem;max-width:32rem}
small{color:#ffd34b;letter-spacing:.12em}input,button,progress{display:block;margin:.4rem 0 1.4rem;width:100%;box-sizing:border-box;font:inherit}
input,button{border:0;border-radius:.4rem;padding:.7rem}button{background:#ffd34b;cursor:pointer;font-weight:bold}button:disabled{opacity:.5}progress{accent-color:#ffd34b}</style>
<small>PINBALL DRIVER / ESP32</small><h1>Firmware update</h1>
<p>Installed version <strong id="ver"></strong></p>
<p>On the machine, open SETUP and tap ESP32 OTA. Use a trusted Wi-Fi network and keep power connected.</p>
<form id="form"><label>One-time code<input id="pin" type="password" required inputmode="numeric" pattern="[0-9]{8}" autocomplete="off"></label>
<label>ESP32 application (.bin)<input id="file" type="file" accept=".bin" required></label>
<button>Upload firmware</button></form><progress value="0" max="100"></progress><p role="status" id="msg"></p>
<script>
const get=id=>document.getElementById(id), form=get('form'), msg=get('msg');
fetch('/update/version',{cache:'no-store'}).then(r=>r.text()).then(v=>get('ver').textContent=v);
form.onsubmit=async e=>{
 e.preventDefault();
 const f=get('file').files[0], b=form.querySelector('button');
 if(f.size<320||f.size>3145728||!/\.bin$/i.test(f.name)){msg.textContent='Choose a Pinball Driver ESP32 application binary.';return}
 b.disabled=true;
 const x=new XMLHttpRequest();
 x.open('POST','/update'); x.setRequestHeader('Content-Type','application/octet-stream');
 x.setRequestHeader('X-Pinball-Code',get('pin').value);
 x.upload.onprogress=e=>{document.querySelector('progress').value=e.loaded*100/f.size};
 msg.textContent='Uploading and verifying. Keep power connected.';
 x.onerror=()=>{msg.textContent='Connection lost. Check the touchscreen before retrying.';b.disabled=false};
 x.onload=()=>{msg.textContent=x.responseText;get('pin').value='';
 if(x.status===200){setTimeout(()=>location.reload(),15000)}else b.disabled=false};
 x.send(f);
};
</script></html>)HTML";

const esp_partition_t *next_slot()
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *slot = esp_ota_get_next_update_partition(nullptr);
    if (!running || !slot || slot->address == running->address || slot->size != 0x300000 ||
        (slot->address != 0x10000 && slot->address != 0x400000)) return nullptr;
    return slot;
}

// Web task only. Stream the binary directly into the inactive slot.
class FirmwareUpload : public RequestHandler {
    esp_ota_handle_t ota_handle = 0;
    const esp_partition_t *slot = nullptr;
    size_t expected = 0;
    const char *error = nullptr;
    bool accepted = false;

    void reject(const char *why)
    {
        if (ota_handle) esp_ota_abort(ota_handle);
        ota_handle = 0;
        error = why;
        if (accepted) state.store(failed);
        accepted = false;
    }

    void write_block(const uint8_t *bytes, size_t count, size_t total)
    {
        if (!ota_handle) {
            if (count < identity_offset + sizeof identity || bytes[0] != 0xe9 ||
                bytes[23] != 1 || memcmp(bytes + identity_offset, identity.target, sizeof identity.target)) {
                reject("Wrong image. Select the Pinball Driver ESP32 OTA application.");
                return;
            }
            if (esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &ota_handle) != ESP_OK) {
                reject("Cannot open the inactive application slot.");
                return;
            }
        }
        if (esp_ota_write(ota_handle, bytes, count) != ESP_OK) {
            reject("Flash write failed.");
            return;
        }
        progress.store(total * 100U / expected);
    }

    void receive(WebServer &server, HTTPRaw &data)
    {
        // Arduino 2.0.17 otherwise calls Stream::readBytes for a full buffer
        // even on the short last block. Read the shared socket in bulk and
        // advance totalSize so WebServer does not try to read the body twice.
        WiFiClient client = server.client();
        uint32_t last_data = millis();
        size_t used = 0;
        while (data.totalSize < expected) {
            size_t room = sizeof data.buf - used;
            if (room > expected - data.totalSize) room = expected - data.totalSize;
            const int count = client.read(data.buf + used, room);
            if (count <= 0) {
                if (!client.connected() || millis() - last_data >= 10000U) {
                    reject("Transfer interrupted.");
                    client.stop();
                    // Suppress the core's fallback read after the timeout.
                    data.totalSize = expected;
                    return;
                }
                vTaskDelay(1);
                continue;
            }
            last_data = millis();
            data.totalSize += count;
            used += count;
            if (used == sizeof data.buf || data.totalSize == expected) {
                if (accepted) write_block(data.buf, used, data.totalSize);
                used = 0;
                vTaskDelay(1);
            }
        }
    }

public:
    bool canHandle(HTTPMethod method, String uri) override { return method == HTTP_POST && uri == "/update"; }
    bool canRaw(String uri) override { return uri == "/update"; }

    void raw(WebServer &server, String, HTTPRaw &data) override
    {
        if (data.status == RAW_START) {
            error = "Open ESP32 OTA on the machine and enter the current code.";
            accepted = false;
            expected = server.clientContentLength();
            uint32_t code = state.load();
            if (code >= first_code && millis() - opened < window_ms &&
                server.header("Origin") == String("http://") + server.hostHeader() &&
                server.header("Content-Type") == "application/octet-stream" &&
                server.header("X-Pinball-Code") == String(code) &&
                state.compare_exchange_strong(code, writing)) {
                accepted = true;
                error = nullptr;
                slot = next_slot();
                if (!slot || expected < identity_offset + sizeof identity || expected > slot->size)
                    reject("Invalid application size or missing OTA slot. Check USB installation.");
            }
            receive(server, data);
            return;
        }
        if (!accepted) return;
        if (data.status == RAW_ABORTED) {
            reject("Transfer interrupted.");
        } else if (data.status == RAW_END) {
            if (!ota_handle || data.totalSize != expected) {
                reject("Incomplete image.");
                return;
            }
            const esp_err_t result = esp_ota_end(ota_handle);
            ota_handle = 0;
            esp_image_metadata_t image = {};
            const esp_partition_pos_t pos = {slot->address, slot->size};
            if (result != ESP_OK || esp_image_verify(ESP_IMAGE_VERIFY, &pos, &image) != ESP_OK ||
                image.image_len != expected || esp_ota_set_boot_partition(slot) != ESP_OK)
                reject("Firmware validation failed. The current firmware remains selected.");
        }
    }

    bool handle(WebServer &server, HTTPMethod, String) override
    {
        server.sendHeader("Cache-Control", "no-store");
        if (!accepted) {
            server.send(403, "text/plain", error ? error : "Use the firmware upload page.");
        } else {
            accepted = false;
            server.send(200, "text/plain", "Verified. Restarting now. Check the version after reboot.");
            state.store(restarting);
        }
        return true;
    }
};

void close_panel(lv_event_t *)
{
    uint32_t value = state.load();
    if (value != writing && value != restarting && state.compare_exchange_strong(value, closed))
        lv_scr_load(previous);
}
}

const char *coordinator_version() { return identity.version; }

void coordinator_ota_routes(WebServer &server)
{
    server.on("/update", HTTP_GET, [&server]() {
        server.sendHeader("Cache-Control", "no-store");
        server.sendHeader("X-Frame-Options", "DENY");
        server.send_P(200, "text/html", page, sizeof page - 1);
    });
    server.on("/update/version", HTTP_GET, [&server]() {
        server.sendHeader("Cache-Control", "no-store");
        server.send(200, "text/plain", coordinator_version());
    });
    server.addHandler(new FirmwareUpload);
}

void coordinator_ota_open()
{
    previous = lv_scr_act();
    if (!panel) {
        panel = lv_obj_create(nullptr);
        message = lv_label_create(panel);
        lv_obj_set_style_text_align(message, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t *back = lv_btn_create(panel);
        lv_obj_set_size(back, 160, 48);
        lv_obj_align(back, LV_ALIGN_BOTTOM_MID, 0, -40);
        lv_obj_add_event_cb(back, close_panel, LV_EVENT_CLICKED, nullptr);
        lv_obj_t *label = lv_label_create(back);
        lv_label_set_text(label, "Back");
        lv_obj_center(label);
    }
    lv_scr_load(panel);
    const bool direct = WiFi.getMode() == WIFI_AP;
    if (!next_slot()) lv_label_set_text(message, "OTA requires a one-time USB partition update.");
    else if (!direct && WiFi.status() != WL_CONNECTED) lv_label_set_text(message, "Connect to Wi-Fi first.");
    else {
        const uint32_t code = first_code + esp_random() % 90000000U;
        opened = millis();
        progress.store(0);
        state.store(code);
        lv_label_set_text_fmt(message, "ESP32 %s   /   Firmware update\n\nhttp://%s/update\n\nOne-time code   %u\n\nValid for two minutes on a trusted network.\nBack cancels before upload.",
                              coordinator_version(), (direct ? WiFi.softAPIP() : WiFi.localIP()).toString().c_str(),
                              static_cast<unsigned>(code));
    }
    lv_obj_center(message);
}

void coordinator_ota_poll()
{
    static const uint32_t started = millis();
    static bool checked;
    if (!checked && millis() - started >= 5000U) {
        esp_ota_img_states_t status;
        if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &status) == ESP_OK &&
            status == ESP_OTA_IMG_PENDING_VERIFY && esp_ota_mark_app_valid_cancel_rollback() != ESP_OK)
            esp_ota_mark_app_invalid_rollback_and_reboot();
        checked = true;
    }
    static uint32_t last = closed;
    static unsigned percent;
    uint32_t value = state.load();
    if (value >= first_code && millis() - opened >= window_ms &&
        state.compare_exchange_strong(value, closed)) {
        lv_label_set_text(message, "Code expired. Go back and reopen ESP32 OTA.");
        lv_obj_center(message);
    }
    if (value == restarting) {
        static const uint32_t reboot = millis();
        if (millis() - reboot >= 1000U) ESP.restart();
    }
    const unsigned current = progress.load();
    if (last == value && current == percent) return;
    last = value;
    percent = current;
    if (value == writing) lv_label_set_text_fmt(message, "Updating ESP32   %u%%\n\nKeep power connected.", current);
    else if (value == failed) lv_label_set_text(message, "Update failed. Go back and reopen ESP32 OTA.");
    else if (value == restarting) lv_label_set_text(message, "Verified. Restarting ESP32...");
    else return;
    lv_obj_center(message);
}
