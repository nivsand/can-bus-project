#include "slave_protocol.h"

#include "slave_can.h"
#include "slave_config.h"
#include "slave_device.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Protocol overview
// ---------------------------------------------------------------------------
// Primary next-generation protocol: compact binary frames compatible with the
// current master project. Classic CAN/TWAI only carries 8 data bytes, so long
// text examples such as "INFO:1:FrontBox:5" require a future fragmentation
// layer. This firmware sends names in NAME_CHUNK binary frames.
//
// CAN IDs:
//   Master -> this slave: 0x500 + SLAVE_ID
//   This slave -> master: 0x580 + SLAVE_ID
//
// Binary payloads:
//   0x01 DISCOVERY_REQ      [type, proto, seq, 0, 0, 0, 0, 0]
//   0x02 DEVICE_CMD         [type, seq, device(1..5), desired(0/1), 0..]
//   0x03 CLEAR_FAULT_REQ    [type, seq, device(1..5), 0..]
//   0x04 NAME_REQUEST       [type, target(0=slave,1..5=device), 0..]
//   0x81 DISCOVERY_INFO     [type, proto, device_count, state_bits, fault_bits, 0..]
//   0x82 NAME_CHUNK         [type, target(0=slave,1..5=device), offset, up to 5 chars]
//   0x83 DEVICE_STATUS      [type, seq, device(1..5), state(0/1), fault_code, 0..]
//   0x84 FAULT_REPORT       [type, device(1..5), fault_code, 0..]
//   0x85 HEARTBEAT          [type, state_bits, fault_bits, 0..]
//   0x86 CLEAR_FAULT_ACK    [type, seq, device(1..5), success(0/1), 0..]
//
// Text/legacy support:
//   RX "DISC:<id>"          diagnostic discovery trigger; replies binary info/name chunks
//   RX "S:<id>:<dev>:<0/1>" compact text set command for classic CAN
//   RX "FIX:<id>:<dev>"     compact text fault clear command
//   RX "sw1on"/"sw1off"     old prototype command
//   TX "on1"/"off1"/"over1" old prototype status/fault
//   TX "HB:<id>"            short diagnostic heartbeat

static const uint32_t NEXTGEN_TX_ID = 0x500 + SLAVE_ID;
static const uint32_t NEXTGEN_RX_ID = 0x580 + SLAVE_ID;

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

static uint32_t g_lastHeartbeatMs = 0;

static uint8_t state_bits()
{
  uint8_t bits = 0;
  for (uint8_t i = 0; i < slave_device_count(); i++) {
    if (slave_device_is_on(i)) bits |= (1 << i);
  }
  return bits;
}

static uint8_t fault_bits()
{
  uint8_t bits = 0;
  for (uint8_t i = 0; i < slave_device_count(); i++) {
    if (slave_device_is_fault(i)) bits |= (1 << i);
  }
  return bits;
}

static void send_legacy_state(uint8_t deviceIndex)
{
  char msg[5] = {0};
  if (slave_device_is_on(deviceIndex)) {
    snprintf(msg, sizeof(msg), "on%u", deviceIndex + 1);
  } else {
    snprintf(msg, sizeof(msg), "off%u", deviceIndex + 1);
  }
  slave_can_send_text(LEGACY_SLAVE_TX_ID, msg);
}

static void send_binary_device_status(uint8_t deviceIndex, uint8_t sequence)
{
  if (!slave_device_valid_index(deviceIndex)) return;

  uint8_t payload[8] = {
    MSG_DEVICE_STATUS,
    sequence,
    (uint8_t)(deviceIndex + 1),
    (uint8_t)(slave_device_is_on(deviceIndex) ? 1 : 0),
    (uint8_t)(slave_device_is_fault(deviceIndex) ? 1 : 0),
    0, 0, 0
  };
  slave_can_send(NEXTGEN_RX_ID, payload, sizeof(payload));
}

static void send_name_chunks(uint8_t target, const char *name)
{
  if (!name) return;

  uint8_t len = (uint8_t)strlen(name);
  for (uint8_t offset = 0; offset < len; offset += 5) {
    uint8_t payload[8] = {MSG_NAME_CHUNK, target, offset, 0, 0, 0, 0, 0};
    uint8_t chunkLen = len - offset;
    if (chunkLen > 5) chunkLen = 5;
    memcpy(&payload[3], &name[offset], chunkLen);
    bool sent = slave_can_send(NEXTGEN_RX_ID, payload, (uint8_t)(3 + chunkLen));
    SLAVE_LOG("NAME_CHUNK tx slave=%u target=%u offset=%u text=\"%.*s\" ok=%u\n",
              SLAVE_ID, target, offset, chunkLen, &name[offset], sent ? 1 : 0);
    delay(NAME_CHUNK_TX_GAP_MS);
  }

  if (len == 0 || (len % 5) == 0) {
    uint8_t terminator[3] = {MSG_NAME_CHUNK, target, len};
    bool sent = slave_can_send(NEXTGEN_RX_ID, terminator, sizeof(terminator));
    SLAVE_LOG("NAME_CHUNK terminator tx slave=%u target=%u offset=%u ok=%u\n",
              SLAVE_ID, target, len, sent ? 1 : 0);
    delay(NAME_CHUNK_TX_GAP_MS);
  }
}

