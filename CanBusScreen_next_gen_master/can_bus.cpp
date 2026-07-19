#include "can_bus.h"

#include "driver/twai.h"
#include <Arduino.h>
#include <string.h>

// CAN application protocol, prototype v1:
//
// Legacy text mode is preserved for the current working slave:
//   TX: "sw1on".."sw5on", "sw1off".."sw5off" on CAN ID 0x12
//   RX: "on1", "off1", "over1".."over5" from any standard 11-bit ID
//
// Next-gen binary mode uses 11-bit CAN IDs and 8-byte payloads.
// Slave ID is encoded in the low bits of the CAN identifier:
//   Master -> slave: 0x500 + slave_id
//   Slave  -> master: 0x580 + slave_id
//
// Payload byte 0 is the message type. The master scans SLAVE_ID_MIN..SLAVE_ID_MAX
// and sends DISCOVERY_REQ to each candidate ID. Slaves that do not respond are
// not added to the master model and do not get UI pages.
//   0x01 DISCOVERY_REQ      [type, proto, seq, 0, 0, 0, 0, 0]
//   0x02 DEVICE_CMD         [type, seq, device(1..5), desired(0/1), 0..]
//   0x03 CLEAR_FAULT_REQ    [type, seq, device(1..5), 0..]
//   0x81 DISCOVERY_INFO     [type, proto, device_count, state_bits, fault_bits, 0..]
//   0x82 NAME_CHUNK         [type, target(0=slave,1..5=device), offset, chars...]
//   0x83 DEVICE_STATUS      [type, seq, device(1..5), state(0/1), fault_code, 0..]
//   0x84 FAULT_REPORT       [type, device(1..5), fault_code, 0..]
//   0x85 HEARTBEAT          [type, state_bits, fault_bits, 0..]
//   0x86 CLEAR_FAULT_ACK    [type, seq, device(1..5), success(0/1), 0..]
//
// TODO: Extend discovery payloads with max-current settings and default startup
// states. These fields already exist in DeviceInfo but are not on the wire yet.
//
// Security/authentication is intentionally out of scope for this prototype.

static const gpio_num_t CAN_TX = GPIO_NUM_1;
static const gpio_num_t CAN_RX = GPIO_NUM_2;

static const uint32_t LEGACY_CMD_ID = 0x12;
static const uint32_t NEXTGEN_TX_BASE = 0x500;
static const uint32_t NEXTGEN_RX_BASE = 0x580;
static const uint32_t NEXTGEN_ID_MASK = 0x7C0;
static const uint8_t NEXTGEN_PROTOCOL_VERSION = 1;

static const uint8_t MSG_DISCOVERY_REQ = 0x01;
static const uint8_t MSG_DEVICE_CMD = 0x02;
static const uint8_t MSG_CLEAR_FAULT_REQ = 0x03;
static const uint8_t MSG_NAME_REQUEST = 0x04;
static const uint8_t MSG_DISCOVERY_INFO = 0x81;
static const uint8_t MSG_NAME_CHUNK = 0x82;
static const uint8_t MSG_DEVICE_STATUS = 0x83;
static const uint8_t MSG_FAULT_REPORT = 0x84;
static const uint8_t MSG_HEARTBEAT = 0x85;
static const uint8_t MSG_CLEAR_FAULT_ACK = 0x86;

static const uint8_t DISCOVERY_RETRIES = 2;
static const uint32_t DISCOVERY_RESPONSE_TIMEOUT_MS = 120;

static bool can_ok = false;
static CanBusEventHandler g_event_handler = nullptr;
static uint8_t g_sequence = 1;

static bool g_discovery_active = false;
static uint8_t g_discovery_slave_id = SLAVE_ID_MIN;
static uint8_t g_discovery_retry = 0;
static uint32_t g_discovery_sent_at_ms = 0;
static uint8_t g_discovery_sequence = 0;

#if CAN_DEBUG
#define CAN_LOG(...) Serial.printf(__VA_ARGS__)
#else
#define CAN_LOG(...)
#endif

static uint8_t next_sequence()
{
  g_sequence++;
  if (g_sequence == 0) g_sequence = 1;
  return g_sequence;
}

