#include <Arduino.h>
#include <lvgl.h>
#include "ring_frame.h"
#include "firmware_update.h"
#include "py32_update_image.h"
#include "game_screen.h"
#include "wifi_setup.h"
#include "game_runtime.h"
#include "coordinator_ota.h"

namespace {
constexpr size_t history_size = 5;
constexpr uint32_t idle_start_ms = 1000;
constexpr uint32_t idle_period_ms = 500;
uint32_t last_tx_ms;
uint32_t idle_delay_ms = idle_start_ms;
bool startup_assignment_pending;
uint32_t startup_ms;
bool ring_known_ready;
lv_obj_t *node_selector;
lv_obj_t *port_button;
lv_obj_t *port_label;
lv_obj_t *sliders[3];
lv_obj_t *slider_labels[3];
lv_obj_t *monitor_label;
lv_obj_t *port_type_selector;
lv_obj_t *servo_slider;
lv_obj_t *servo_label;
lv_obj_t *readings_label;
lv_obj_t *status_label;
uint8_t selected_port;
bool monitoring;
uint8_t monitor_node;
uint8_t monitor_port;
uint8_t readings[history_size];
size_t reading_count;
uint8_t hall_save_node;
uint32_t hall_save_started;

uint8_t selected_node()
{
    return static_cast<uint8_t>(lv_dropdown_get_selected(node_selector) + 1U);
}

uint8_t config_rx[RING_MAX_LENGTH + 1];
size_t config_rx_size;
uint32_t last_rx_ms;
bool discard_rx;

enum class Enumeration { Idle, Check, Assign, Done, Failed };
Enumeration enumeration = Enumeration::Idle;
uint32_t enumeration_deadline;
constexpr uint32_t enumeration_timeout_ms = 750;

bool send_ring_frame(const uint8_t *frame, size_t size)
{
    if (enumeration != Enumeration::Idle && (frame[2] & 0x0fU) != RING_ENUMERATE) {
        return false;
    }
    if (Serial1.write(frame, size) != size) {
        return false;
    }
    last_tx_ms = millis();
    idle_delay_ms = idle_start_ms;
    return true;
}

void poll_idle()
{
    if (millis() - last_tx_ms < idle_delay_ms) {
        return;
    }
    uint8_t frame[RING_IDLE_FRAME_SIZE];
    ring_build_idle(frame);
    if (send_ring_frame(frame, sizeof frame)) {
        idle_delay_ms = idle_period_ms;
    }
}

void log_ring_frame(const char *direction, const uint8_t *frame, size_t size)
{
    Serial.printf("Ring %s:", direction);
    for (size_t i = 0; i < size; ++i) {
        Serial.printf(" %02X", static_cast<unsigned>(frame[i]));
    }
    Serial.println();
}

void log_ring_tx(const uint8_t *frame, size_t size)
{
    log_ring_frame("TX", frame, size);
}

void send_enumeration(Enumeration step)
{
    ring_known_ready=false;
    game_runtime_ring_ready(false);
    uint8_t frame[RING_ADDRESS_FRAME_SIZE];
    ring_build_enumeration(frame, step == Enumeration::Check ? RING_ENUMERATE_CHECK : 0);
    enumeration = send_ring_frame(frame, sizeof frame) ? step : Enumeration::Failed;
    if (enumeration != Enumeration::Failed) {
        log_ring_tx(frame, sizeof frame);
    }
    enumeration_deadline = millis() + enumeration_timeout_ms;
}

void handle_enumeration_echo(const uint8_t *frame, size_t size)
{
    if ((enumeration != Enumeration::Check && enumeration != Enumeration::Assign) ||
        size != RING_ADDRESS_FRAME_SIZE || frame[1] != RING_MULTICAST ||
        frame[2] != ((1U << 4) | RING_ENUMERATE)) {
        return;
    }
    const uint8_t next = RING_NODE_1 + RING_NODE_COUNT;
    if (enumeration == Enumeration::Check && frame[3] == (RING_ENUMERATE_CHECK | next)) {
        send_enumeration(Enumeration::Assign);
    } else if (enumeration == Enumeration::Assign && frame[3] == next) {
        enumeration = Enumeration::Done;
    }
}

void query_port_type(lv_event_t *);

#if PINBALL_HAS_UPDATE_IMAGE
enum class UpdateStep { Idle, Start, Data, Validate, BootWait, Address, Verify };
constexpr uint32_t update_timeout_ms = 750;
constexpr uint32_t update_boot_wait_ms = 2500;
constexpr uint8_t last_update_node = RING_NODE_1 + RING_NODE_COUNT - 1;
constexpr uint16_t all_update_nodes = (1U << RING_NODE_COUNT) - 1U;
UpdateStep update_step = UpdateStep::Idle;
uint8_t update_node;
uint16_t update_replies;
uint16_t update_ready_nodes;
uint16_t update_current_nodes;
uint16_t update_newer_nodes;

enum class UpdateStartResult { Ready, Current, Mixed, Newer, Declined };

constexpr UpdateStartResult update_start_result(uint16_t ready, uint16_t current,
                                               uint16_t newer)
{
    return (current | newer) == all_update_nodes ? UpdateStartResult::Current :
           newer != 0 ? UpdateStartResult::Newer :
           ready == all_update_nodes ? UpdateStartResult::Ready :
           (ready | current) == all_update_nodes ? UpdateStartResult::Mixed :
           UpdateStartResult::Declined;
}

static_assert(update_start_result(0, all_update_nodes, 0) == UpdateStartResult::Current,
              "Already-current nodes must not be reported as declining");
static_assert(update_start_result(0, 7, 8) == UpdateStartResult::Current,
              "Equal or newer firmware needs no update");
static_assert(update_start_result(all_update_nodes, 0, 0) == UpdateStartResult::Ready,
              "Every node must accept before multicast staging");
static_assert(update_start_result(7, 8, 0) == UpdateStartResult::Mixed &&
              update_start_result(8, 7, 0) == UpdateStartResult::Mixed,
              "Mixed versions must not start multicast staging");
static_assert(update_start_result(7, 0, 8) == UpdateStartResult::Newer &&
              update_start_result(7, 0, 0) == UpdateStartResult::Declined,
              "A newer version and a genuine refusal are distinct");
size_t image_offset;
size_t chunk_size;
uint32_t image_crc;
uint32_t deadline;
unsigned retries;
uint8_t outgoing[RING_MAX_LENGTH + 1];
size_t outgoing_size;

void finish_update(const char *message)
{
    update_step = UpdateStep::Idle;
    game_runtime_ring_ready(ring_known_ready);
    lv_label_set_text(status_label, message);
}

bool transmit_update(uint8_t destination, uint8_t command, const uint8_t *payload,
                     size_t length, uint8_t ttl = RING_TTL)
{
    outgoing_size = length + 5;
    outgoing[0] = static_cast<uint8_t>(outgoing_size - 1);
    outgoing[1] = destination;
    outgoing[2] = (ttl << 4) | command;
    memcpy(outgoing + 3, payload, length);
    ring_write_crc(outgoing, outgoing_size);
    if (!send_ring_frame(outgoing, outgoing_size)) {
        finish_update("Firmware update UART send failed");
        return false;
    }
    retries = 0;
    deadline = millis() + update_timeout_ms;
    return true;
}

void request_version()
{
    const uint8_t payload[] = {image_major, image_minor, 0};
    if (transmit_update(update_node, RING_FIRMWARE_START, payload, sizeof payload) &&
        update_step == UpdateStep::Start) {
        lv_label_set_text_fmt(status_label, "Preparing node %u...",
                              static_cast<unsigned>(update_node));
    }
}

bool send_apply(uint8_t mode)
{
    uint8_t payload[5];
    firmware_write_be32(payload, image_crc);
    payload[4] = mode;
    return transmit_update(RING_MULTICAST, RING_FIRMWARE_APPLY, payload, sizeof payload);
}

void send_next_chunk()
{
    if (image_offset == sizeof py32_update_image) {
        update_step = UpdateStep::Validate;
        update_replies = 0;
        if (send_apply(RING_FIRMWARE_CHECK_VALID)) {
            lv_label_set_text(status_label, "Checking staged image on all nodes...");
        }
        return;
    }
    update_step = UpdateStep::Data;
    const size_t remaining = sizeof py32_update_image - image_offset;
    chunk_size = remaining > RING_FIRMWARE_PAGE_BYTES ? RING_FIRMWARE_PAGE_BYTES : remaining;
    uint8_t payload[2 + RING_FIRMWARE_PAGE_BYTES];
    payload[0] = static_cast<uint8_t>(image_offset >> 8);
    payload[1] = static_cast<uint8_t>(image_offset);
    memcpy(payload + 2, py32_update_image + image_offset, chunk_size);
    if (transmit_update(RING_MULTICAST, RING_FIRMWARE_DATA, payload, chunk_size + 2)) {
        lv_label_set_text_fmt(status_label, "Staging firmware on all nodes: %u%%",
                              static_cast<unsigned>(image_offset * 100 / sizeof py32_update_image));
    }
}

void start_update(lv_event_t *)
{
    if (game_runtime_active()) {
        lv_label_set_text(status_label, "Finish the current game before updating firmware");
        return;
    }
    if (update_step != UpdateStep::Idle || enumeration != Enumeration::Idle || hall_save_node != 0) {
        return;
    }
    if (monitoring) {
        lv_label_set_text(status_label, "Stop monitoring before updating");
        return;
    }
    update_node = RING_NODE_1;
    update_ready_nodes = 0;
    update_current_nodes = 0;
    update_newer_nodes = 0;
    image_offset = 0;
    image_crc = firmware_crc32(py32_update_image, sizeof py32_update_image);
    game_runtime_ring_ready(false);
    update_step = UpdateStep::Start;
    request_version();
}

void handle_update_echo(const uint8_t *frame, size_t size)
{
    // Each node stages the page before forwarding. Match the whole returned DATA frame
    // apart from its hop count and CRC before allowing the next flash write.
    if (update_step == UpdateStep::Data && size == outgoing_size &&
        frame[1] == RING_MULTICAST && frame[2] == ((RING_TTL - RING_NODE_COUNT) << 4 |
                                                   RING_FIRMWARE_DATA) &&
        memcmp(frame + 3, outgoing + 3, size - 5) == 0) {
        image_offset += chunk_size;
        send_next_chunk();
    }
}

bool all_nodes_replied(uint8_t origin)
{
    update_replies |= 1U << (origin - RING_NODE_1);
    return update_replies == all_update_nodes;
}

void handle_update_reply(uint8_t origin, uint8_t command, const uint8_t *payload, size_t length)
{
    if (origin < RING_NODE_1 || origin > last_update_node) {
        return;
    }
    if (command == RING_FIRMWARE_START && length == 3 &&
        (update_step == UpdateStep::Idle || origin == update_node)) {
        Serial.printf("Node %u firmware %u.%u, update=%u\n", static_cast<unsigned>(origin),
                      static_cast<unsigned>(payload[0]), static_cast<unsigned>(payload[1]),
                      static_cast<unsigned>(payload[2]));
        if (update_step == UpdateStep::Start) {
            const uint16_t installed = (static_cast<uint16_t>(payload[0]) << 8) | payload[1];
            const uint16_t available = (static_cast<uint16_t>(image_major) << 8) | image_minor;
            const uint16_t node_bit = 1U << (origin - RING_NODE_1);
            if (installed == available && payload[2] == 0) {
                update_current_nodes |= node_bit;
            } else if (installed > available && payload[2] == 0) {
                update_newer_nodes |= node_bit;
            } else if (installed < available && payload[2] == 1U) {
                update_ready_nodes |= node_bit;
            }
            if (update_node != last_update_node) {
                ++update_node;
                request_version();
            } else {
                switch (update_start_result(update_ready_nodes, update_current_nodes,
                                            update_newer_nodes)) {
                case UpdateStartResult::Current:
                    finish_update("All nodes were already up to date");
                    break;
                case UpdateStartResult::Ready:
                    send_next_chunk();
                    break;
                case UpdateStartResult::Mixed:
                    finish_update("Some nodes are up to date; use per-node upgrade for older nodes");
                    break;
                case UpdateStartResult::Newer:
                    finish_update("A node has newer firmware; update cancelled");
                    break;
                case UpdateStartResult::Declined:
                    finish_update("A node declined the firmware update");
                    break;
                }
            }
        } else if (update_step == UpdateStep::Verify) {
            const bool verified = payload[0] == image_major && payload[1] == image_minor &&
                                  payload[2] == 0;
            if (!verified) {
                finish_update("Unexpected node version after reboot");
            } else if (update_node == last_update_node) {
                finish_update("Firmware update verified on all nodes");
                query_port_type(nullptr);
            } else {
                ++update_node;
                request_version();
            }
        }
    } else if (update_step == UpdateStep::Validate && command == RING_FIRMWARE_APPLY && length == 5) {
        Serial.printf("Node %u staged CRC %08lX, accepted=%u\n", static_cast<unsigned>(origin),
                      static_cast<unsigned long>(firmware_read_be32(payload)),
                      static_cast<unsigned>(payload[4]));
        if (payload[4] != 1 || firmware_read_be32(payload) != image_crc) {
            finish_update("A node failed staged firmware validation");
            return;
        }
        if (all_nodes_replied(origin) && send_apply(RING_FIRMWARE_COMMIT)) {
            update_step = UpdateStep::BootWait;
            deadline = millis() + update_boot_wait_ms;
            lv_label_set_text(status_label, "Installing firmware and rebooting all nodes...");
        }
    }
}

void poll_update()
{
    if (update_step == UpdateStep::Idle || update_step == UpdateStep::Address ||
        static_cast<int32_t>(millis() - deadline) < 0) {
        return;
    }
    if (update_step == UpdateStep::BootWait) {
        update_step = UpdateStep::Address;
        send_enumeration(Enumeration::Check);
        lv_label_set_text(status_label, "Reassigning all node addresses...");
    } else if ((update_step == UpdateStep::Start || update_step == UpdateStep::Verify) &&
               retries < 2) {
        ++retries;
        if (!send_ring_frame(outgoing, outgoing_size)) {
            finish_update("Firmware update UART send failed");
        }
        deadline = millis() + update_timeout_ms;
    } else if (update_step == UpdateStep::Verify) {
        finish_update("Timed out confirming installed firmware");
    } else {
        finish_update("Firmware update timed out before installation");
    }
}
#endif

void poll_enumeration()
{
    if (enumeration == Enumeration::Idle ||
        ((enumeration == Enumeration::Check || enumeration == Enumeration::Assign) &&
         static_cast<int32_t>(millis() - enumeration_deadline) < 0)) {
        return;
    }
    const bool done = enumeration == Enumeration::Done;
    ring_known_ready=done;
    enumeration = Enumeration::Idle;
    game_runtime_ring_ready(done);
#if PINBALL_HAS_UPDATE_IMAGE
    if (update_step == UpdateStep::Address) {
        if (done) {
            update_step = UpdateStep::Verify;
            update_node = RING_NODE_1;
            request_version();
        } else {
            finish_update("Could not enumerate updated nodes");
        }
        return;
    }
#endif
    lv_label_set_text(status_label, done ? "All node addresses assigned" : "Ring enumeration failed");
    if (done) {
        query_port_type(nullptr);
    }
}

void start_address_assignment(lv_event_t *)
{
    if (game_runtime_active() && game_runtime_ready()) {
        lv_label_set_text(status_label, "Finish the current game before reassigning addresses");
        return;
    }
    if (hall_save_node != 0) {
        lv_label_set_text(status_label, "Wait for the Hall save to finish");
        return;
    }
#if PINBALL_HAS_UPDATE_IMAGE
    if (update_step != UpdateStep::Idle) {
        return;
    }
#endif
    if (monitoring) {
        lv_label_set_text(status_label, "Stop monitoring before assigning addresses");
        return;
    }
    if (enumeration == Enumeration::Idle) {
        lv_label_set_text(status_label, "Checking ring before assigning addresses...");
        send_enumeration(Enumeration::Check);
    }
}

void select_next_port(lv_event_t *)
{
    selected_port = (selected_port + 1U) % RING_LED_COUNT;
    lv_label_set_text_fmt(port_label, "Port %u", static_cast<unsigned>(selected_port + 1U));
    query_port_type(nullptr);
}

void refresh_slider_label(lv_event_t *event)
{
    const size_t channel = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    const char *names[] = {"R", "G", "B"};
    lv_label_set_text_fmt(slider_labels[channel], "%s  %d", names[channel],
                          static_cast<int>(lv_slider_get_value(sliders[channel])));
}

void send_color(lv_event_t *)
{
#if PINBALL_HAS_UPDATE_IMAGE
    if (update_step != UpdateStep::Idle) {
        return;
    }
#endif
    const uint8_t node = selected_node();
    const uint8_t red = static_cast<uint8_t>(lv_slider_get_value(sliders[0]));
    const uint8_t green = static_cast<uint8_t>(lv_slider_get_value(sliders[1]));
    const uint8_t blue = static_cast<uint8_t>(lv_slider_get_value(sliders[2]));
    uint8_t frame[RING_LED_FRAME_SIZE];
    ring_build_set_led(frame, node, selected_port, red, green, blue);
    if (!send_ring_frame(frame, sizeof frame)) {
        lv_label_set_text(status_label, "UART send failed");
        return;
    }
    lv_label_set_text_fmt(status_label, "Sent to node %u, LED%u: %u, %u, %u",
                          static_cast<unsigned>(node), static_cast<unsigned>(selected_port + 1U),
                          static_cast<unsigned>(red), static_cast<unsigned>(green),
                          static_cast<unsigned>(blue));
    log_ring_tx(frame, sizeof frame);
}

bool request_port_type(uint8_t type)
{
    uint8_t frame[RING_PORT_TYPE_FRAME_SIZE];
    ring_build_port_type(frame, RING_COORDINATOR, selected_node(), selected_port, type);
    if (!send_ring_frame(frame, sizeof frame)) {
        lv_label_set_text(status_label, "UART send failed");
        return false;
    }
    log_ring_tx(frame, sizeof frame);
    return true;
}

void query_port_type(lv_event_t *)
{
    lv_dropdown_set_selected(port_type_selector, RING_PORT_UNDEFINED);
#if PINBALL_HAS_UPDATE_IMAGE
    if (update_step != UpdateStep::Idle) {
        return;
    }
#endif
    request_port_type(RING_PORT_UNDEFINED);
}

void send_port_type(lv_event_t *)
{
#if PINBALL_HAS_UPDATE_IMAGE
    if (update_step != UpdateStep::Idle) {
        return;
    }
#endif
    const uint8_t type = static_cast<uint8_t>(lv_dropdown_get_selected(port_type_selector));
    if (request_port_type(type)) {
        lv_label_set_text_fmt(status_label, type == RING_PORT_UNDEFINED
            ? "Port type requested from node %u, port %u"
            : "Port type sent to node %u, port %u",
            static_cast<unsigned>(selected_node()), static_cast<unsigned>(selected_port + 1U));
    }
}

void toggle_monitor(lv_event_t *)
{
#if PINBALL_HAS_UPDATE_IMAGE
    if (update_step != UpdateStep::Idle) {
        return;
    }
#endif
    const bool start = !monitoring;
    const uint8_t node = start ? selected_node() : monitor_node;
    const uint8_t port = start ? selected_port : monitor_port;
    uint8_t frame[RING_SENSOR_FRAME_SIZE];
    ring_build_sensor_frame(frame, RING_COORDINATOR, node, port, start ? 1 : 0);
    if (!send_ring_frame(frame, sizeof frame)) {
        lv_label_set_text(status_label, "UART send failed");
        return;
    }

    log_ring_tx(frame, sizeof frame);
    monitoring = start;
    lv_label_set_text(monitor_label, start ? "Stop Monitoring" : "Start Monitoring");
    if (start) {
        monitor_node = node;
        monitor_port = port;
        reading_count = 0;
        lv_label_set_text(readings_label, "Waiting for readings...");
        lv_obj_add_state(node_selector, LV_STATE_DISABLED);
        lv_obj_add_state(port_button, LV_STATE_DISABLED);
    } else {
        lv_obj_clear_state(node_selector, LV_STATE_DISABLED);
        lv_obj_clear_state(port_button, LV_STATE_DISABLED);
        if (reading_count == 0) {
            lv_label_set_text(readings_label, "No readings received");
        }
    }
}

void exit_setup(lv_event_t *event)
{
    if (monitoring) {
        toggle_monitor(event);
        if (monitoring) {
            lv_label_set_text(status_label, "Could not stop monitoring. Tap Exit to retry.");
            return;
        }
    }
    game_screen_show(event);
}

void refresh_servo_label(lv_event_t *)
{
    lv_label_set_text_fmt(servo_label, "Servo %d",
                          static_cast<int>(lv_slider_get_value(servo_slider)));
}

void send_servo_position(lv_event_t *)
{
#if PINBALL_HAS_UPDATE_IMAGE
    if (update_step != UpdateStep::Idle) {
        return;
    }
#endif
    const uint8_t node = selected_node();
    const auto position = static_cast<int8_t>(lv_slider_get_value(servo_slider));
    uint8_t frame[RING_SERVO_POSITION_FRAME_SIZE];
    ring_build_servo_position(frame, node, selected_port, position);
    if (!send_ring_frame(frame, sizeof frame)) {
        lv_label_set_text(status_label, "UART send failed");
        return;
    }
    log_ring_tx(frame, sizeof frame);
    lv_label_set_text_fmt(status_label, "Servo position %d sent to node %u, port %u",
                          static_cast<int>(position), static_cast<unsigned>(node),
                          static_cast<unsigned>(selected_port + 1U));
}

void display_sensor_reading(uint8_t node, uint8_t port, uint8_t value)
{
    if (!monitoring || node != monitor_node || port != monitor_port) {
        return;
    }
    if (reading_count < history_size) {
        ++reading_count;
    }
    for (size_t i = reading_count - 1; i > 0; --i) {
        readings[i] = readings[i - 1];
    }
    readings[0] = value;

    char text[64] = {};
    size_t used = 0;
    for (size_t i = 0; i < reading_count; ++i) {
        used += snprintf(text + used, sizeof text - used, "%s%u",
                         i == 0 ? "" : "\n", static_cast<unsigned>(readings[i]));
    }
    lv_label_set_text(readings_label, text);
    Serial.printf("Node %u Hall port %u: %u\n", static_cast<unsigned>(node),
                  static_cast<unsigned>(port + 1U), static_cast<unsigned>(value));
}

lv_obj_t *make_button(lv_obj_t *parent, const char *text, lv_coord_t x, lv_coord_t y,
                      lv_coord_t width, lv_event_cb_t callback, lv_obj_t **label_out = nullptr)
{
    lv_obj_t *button = lv_btn_create(parent);
    lv_obj_set_size(button, width, 42);
    lv_obj_set_pos(button, x, y);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    if (label_out != nullptr) {
        *label_out = label;
    }
    return button;
}

void confirm_score_reset(lv_event_t *event)
{
    lv_obj_t *dialog = lv_event_get_current_target(event);
    if (lv_msgbox_get_active_btn(dialog) == 1) {
        lv_label_set_text(status_label, game_screen_reset_high_score()
            ? "High score reset to 0" : "Could not save high score reset");
    }
    lv_msgbox_close(dialog);
}

void request_score_reset(lv_event_t *)
{
    static const char *choices[] = {"Cancel", "Reset", ""};
    lv_obj_t *dialog = lv_msgbox_create(nullptr, "Reset high score?",
        "Clear the saved high score on this board? The current score will stay the same.",
        choices, false);
    lv_obj_add_event_cb(dialog, confirm_score_reset, LV_EVENT_VALUE_CHANGED, nullptr);
    lv_obj_center(dialog);
}

void open_ota(lv_event_t *)
{
    if (!wifi_ota_enabled()) {
        lv_label_set_text(status_label, "Enable OTA routes in Wi-Fi setup first");
        return;
    }
    if (game_runtime_active() || monitoring || hall_save_node || startup_assignment_pending ||
        enumeration != Enumeration::Idle
#if PINBALL_HAS_UPDATE_IMAGE
        || update_step != UpdateStep::Idle
#endif
    ) {
        lv_label_set_text(status_label, "Finish the game and stop ring operations before updating");
        return;
    }
    coordinator_ota_open();
}

void save_hall_levels(lv_event_t *)
{
    if (hall_save_node != 0 || enumeration != Enumeration::Idle
#if PINBALL_HAS_UPDATE_IMAGE
        || update_step != UpdateStep::Idle
#endif
    ) {
        lv_label_set_text(status_label, "Wait for the current ring operation to finish");
        return;
    }
    const uint8_t node = selected_node();
    uint8_t frame[RING_SAVE_HALL_FRAME_SIZE];
    ring_build_address_frame(frame, RING_COORDINATOR, node, RING_SAVE_HALL,
                             RING_HALL_SAVE_REQUEST);
    if (!send_ring_frame(frame, sizeof frame)) {
        lv_label_set_text(status_label, "UART send failed");
        return;
    }
    log_ring_tx(frame, sizeof frame);
    hall_save_node = node;
    hall_save_started = millis();
    lv_label_set_text_fmt(status_label, "Saving all six Hall baselines on node %u...", node);
}
}

