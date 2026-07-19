#ifndef SLAVE_CONFIG_H
#define SLAVE_CONFIG_H

#include <Arduino.h>
#include "driver/gpio.h"

// ---------------------------------------------------------------------------
// Slave identity
// ---------------------------------------------------------------------------
// Change these values for each physical slave/end unit. The generator rewrites
// this file in copied projects and leaves the rest of the firmware unchanged.
#define SLAVE_ID 1
#define SLAVE_NAME "Slave 1"
#define DEVICE_COUNT 5

// ---------------------------------------------------------------------------
// Debug and feature flags
// ---------------------------------------------------------------------------
#define DEBUG_SLAVE 1

// First CAN/switching tests can run without current sensors connected.
// Set to 1 after sensor pins/calibration are configured.
#define ENABLE_CURRENT_SENSING 0

// Stored fault persistence is a future TODO. This first version keeps faults
// in RAM only so it compiles and runs without flash/NVS setup.
#define ENABLE_STORED_FAULTS 0

// ---------------------------------------------------------------------------
// CAN / TWAI hardware
// ---------------------------------------------------------------------------
// Real working slave prototype CAN transceiver pins.
#define CAN_TX_GPIO 22
#define CAN_RX_GPIO 21
#define CAN_TX_PIN ((gpio_num_t)CAN_TX_GPIO)
#define CAN_RX_PIN ((gpio_num_t)CAN_RX_GPIO)

// Keep master and slave at 25 kbit/s unless explicitly changed.
#define CAN_SPEED_25KBPS 1

// Existing working prototype CAN IDs.
#define LEGACY_MASTER_TX_ID 0x12
#define LEGACY_SLAVE_TX_ID 0x11

// NO_ACK mode is a single-node self-test mode: it lets a lone TWAI controller
// consider a frame "sent" with no other node on the bus to ACK it. On a real
// two-board bus it removes CAN's hardware-level delivery guarantee/retry, so
// a frame the other side's driver doesn't happen to catch (e.g. RX queue
// momentarily full) is gone with no recovery. Must be 0 for real hardware;
// both master and slave must agree (NORMAL requires an ACKing partner).
#define CAN_USE_NO_ACK_MODE 0

// twai_transmit() with a 0-tick timeout returns immediately (and drops the
// frame) if the TX queue is momentarily full, which a fast burst of
// discovery/name-chunk frames can trigger at 25 kbps. Give each attempt a
// short bounded wait, retry a small bounded number of times, and pace
// consecutive NAME_CHUNK frames so the queue has time to drain.
#define CAN_TX_TIMEOUT_MS 5UL
#define CAN_TX_MAX_RETRIES 3
#define CAN_TX_RETRY_GAP_MS 2UL
#define NAME_CHUNK_TX_GAP_MS 2UL

// ---------------------------------------------------------------------------
// Device behavior
// ---------------------------------------------------------------------------
#define MAX_DEVICES_PER_SLAVE 5
#define OUTPUT_ACTIVE_HIGH 1
#define CURRENT_TRIP_TIME_MS 0UL
#define CURRENT_ZERO_CLAMP_A 0.03f
#define HEARTBEAT_INTERVAL_MS 1000UL
#define LOOP_IDLE_DELAY_MS 50UL

// GPIO 6-11 are connected to ESP32 internal SPI flash and must not be used.
static const int8_t DEVICE_OUTPUT_PINS[DEVICE_COUNT] = {
  33,
  25,
  26,
  27,
  13
};

static const int8_t DEVICE_CURRENT_SENSOR_PINS[DEVICE_COUNT] = {
  36,
  39,
  34,
  35,
  32
};

static const char * const DEVICE_NAMES[DEVICE_COUNT] = {
  "Device 1",
  "Device 2",
  "Device 3",
  "Device 4",
  "Device 5"
};

static const float DEVICE_CURRENT_LIMIT_A[DEVICE_COUNT] = {
  5.0f,
  5.0f,
  5.0f,
  5.0f,
  5.0f
};

static const bool DEVICE_DEFAULT_ON[DEVICE_COUNT] = {
  false,
  false,
  false,
  false,
  false
};

// currentMvPerAmp/currentOffsetMv are only used when ENABLE_CURRENT_SENSING=1.
// Replace these placeholder calibration values after the sensor model and
// measured zero-current offsets are confirmed.
static const float DEVICE_CURRENT_OFFSET_MV[DEVICE_COUNT] = {
  0.0f,
  0.0f,
  0.0f,
  0.0f,
  0.0f
};

static const float DEVICE_CURRENT_MV_PER_AMP[DEVICE_COUNT] = {
  185.0f,
  185.0f,
  185.0f,
  185.0f,
  185.0f
};

static const bool DEVICE_STORED_FAULT[DEVICE_COUNT] = {
  false,
  false,
  false,
  false,
  false
};

#if DEVICE_COUNT < 1 || DEVICE_COUNT > MAX_DEVICES_PER_SLAVE
#error "DEVICE_COUNT must be between 1 and MAX_DEVICES_PER_SLAVE"
#endif

#if DEBUG_SLAVE
#define SLAVE_LOG(...) Serial.printf(__VA_ARGS__)
#else
#define SLAVE_LOG(...)
#endif

#endif