static void emit_event(const CanBusEvent &event)
{
  if (g_event_handler) g_event_handler(event);
}

static bool can_send_frame(uint32_t id, const uint8_t *data, uint8_t len)
{
  if (!can_ok || !data || len > 8) return false;

  twai_message_t msg = {};
  msg.identifier = id;
  msg.extd = 0;
  msg.rtr = 0;
  msg.data_length_code = len;

  for (uint8_t i = 0; i < len; i++) msg.data[i] = data[i];

  esp_err_t result = twai_transmit(&msg, 0);
  if (result != ESP_OK) {
    CAN_LOG("CAN TX failed id=0x%03lX err=%d\n", (unsigned long)id, (int)result);
    return false;
  }

  return true;
}

static bool can_send_text(const char *txt)
{
  if (!txt) return false;

  uint8_t data[8] = {0};
  uint8_t len = 0;
  while (txt[len] != '\0' && len < sizeof(data)) {
    data[len] = (uint8_t)txt[len];
    len++;
  }

  return can_send_frame(LEGACY_CMD_ID, data, len);
}

static uint8_t slave_id_from_rx_identifier(uint32_t identifier)
{
  if ((identifier & NEXTGEN_ID_MASK) != NEXTGEN_RX_BASE) return 0;
  return (uint8_t)(identifier - NEXTGEN_RX_BASE);
}

static void send_discovery_request(uint8_t slaveId)
{
  uint8_t payload[8] = {
    MSG_DISCOVERY_REQ,
    NEXTGEN_PROTOCOL_VERSION,
    g_discovery_sequence,
    0, 0, 0, 0, 0
  };
  can_send_frame(NEXTGEN_TX_BASE + slaveId, payload, sizeof(payload));
  g_discovery_sent_at_ms = millis();
  CAN_LOG("[DISCOVERY] query slave=%u retry=%u seq=%u\n",
          slaveId,
          g_discovery_retry,
          g_discovery_sequence);
}

static void advance_discovery_after_response(uint8_t slaveId)
{
  if (!g_discovery_active || slaveId != g_discovery_slave_id) return;

  g_discovery_slave_id++;
  g_discovery_sent_at_ms = 0;
  g_discovery_retry = 0;
  CAN_LOG("[DISCOVERY] response accepted slave=%u next=%u\n",
          slaveId,
          g_discovery_slave_id);

  if (g_discovery_slave_id > SLAVE_ID_MAX) {
    g_discovery_active = false;
    CAN_LOG("[DISCOVERY] complete\n");
  }
}

static bool parse_legacy_rx(const twai_message_t &rx, const char *text, uint8_t len)
{
  (void)rx;

  CanBusEvent event = {};
  event.slaveId = MASTER_LEGACY_SLAVE_ID;

  if (len >= 3 && strncmp(text, "on", 2) == 0 && text[2] >= '1' && text[2] <= '5') {
    event.type = CanEventType::LegacyDeviceStatus;
    event.deviceIndex = (uint8_t)(text[2] - '1');
    event.on = true;
    event.success = true;
    emit_event(event);
    return true;
  }

  if (len >= 4 && strncmp(text, "off", 3) == 0 && text[3] >= '1' && text[3] <= '5') {
    event.type = CanEventType::LegacyDeviceStatus;
    event.deviceIndex = (uint8_t)(text[3] - '1');
    event.on = false;
    event.success = true;
    emit_event(event);
    return true;
  }

  if (len >= 5 && strncmp(text, "over", 4) == 0 && text[4] >= '1' && text[4] <= '5') {
    event.type = CanEventType::LegacyFault;
    event.deviceIndex = (uint8_t)(text[4] - '1');
    event.success = true;
    emit_event(event);
    return true;
  }

  return false;
}

