#ifndef PINBALL_RING_FRAME_H
#define PINBALL_RING_FRAME_H

#include <stddef.h>
#include <stdint.h>

enum {
    RING_COORDINATOR = 0,
    RING_NODE_1 = 1,
    RING_LAST_UNICAST = 13,
    RING_MULTICAST = 14,
    RING_UNASSIGNED = 15,
    RING_NODE_COUNT = 4,
    RING_ASSIGNMENT_TTL = 15,
    RING_IDLE = 0,
    RING_IDLE_FRAME_SIZE = 5,
    RING_SET_ADDRESS = 1,
    RING_ENUMERATE = 7,
    RING_SAVE_HALL = 8,
    RING_SAVE_HALL_FRAME_SIZE = 6,
    RING_HALL_SAVE_REQUEST = 0,
    RING_HALL_SAVED = 1,
    RING_HALL_NOT_READY = 2,
    RING_HALL_WRITE_FAILED = 3,
    RING_SENSOR_EVENTS = 9,
    RING_SENSOR_EVENTS_FRAME_SIZE = 7,
    RING_ENUMERATE_CHECK = 0x80,
    RING_NODE_CONFIG = 2,
    RING_ADDRESS_FRAME_SIZE = 6,
    RING_TTL = 5,
    RING_SET_PORT_TYPE = 3,
    RING_PORT_TYPE_FRAME_SIZE = 7,
    RING_SET_LED = 4,
    RING_MONITOR_SENSOR = 5,
    RING_SENSOR_FRAME_SIZE = 7,
    RING_SENSOR_PERIOD_MS = 250,
    RING_SET_SERVO_POSITION = 6,
    RING_SERVO_POSITION_FRAME_SIZE = 7,
    RING_DEBUG = 13,
    RING_LED_COUNT = 6,
    RING_MIN_LENGTH = 4,
    RING_MAX_LENGTH = 134,
    RING_LED_FRAME_SIZE = 9,
    RING_IDLE_GAP_MS = 20
};

enum {
    RING_PORT_UNDEFINED = 0,
    RING_PORT_LED = 1,
    RING_PORT_LED_HALL = 2,
    RING_PORT_SERVO = 3,
    RING_PORT_SERVO_FEEDBACK = 4
};

static inline uint16_t ring_crc16(const uint8_t *bytes, size_t count)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < count; ++i) {
        crc ^= (uint16_t)bytes[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000U) ? 0x1021U : 0U));
        }
    }
    return crc;
}

static inline void ring_write_crc(uint8_t *frame, size_t size)
{
    const uint16_t crc = ring_crc16(frame, size - 2);
    frame[size - 2] = (uint8_t)(crc >> 8);
    frame[size - 1] = (uint8_t)crc;
}

static inline void ring_build_idle(uint8_t *frame)
{
    frame[0] = RING_IDLE_FRAME_SIZE - 1;
    frame[1] = (RING_COORDINATOR << 4) | RING_MULTICAST;
    frame[2] = (RING_NODE_COUNT << 4) | RING_IDLE;
    ring_write_crc(frame, RING_IDLE_FRAME_SIZE);
}

static inline void ring_build_address_frame(uint8_t *frame, uint8_t source,
                                            uint8_t destination, uint8_t command,
                                            uint8_t payload)
{
    frame[0] = RING_ADDRESS_FRAME_SIZE - 1;
    frame[1] = (uint8_t)((source << 4) | destination);
    frame[2] = (RING_ASSIGNMENT_TTL << 4) | command;
    frame[3] = payload;
    ring_write_crc(frame, RING_ADDRESS_FRAME_SIZE);
}

static inline void ring_build_port_type(uint8_t *frame, uint8_t source,
                                        uint8_t destination, uint8_t index, uint8_t type)
{
    frame[0] = RING_PORT_TYPE_FRAME_SIZE - 1;
    frame[1] = (uint8_t)((source << 4) | destination);
    frame[2] = (RING_TTL << 4) | RING_SET_PORT_TYPE;
    frame[3] = index;
    frame[4] = type;
    ring_write_crc(frame, RING_PORT_TYPE_FRAME_SIZE);
}

/* A complete lap returns the next address and one remaining hop. */
static inline void ring_build_enumeration(uint8_t *frame, uint8_t mode)
{
    ring_build_address_frame(frame, RING_COORDINATOR, RING_MULTICAST,
                             RING_ENUMERATE, mode | RING_NODE_1);
    frame[2] = (RING_TTL << 4) | RING_ENUMERATE;
    ring_write_crc(frame, RING_ADDRESS_FRAME_SIZE);
}

static inline int ring_advance_enumeration(uint8_t *frame)
{
    const uint8_t ttl = frame[2] >> 4;
    const uint8_t address = frame[3] & 0x7fU;
    if (ttl <= 1U || ttl > RING_TTL || address != RING_TTL - ttl + RING_NODE_1 ||
        address > RING_NODE_COUNT) {
        return 0;
    }
    frame[2] -= 1U << 4;
    ++frame[3];
    ring_write_crc(frame, RING_ADDRESS_FRAME_SIZE);
    return 1;
}

static inline void ring_build_set_led(uint8_t *frame, uint8_t destination, uint8_t index,
                                     uint8_t red, uint8_t green, uint8_t blue)
{
    frame[0] = RING_LED_FRAME_SIZE - 1;
    frame[1] = (RING_COORDINATOR << 4) | destination;
    frame[2] = (RING_TTL << 4) | RING_SET_LED;
    frame[3] = index;
    frame[4] = red;
    frame[5] = green;
    frame[6] = blue;
    ring_write_crc(frame, RING_LED_FRAME_SIZE);
}

static inline void ring_build_sensor_frame(uint8_t *frame, uint8_t origin,
                                           uint8_t destination, uint8_t index,
                                           uint8_t value)
{
    frame[0] = RING_SENSOR_FRAME_SIZE - 1;
    frame[1] = (uint8_t)((origin << 4) | destination);
    frame[2] = (RING_TTL << 4) | RING_MONITOR_SENSOR;
    frame[3] = index;
    frame[4] = value;
    ring_write_crc(frame, RING_SENSOR_FRAME_SIZE);
}

static inline void ring_build_servo_position(uint8_t *frame, uint8_t destination,
                                             uint8_t index, int8_t position)
{
    frame[0] = RING_SERVO_POSITION_FRAME_SIZE - 1;
    frame[1] = (RING_COORDINATOR << 4) | destination;
    frame[2] = (RING_TTL << 4) | RING_SET_SERVO_POSITION;
    frame[3] = index;
    frame[4] = (uint8_t)position;
    ring_write_crc(frame, RING_SERVO_POSITION_FRAME_SIZE);
}

#endif