static void send_name_for_target(uint8_t target)
{
  if (target == 0) {
    send_name_chunks(0, SLAVE_NAME);
    return;
  }

  uint8_t deviceIndex = target - 1;
  if (deviceIndex >= slave_device_count()) return;
  send_name_chunks(target, slave_device_name(deviceIndex));
}

static void send_discovery_info()
{
  uint8_t payload[8] = {
    MSG_DISCOVERY_INFO,
    NEXTGEN_PROTOCOL_VERSION,
    slave_device_count(),
    state_bits(),
    fault_bits(),
    0, 0, 0
  };

  if (!slave_can_send(NEXTGEN_RX_ID, payload, sizeof(payload))) {
    SLAVE_LOG("DISCOVERY_INFO dropped for slave %u\n", SLAVE_ID);
  }
  delay(NAME_CHUNK_TX_GAP_MS);

  send_name_for_target(0);
  for (uint8_t i = 0; i < slave_device_count(); i++) {
    send_name_for_target(i + 1);
  }

  SLAVE_LOG("Discovery response sent for slave %u\n", SLAVE_ID);
}

static void send_heartbeat()
{
  uint8_t payload[8] = {
    MSG_HEARTBEAT,
    state_bits(),
    fault_bits(),
    0, 0, 0, 0, 0
  };
  slave_can_send(NEXTGEN_RX_ID, payload, sizeof(payload));

  char hb[8] = {0};
  snprintf(hb, sizeof(hb), "HB:%u", SLAVE_ID);
  slave_can_send_text(LEGACY_SLAVE_TX_ID, hb);
}

void slave_protocol_send_fault_report(uint8_t deviceIndex)
{
  if (!slave_device_valid_index(deviceIndex)) return;

  uint8_t payload[8] = {
    MSG_FAULT_REPORT,
    (uint8_t)(deviceIndex + 1),
    1,
    0, 0, 0, 0, 0
  };
  slave_can_send(NEXTGEN_RX_ID, payload, sizeof(payload));

  char legacy[8] = {0};
  snprintf(legacy, sizeof(legacy), "over%u", deviceIndex + 1);
  slave_can_send_text(LEGACY_SLAVE_TX_ID, legacy);
  SLAVE_LOG("Fault reported device %u\n", deviceIndex + 1);
}

static void handle_set_command(uint8_t deviceIndex, bool on, uint8_t sequence)
{
  if (!slave_device_valid_index(deviceIndex)) return;

  if (slave_device_is_fault(deviceIndex)) {
    slave_protocol_send_fault_report(deviceIndex);
    send_binary_device_status(deviceIndex, sequence);
    return;
  }

  if (slave_device_set_state(deviceIndex, on)) {
    send_binary_device_status(deviceIndex, sequence);
    send_legacy_state(deviceIndex);
  }
}

static void handle_clear_fault(uint8_t deviceIndex, uint8_t sequence)
{
  bool cleared = slave_device_clear_fault(deviceIndex);
  uint8_t payload[8] = {
    MSG_CLEAR_FAULT_ACK,
    sequence,
    (uint8_t)(deviceIndex + 1),
    (uint8_t)(cleared ? 1 : 0),
    0, 0, 0, 0
  };
  slave_can_send(NEXTGEN_RX_ID, payload, sizeof(payload));

  char compact[8] = {0};
  if (cleared) {
    snprintf(compact, sizeof(compact), "FX:%u:%u", SLAVE_ID, deviceIndex + 1);
  } else {
    snprintf(compact, sizeof(compact), "ER:%u:%u", SLAVE_ID, deviceIndex + 1);
  }
  slave_can_send_text(LEGACY_SLAVE_TX_ID, compact);
}

static void handle_binary_frame(const SlaveCanFrame &frame)
{
  if (frame.id != NEXTGEN_TX_ID || frame.dlc == 0) return;

  const uint8_t *data = frame.data;
  switch (data[0]) {
    case MSG_DISCOVERY_REQ:
      send_discovery_info();
      break;

    case MSG_DEVICE_CMD:
      if (frame.dlc < 4 || data[2] < 1 || data[2] > slave_device_count()) return;
      handle_set_command(data[2] - 1, data[3] != 0, data[1]);
      break;

    case MSG_CLEAR_FAULT_REQ:
      if (frame.dlc < 3 || data[2] < 1 || data[2] > slave_device_count()) return;
      handle_clear_fault(data[2] - 1, data[1]);
      break;

    case MSG_NAME_REQUEST:
      if (frame.dlc < 2 || data[1] > slave_device_count()) return;
      SLAVE_LOG("NAME_REQUEST rx slave=%u target=%u\n", SLAVE_ID, data[1]);
      send_name_for_target(data[1]);
      break;

    default:
      break;
  }
}