static void parse_nextgen_rx(const twai_message_t &rx)
{
  uint8_t slaveId = slave_id_from_rx_identifier(rx.identifier);
  if (slaveId == 0 || rx.data_length_code == 0) return;

  const uint8_t *data = rx.data;
  uint8_t len = rx.data_length_code;
  CanBusEvent event = {};
  event.slaveId = slaveId;
  event.success = true;

  switch (data[0]) {
    case MSG_DISCOVERY_INFO:
      if (len < 5) break;
      CAN_LOG("[DISCOVERY] info rx slave=%u devices=%u state=0x%02X fault=0x%02X\n",
              slaveId,
              data[2],
              data[3],
              data[4]);
      event.type = CanEventType::DiscoveryResponse;
      event.deviceCount = data[2];
      event.stateBits = data[3];
      event.faultBits = data[4];
      emit_event(event);
      advance_discovery_after_response(slaveId);
      break;

    case MSG_NAME_CHUNK:
      if (len < 3) break;
      event.type = CanEventType::NameChunk;
      event.nameTarget = data[1];
      event.nameOffset = data[2];
      event.nameLength = len - 3;
      if (event.nameLength > sizeof(event.nameChunk) - 1) {
        event.nameLength = sizeof(event.nameChunk) - 1;
      }
      if (event.nameLength > 0) {
        memcpy(event.nameChunk, &data[3], event.nameLength);
      }
      event.nameChunk[event.nameLength] = '\0';
      CAN_LOG("[DISCOVERY] name chunk rx slave=%u target=%u offset=%u len=%u raw=\"%s\"\n",
              slaveId,
              event.nameTarget,
              event.nameOffset,
              event.nameLength,
              event.nameChunk);
      emit_event(event);
      break;

    case MSG_DEVICE_STATUS:
      if (len < 5) break;
      event.type = CanEventType::DeviceStatus;
      event.sequence = data[1];
      event.deviceIndex = data[2] > 0 ? data[2] - 1 : 0xFF;
      event.on = data[3] != 0;
      event.faultBits = data[4];
      emit_event(event);
      break;

    case MSG_FAULT_REPORT:
      if (len < 3) break;
      event.type = CanEventType::FaultReport;
      event.deviceIndex = data[1] > 0 ? data[1] - 1 : 0xFF;
      event.faultBits = data[2];
      emit_event(event);
      break;

    case MSG_HEARTBEAT:
      if (len < 3) break;
      CAN_LOG("[DISCOVERY] heartbeat rx slave=%u state=0x%02X fault=0x%02X\n",
              slaveId,
              data[1],
              data[2]);
      event.type = CanEventType::Heartbeat;
      event.stateBits = data[1];
      event.faultBits = data[2];
      emit_event(event);
      advance_discovery_after_response(slaveId);
      break;

    case MSG_CLEAR_FAULT_ACK:
      if (len < 4) break;
      event.type = CanEventType::ClearFaultAck;
      event.sequence = data[1];
      event.deviceIndex = data[2] > 0 ? data[2] - 1 : 0xFF;
      event.success = data[3] != 0;
      emit_event(event);
      break;

    default:
      event.type = CanEventType::ProtocolError;
      event.success = false;
      emit_event(event);
      break;
  }
}

static void discovery_tick()
{
  if (!g_discovery_active || !can_ok) return;

  if (g_discovery_sent_at_ms == 0) {
    g_discovery_retry = 0;
    g_discovery_sequence = next_sequence();
    send_discovery_request(g_discovery_slave_id);
    return;
  }

  if (millis() - g_discovery_sent_at_ms < DISCOVERY_RESPONSE_TIMEOUT_MS) return;

  if (g_discovery_retry < DISCOVERY_RETRIES) {
    g_discovery_retry++;
    send_discovery_request(g_discovery_slave_id);
    return;
  }

  g_discovery_slave_id++;
  g_discovery_sent_at_ms = 0;
  g_discovery_retry = 0;

  if (g_discovery_slave_id > SLAVE_ID_MAX) {
    g_discovery_active = false;
    CAN_LOG("[DISCOVERY] complete\n");
  }
}