bool ring_game_send(const uint8_t *frame, size_t size)
{
#if PINBALL_HAS_UPDATE_IMAGE
    if (update_step != UpdateStep::Idle) return false;
#endif
    return send_ring_frame(frame, size);
}

void ring_game_notice(const char *message)
{
    lv_label_set_text(status_label, message);
    Serial.printf("Game: %s\n", message);
}

void led_control_screen_begin()
{
    Serial1.begin(115200, SERIAL_8N1, 18, 17);
    last_tx_ms = millis();

    lv_obj_t *screen = lv_scr_act();
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *title = lv_label_create(screen);
    lv_label_set_text(title, "Pinball Driver");
#if LV_FONT_MONTSERRAT_24
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
#endif
    lv_obj_align(title, LV_ALIGN_TOP_MID, -30, 7);
    lv_obj_t *version = lv_label_create(screen);
    lv_label_set_text_fmt(version, "ESP32 v%s", coordinator_version());
    lv_obj_align(version, LV_ALIGN_TOP_MID, -30, 38);

    node_selector = lv_dropdown_create(screen);
    lv_dropdown_set_options(node_selector, "Node 1\nNode 2\nNode 3\nNode 4");
    lv_obj_set_size(node_selector, 108, 42);
    lv_obj_set_pos(node_selector, 24, 16);
    lv_obj_add_event_cb(node_selector, query_port_type, LV_EVENT_VALUE_CHANGED, nullptr);
    port_button = make_button(screen, "Port 1", 145, 16, 100, select_next_port, &port_label);
    make_button(screen, "Assign Addresses", 613, 16, 163, start_address_assignment);

#if PINBALL_HAS_UPDATE_IMAGE
    lv_obj_t *update_label;
    make_button(screen, "", 494, 16, 106, start_update, &update_label);
    lv_label_set_text_fmt(update_label, "Update %u.%u", static_cast<unsigned>(image_major),
                          static_cast<unsigned>(image_minor));
#endif

    port_type_selector = lv_dropdown_create(screen);
    lv_dropdown_set_options(port_type_selector,
                            "Undefined\nLED only\nLED + Hall sensor\nStandard servo\nServo + position feedback");
    lv_obj_set_size(port_type_selector, 229, 42);
    lv_obj_set_pos(port_type_selector, 44, 66);
    make_button(screen, "Set Port Type", 283, 66, 131, send_port_type);
    make_button(screen, "Wi-Fi", 625, 66, 151, wifi_setup_show);
    lv_obj_t *ota_label;
    lv_obj_t *ota_button = make_button(screen, "", 425, 66, 190, open_ota, &ota_label);
    lv_obj_set_height(ota_button, 34);
    lv_label_set_text_fmt(ota_label, "ESP32 %s OTA", coordinator_version());
    lv_obj_center(ota_label);

    lv_obj_t *led_title = lv_label_create(screen);
    lv_label_set_text(led_title, "LED Color");
    lv_obj_set_pos(led_title, 44, 115);
    const char *labels[] = {"R  0", "G  0", "B  0"};
    const uint32_t colors[] = {0xC62828, 0x16834A, 0x2455C3};
    for (size_t i = 0; i < 3; ++i) {
        const lv_coord_t y = 143 + static_cast<lv_coord_t>(i) * 67;
        slider_labels[i] = lv_label_create(screen);
        lv_label_set_text(slider_labels[i], labels[i]);
        lv_obj_set_pos(slider_labels[i], 44, y);
        sliders[i] = lv_slider_create(screen);
        lv_slider_set_range(sliders[i], 0, 255);
        lv_obj_set_size(sliders[i], 310, 15);
        lv_obj_set_pos(sliders[i], 47, y + 26);
        lv_obj_set_style_bg_color(sliders[i], lv_color_hex(colors[i]), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sliders[i], lv_color_hex(colors[i]), LV_PART_KNOB);
        lv_obj_add_event_cb(sliders[i], refresh_slider_label, LV_EVENT_VALUE_CHANGED,
                            reinterpret_cast<void *>(i));
    }
    make_button(screen, "Set LED", 44, 351, 132, send_color);
    make_button(screen, "Reset High Score", 190, 351, 200, request_score_reset);

    lv_obj_t *hall_title = lv_label_create(screen);
    lv_label_set_text(hall_title, "Hall Effect Sensor");
    lv_obj_set_pos(hall_title, 425, 104);
    make_button(screen, "Start Monitoring", 425, 142, 192, toggle_monitor, &monitor_label);
    make_button(screen, "Save Hall Levels", 625, 142, 151, save_hall_levels);

    lv_obj_t *history = lv_obj_create(screen);
    lv_obj_clear_flag(history, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(history, 325, 184);
    lv_obj_set_pos(history, 425, 199);
    lv_obj_t *history_title = lv_label_create(history);
    lv_label_set_text(history_title, "Latest readings (0-255)");
    lv_obj_align(history_title, LV_ALIGN_TOP_LEFT, 0, 0);
    readings_label = lv_label_create(history);
    lv_label_set_text(readings_label, "No readings yet");
    lv_obj_align(readings_label, LV_ALIGN_TOP_LEFT, 0, 28);

    servo_label = lv_label_create(screen);
    lv_obj_set_pos(servo_label, 44, 405);
    servo_slider = lv_slider_create(screen);
    lv_slider_set_range(servo_slider, -128, 127);
    lv_obj_set_size(servo_slider, 215, 15);
    lv_obj_set_pos(servo_slider, 153, 406);
    lv_obj_add_event_cb(servo_slider, refresh_servo_label, LV_EVENT_VALUE_CHANGED, nullptr);
    refresh_servo_label(nullptr);
    make_button(screen, "Set Servo", 425, 392, 140, send_servo_position);
    make_button(screen, "Exit", 650, 392, 126, exit_setup);

    status_label = lv_label_create(screen);
    lv_label_set_text(status_label, "Ready");
    lv_obj_align(status_label, LV_ALIGN_BOTTOM_MID, 0, -24);
    query_port_type(nullptr);
    game_screen_begin(screen);
    game_runtime_begin();
    wifi_setup_begin(screen);
    startup_ms = millis();
    startup_assignment_pending = true;
}

void led_control_screen_poll()
{
    game_screen_poll();
    wifi_setup_poll();
    coordinator_ota_poll();
    game_runtime_poll();
    if (status_label == nullptr) {
        return;
    }
    if (startup_assignment_pending && millis() - startup_ms >= 1000U) {
        startup_assignment_pending = false;
        start_address_assignment(nullptr);
    }
    if (hall_save_node != 0 && millis() - hall_save_started >= 1500U) {
        lv_label_set_text_fmt(status_label, "Node %u Hall save timed out; requires firmware 1.6+",
                              hall_save_node);
        hall_save_node = 0;
    }
    if (millis() - last_rx_ms >= RING_IDLE_GAP_MS) {
        config_rx_size = 0;
        discard_rx = false;
    }

    while (Serial1.available() > 0) {
        const uint8_t byte = static_cast<uint8_t>(Serial1.read());
        last_rx_ms = millis();
        if (discard_rx) {
            continue;
        }
        if (config_rx_size == 0 && (byte < RING_MIN_LENGTH || byte > RING_MAX_LENGTH)) {
            discard_rx = true;
            continue;
        }
        config_rx[config_rx_size++] = byte;
        if (config_rx_size != static_cast<size_t>(config_rx[0]) + 1U) {
            continue;
        }
        const uint8_t origin = config_rx[1] >> 4;
        const uint8_t dest = config_rx[1] & 0x0FU;
        const uint8_t command = config_rx[2] & 0x0FU;
        if (command == RING_ENUMERATE &&
            (enumeration == Enumeration::Check || enumeration == Enumeration::Assign)) {
            log_ring_frame("RX", config_rx, config_rx_size);
        }
        const uint16_t crc = (static_cast<uint16_t>(config_rx[config_rx_size - 2]) << 8) |
                             config_rx[config_rx_size - 1];
        if (origin == RING_COORDINATOR && crc == ring_crc16(config_rx, config_rx_size - 2)) {
            handle_enumeration_echo(config_rx, config_rx_size);
        }
        if (origin != RING_COORDINATOR) {
            if (crc != ring_crc16(config_rx, config_rx_size - 2)) {
                discard_rx = true;
            } else if (dest == RING_COORDINATOR && command == RING_SET_PORT_TYPE &&
                       config_rx_size == RING_PORT_TYPE_FRAME_SIZE &&
                       config_rx[4] <= RING_PORT_SERVO_FEEDBACK) {
                game_runtime_port_reply(origin, config_rx[3], config_rx[4]);
                if (origin == selected_node() && config_rx[3] == selected_port)
                    lv_dropdown_set_selected(port_type_selector, config_rx[4]);
            } else if (dest == RING_COORDINATOR && command == RING_SENSOR_EVENTS &&
                       config_rx_size == RING_SENSOR_EVENTS_FRAME_SIZE &&
                       config_rx[3] < 64U && config_rx[4] < 64U) {
                game_runtime_sensors(origin, config_rx[3], config_rx[4]);
            } else if (dest == RING_COORDINATOR && command == RING_SAVE_HALL &&
                       config_rx_size == RING_SAVE_HALL_FRAME_SIZE &&
                       hall_save_node != 0 && origin == hall_save_node) {
                const uint8_t result = config_rx[3];
                lv_label_set_text_fmt(status_label, result == RING_HALL_SAVED
                    ? "Node %u: Hall levels saved for all six ports"
                    : result == RING_HALL_NOT_READY
                    ? "Node %u: calibration not ready; wait and retry"
                    : "Node %u: Hall flash save failed", origin);
                Serial.printf("Node %u Hall save result: %u\n", origin, result);
                hall_save_node = 0;
            } else if (dest == RING_COORDINATOR && command == RING_MONITOR_SENSOR &&
                       config_rx_size == RING_SENSOR_FRAME_SIZE) {
                display_sensor_reading(origin, config_rx[3], config_rx[4]);
            } else if (dest == RING_COORDINATOR && command == RING_DEBUG &&
                       origin <= RING_LAST_UNICAST) {
                Serial.printf("Node %u debug: ", static_cast<unsigned>(origin));
                Serial.write(config_rx + 3, config_rx_size - 5);
                Serial.println();
            } else if (dest == RING_COORDINATOR && command == RING_NODE_CONFIG &&
                       origin <= RING_LAST_UNICAST && config_rx_size == RING_ADDRESS_FRAME_SIZE) {
                Serial.printf("Node %u config: %02X\n", static_cast<unsigned>(origin),
                              static_cast<unsigned>(config_rx[3]));
            }
        }
#if PINBALL_HAS_UPDATE_IMAGE
        if (!discard_rx && origin != RING_COORDINATOR && dest == RING_COORDINATOR) {
            handle_update_reply(origin, command, config_rx + 3, config_rx_size - 5);
        } else if (!discard_rx && origin == RING_COORDINATOR &&
                   crc == ring_crc16(config_rx, config_rx_size - 2)) {
            handle_update_echo(config_rx, config_rx_size);
        }
#endif
        config_rx_size = 0;
    }
    poll_enumeration();
    if (enumeration != Enumeration::Idle) {
        return;
    }
#if PINBALL_HAS_UPDATE_IMAGE
    poll_update();
    if (update_step != UpdateStep::Idle) {
        return;
    }
    const int diagnostic = Serial.read();
    if (diagnostic >= '1' && diagnostic < '1' + RING_NODE_COUNT) {
        // Version 0.0 cannot be newer than the installed firmware.
        uint8_t frame[] = {7, static_cast<uint8_t>(diagnostic - '1' + RING_NODE_1),
                           (RING_TTL << 4) | RING_FIRMWARE_START, 0, 0, 0, 0, 0};
        ring_write_crc(frame, sizeof frame);
        if (send_ring_frame(frame, sizeof frame)) {
            log_ring_tx(frame, sizeof frame);
        }
    } else if (diagnostic == 'a') {
        // Legacy nodes assign only unassigned addresses. This changes RAM only.
        uint8_t frame[RING_ADDRESS_FRAME_SIZE];
        ring_build_address_frame(frame, RING_COORDINATOR, RING_UNASSIGNED,
                                 RING_SET_ADDRESS, RING_NODE_1);
        if (send_ring_frame(frame, sizeof frame)) {
            log_ring_tx(frame, sizeof frame);
        }
    }
#endif
    poll_idle();
}