static bool frame_to_text(const SlaveCanFrame &frame, char *out, uint8_t outSize)
{
  if (!out || outSize < 2 || frame.dlc >= outSize) return false;

  for (uint8_t i = 0; i < frame.dlc; i++) {
    if (!isprint(frame.data[i])) return false;
    out[i] = (char)frame.data[i];
  }
  out[frame.dlc] = '\0';
  return true;
}

static bool parse_u8(const char *text, uint8_t &value)
{
  if (!text || *text == '\0') return false;

  char *end = nullptr;
  unsigned long parsed = strtoul(text, &end, 10);
  if (*end != '\0' || parsed > 255) return false;

  value = (uint8_t)parsed;
  return true;
}

static bool next_token(char *&cursor, char *&token)
{
  if (!cursor) return false;
  token = cursor;
  char *sep = strchr(cursor, ':');
  if (sep) {
    *sep = '\0';
    cursor = sep + 1;
  } else {
    cursor = nullptr;
  }
  return true;
}

static void handle_compact_set(char *text)
{
  // S:<slave_id>:<device_index>:<0|1>
  char *cursor = text;
  char *token = nullptr;
  uint8_t id = 0;
  uint8_t device = 0;
  uint8_t desired = 0;

  next_token(cursor, token); // S
  if (!next_token(cursor, token) || !parse_u8(token, id) || id != SLAVE_ID) return;
  if (!next_token(cursor, token) || !parse_u8(token, device)) return;
  if (!next_token(cursor, token) || !parse_u8(token, desired)) return;
  if (device < 1 || device > slave_device_count()) return;

  handle_set_command(device - 1, desired != 0, 0);
}

static void handle_fix_text(char *text)
{
  // FIX:<slave_id>:<device_index>
  char *cursor = text;
  char *token = nullptr;
  uint8_t id = 0;
  uint8_t device = 0;

  next_token(cursor, token); // FIX
  if (!next_token(cursor, token) || !parse_u8(token, id) || id != SLAVE_ID) return;
  if (!next_token(cursor, token) || !parse_u8(token, device)) return;
  if (device < 1 || device > slave_device_count()) return;

  handle_clear_fault(device - 1, 0);
}

static void handle_discovery_text(const char *text)
{
  // DISC:<slave_id>
  uint8_t id = 0;
  if (!parse_u8(text + 5, id) || id != SLAVE_ID) return;
  send_discovery_info();
}

static void handle_legacy_switch(const char *text)
{
  // sw1on / sw1off ... sw5on / sw5off
  if (strncmp(text, "sw", 2) != 0) return;
  if (text[2] < '1' || text[2] > '0' + slave_device_count()) return;

  uint8_t deviceIndex = (uint8_t)(text[2] - '1');
  if (strcmp(&text[3], "on") == 0) {
    handle_set_command(deviceIndex, true, 0);
  } else if (strcmp(&text[3], "off") == 0) {
    handle_set_command(deviceIndex, false, 0);
  }
}

static void handle_text_frame(const SlaveCanFrame &frame)
{
  if (frame.id != LEGACY_MASTER_TX_ID && frame.id != NEXTGEN_TX_ID) return;

  char text[9] = {0};
  if (!frame_to_text(frame, text, sizeof(text))) return;

  SLAVE_LOG("RX text id=0x%03lX \"%s\"\n", (unsigned long)frame.id, text);

  if (strncmp(text, "DISC:", 5) == 0) {
    handle_discovery_text(text);
    return;
  }

  if (strncmp(text, "S:", 2) == 0) {
    handle_compact_set(text);
    return;
  }

  if (strncmp(text, "FIX:", 4) == 0) {
    handle_fix_text(text);
    return;
  }

  handle_legacy_switch(text);
}

void slave_protocol_init()
{
  g_lastHeartbeatMs = millis();
}

void slave_protocol_process_can()
{
  SlaveCanFrame frame = {};
  while (slave_can_read(frame)) {
    handle_binary_frame(frame);
    handle_text_frame(frame);
  }
}

void slave_protocol_update()
{
  uint32_t now = millis();
  if (now - g_lastHeartbeatMs >= HEARTBEAT_INTERVAL_MS) {
    g_lastHeartbeatMs = now;
    send_heartbeat();
  }
}