void can_init()
{
  // NORMAL mode gives CAN's hardware ACK/retry between the two real boards.
  // NO_ACK is a single-node self-test mode; using it here silently drops any
  // frame the other side's driver doesn't happen to catch.
  twai_general_config_t g_config =
      TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX, CAN_RX, TWAI_MODE_NORMAL);
  // Default rx_queue_len is small (~5) and a discovery/name-chunk burst can
  // exceed it if loop() is briefly busy (e.g. LVGL work); give it headroom.
  g_config.rx_queue_len = 32;
  twai_timing_config_t t_config = TWAI_TIMING_CONFIG_25KBITS();
  twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

  if (twai_driver_install(&g_config, &t_config, &f_config) != ESP_OK) {
    can_ok = false;
    CAN_LOG("[CAN] driver install failed\n");
    return;
  }

  if (twai_start() != ESP_OK) {
    twai_driver_uninstall();
    can_ok = false;
    CAN_LOG("[CAN] start failed\n");
    return;
  }

  can_ok = true;
  CAN_LOG("[CAN] initialized\n");
}

void can_set_event_handler(CanBusEventHandler handler)
{
  g_event_handler = handler;
}

void can_start_discovery()
{
  g_discovery_active = true;
  g_discovery_slave_id = SLAVE_ID_MIN;
  g_discovery_retry = 0;
  g_discovery_sent_at_ms = 0;
  g_discovery_sequence = 0;
  CAN_LOG("[DISCOVERY] start range=%u..%u\n", SLAVE_ID_MIN, SLAVE_ID_MAX);
}

bool can_discovery_active()
{
  return g_discovery_active;
}

void can_process()
{
  if (!can_ok) return;

  discovery_tick();

  twai_message_t rx = {};
  while (twai_receive(&rx, 0) == ESP_OK) {
    char text[9] = {0};
    uint8_t len = rx.data_length_code;
    if (len > 8) len = 8;
    for (uint8_t i = 0; i < len; i++) text[i] = (char)rx.data[i];

    CAN_LOG("[CAN] RX id=0x%03lX dlc=%u data=\"%s\"\n",
            (unsigned long)rx.identifier,
            len,
            text);

    if (parse_legacy_rx(rx, text, len)) continue;
    parse_nextgen_rx(rx);
  }
}

void can_send_sw(uint8_t sw_num, bool on)
{
  if (sw_num < 1 || sw_num > MASTER_MAX_DEVICES_PER_SLAVE) return;

  char msg[8] = {0};
  msg[0] = 's';
  msg[1] = 'w';
  msg[2] = char('0' + sw_num);

  if (on) {
    msg[3] = 'o';
    msg[4] = 'n';
  } else {
    msg[3] = 'o';
    msg[4] = 'f';
    msg[5] = 'f';
  }

  can_send_text(msg);
}

uint8_t can_send_device_command(uint8_t slaveId, uint8_t deviceIndex, bool on)
{
  uint8_t sequence = next_sequence();
  SlaveInfo *slave = master_model_find_slave(slaveId);

  if (slave && slave->protocol == SlaveProtocol::LegacyText) {
    can_send_sw(deviceIndex + 1, on);
    return sequence;
  }

  uint8_t payload[8] = {
    MSG_DEVICE_CMD,
    sequence,
    (uint8_t)(deviceIndex + 1),
    (uint8_t)(on ? 1 : 0),
    0, 0, 0, 0
  };
  can_send_frame(NEXTGEN_TX_BASE + slaveId, payload, sizeof(payload));
  return sequence;
}

uint8_t can_send_clear_fault(uint8_t slaveId, uint8_t deviceIndex)
{
  uint8_t sequence = next_sequence();

  uint8_t payload[8] = {
    MSG_CLEAR_FAULT_REQ,
    sequence,
    (uint8_t)(deviceIndex + 1),
    0, 0, 0, 0, 0
  };
  can_send_frame(NEXTGEN_TX_BASE + slaveId, payload, sizeof(payload));
  return sequence;
}

bool can_request_name(uint8_t slaveId, uint8_t target)
{
  uint8_t payload[8] = { MSG_NAME_REQUEST, target, 0, 0, 0, 0, 0, 0 };
  bool ok = can_send_frame(NEXTGEN_TX_BASE + slaveId, payload, 2);
  CAN_LOG("[NAME] request slave=%u target=%u ok=%u\n", slaveId, target, ok ? 1 : 0);
  return ok;
}
