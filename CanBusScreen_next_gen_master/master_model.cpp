#include "master_model.h"

#include <string.h>

static SlaveInfo g_slaves[MASTER_MAX_SLAVES];
static uint8_t g_slave_count = 0;
static const uint8_t NAME_CHUNK_DATA_BYTES = 5;

struct NameRxState {
  char buffer[MASTER_NAME_LEN + 1];
  bool active;
};

static NameRxState g_slave_name_rx[MASTER_MAX_SLAVES];
static NameRxState g_device_name_rx[MASTER_MAX_SLAVES][MASTER_MAX_DEVICES_PER_SLAVE];

#if MASTER_MODEL_DEBUG
#define MODEL_LOG(fmt, ...) Serial.printf("[MASTER_MODEL] " fmt, ##__VA_ARGS__)
#else
#define MODEL_LOG(...)
#endif

static const char *protocol_name(SlaveProtocol protocol)
{
  return protocol == SlaveProtocol::NextGenBinary ? "nextgen" : "legacy";
}

static void set_default_device(DeviceInfo &device, uint8_t index)
{
  snprintf(device.name, sizeof(device.name), "Device %u", index + 1);
  device.state = DeviceState::Unknown;
  device.fault = FaultState::None;
  device.pending = {false, false, 0, 0, 0};
  device.maxCurrentA = 0.0f;
  device.defaultOn = false;
}

static int8_t slave_index_for_ptr(SlaveInfo *slave)
{
  if (!slave) return -1;
  for (uint8_t i = 0; i < g_slave_count; i++) {
    if (&g_slaves[i] == slave) return (int8_t)i;
  }
  return -1;
}

static void reset_name_rx_slot(uint8_t index)
{
  if (index >= MASTER_MAX_SLAVES) return;
  memset(&g_slave_name_rx[index], 0, sizeof(g_slave_name_rx[index]));
  memset(&g_device_name_rx[index], 0, sizeof(g_device_name_rx[index]));
}

static void set_default_slave(SlaveInfo &slave, uint8_t slaveId, SlaveProtocol protocol)
{
  slave.id = slaveId;
  snprintf(slave.name, sizeof(slave.name), "Slave %u", slaveId);
  slave.deviceCount = MASTER_MAX_DEVICES_PER_SLAVE;
  slave.protocol = protocol;
  slave.discovered = false;
  slave.online = false;
  slave.lastSeenMs = millis();
  slave.nameReceivedMask = 0;
  memset(slave.nameRetryCount, 0, sizeof(slave.nameRetryCount));
  memset(slave.nameLastRequestMs, 0, sizeof(slave.nameLastRequestMs));

  for (uint8_t i = 0; i < MASTER_MAX_DEVICES_PER_SLAVE; i++) {
    set_default_device(slave.devices[i], i);
    slave.devices[i].state = DeviceState::Off;
  }
}

static void configure_legacy_slave(SlaveInfo *legacy)
{
  if (!legacy) return;

  strncpy(legacy->name, "CAN Legacy", sizeof(legacy->name) - 1);
  legacy->name[sizeof(legacy->name) - 1] = '\0';
  legacy->deviceCount = MASTER_MAX_DEVICES_PER_SLAVE;
  legacy->protocol = SlaveProtocol::LegacyText;
  legacy->discovered = true;
  legacy->online = true;
  legacy->lastSeenMs = millis();

  for (uint8_t i = 0; i < MASTER_MAX_DEVICES_PER_SLAVE; i++) {
    snprintf(legacy->devices[i].name, sizeof(legacy->devices[i].name), "Light %u", i + 1);
    if (legacy->devices[i].state == DeviceState::Unknown) {
      legacy->devices[i].state = DeviceState::Off;
    }
  }
}

static void seed_debug_fake_slaves()
{
#if DEBUG_FAKE_SLAVES
  // UI test data only. This must stay disabled for normal runtime; real pages
  // should come from CAN discovery responses or heartbeats.
  master_model_apply_discovery(2, 3, 0b00000001, 0);
  master_model_apply_name_chunk(2, 0, 0, "Cabin", 5);
  master_model_apply_name_chunk(2, 1, 0, "Light", 5);
  master_model_apply_name_chunk(2, 2, 0, "Fan", 3);
  master_model_apply_name_chunk(2, 3, 0, "Pump", 4);
#endif
}

static bool commit_name_if_changed(char *dest, size_t destSize, const char *source)
{
  if (!dest || destSize == 0 || !source) return false;

  bool changed = strncmp(dest, source, destSize) != 0;
  strncpy(dest, source, destSize - 1);
  dest[destSize - 1] = '\0';
  return changed;
}

static bool assemble_name_chunk(NameRxState &rx,
                                char *dest,
                                size_t destSize,
                                uint8_t slaveId,
                                uint8_t target,
                                uint8_t offset,
                                const char *chunk,
                                uint8_t chunkLen,
                                bool *outComplete)
{
  if (outComplete) *outComplete = false;
  if (!dest || destSize == 0 || !chunk) return false;
  if (offset >= MASTER_NAME_LEN) return false;
  if (chunkLen > NAME_CHUNK_DATA_BYTES) chunkLen = NAME_CHUNK_DATA_BYTES;
  if (offset + chunkLen > MASTER_NAME_LEN) {
    chunkLen = MASTER_NAME_LEN - offset;
  }

  if (offset == 0) {
    memset(rx.buffer, 0, sizeof(rx.buffer));
    rx.active = true;
  } else if (!rx.active) {
    MODEL_LOG("name chunk ignored slave=%u target=%u offset=%u len=%u: missing first chunk\n",
              slaveId,
              target,
              offset,
              chunkLen);
    return false;
  }

  if (chunkLen > 0) {
    memcpy(&rx.buffer[offset], chunk, chunkLen);
  }
  rx.buffer[offset + chunkLen] = '\0';

  MODEL_LOG("name chunk slave=%u target=%u offset=%u len=%u partial=\"%s\" partial_len=%u\n",
            slaveId,
            target,
            offset,
            chunkLen,
            rx.buffer,
            (unsigned)strlen(rx.buffer));

  bool finalChunk = chunkLen < NAME_CHUNK_DATA_BYTES;
  if (!finalChunk) return false;

  rx.active = false;
  if (outComplete) *outComplete = true;
  bool changed = commit_name_if_changed(dest, destSize, rx.buffer);
  MODEL_LOG("stored name slave=%u target=%u name=\"%s\" len=%u changed=%u\n",
            slaveId,
            target,
            dest,
            (unsigned)strlen(dest),
            changed ? 1 : 0);
  return changed;
}

static bool remove_slave_by_index(uint8_t index)
{
  if (index >= g_slave_count) return false;

  MODEL_LOG("remove slave id=%u protocol=%s index=%u count_before=%u\n",
            g_slaves[index].id,
            protocol_name(g_slaves[index].protocol),
            index,
            g_slave_count);

  for (uint8_t i = index; i + 1 < g_slave_count; i++) {
    g_slaves[i] = g_slaves[i + 1];
    g_slave_name_rx[i] = g_slave_name_rx[i + 1];
    memcpy(&g_device_name_rx[i],
           &g_device_name_rx[i + 1],
           sizeof(g_device_name_rx[i]));
  }

  memset(&g_slaves[g_slave_count - 1], 0, sizeof(SlaveInfo));
  reset_name_rx_slot(g_slave_count - 1);
  g_slave_count--;
  MODEL_LOG("remove complete count=%u\n", g_slave_count);
  return true;
}

static bool remove_legacy_slave()
{
  for (uint8_t i = 0; i < g_slave_count; i++) {
    if (g_slaves[i].id == MASTER_LEGACY_SLAVE_ID &&
        g_slaves[i].protocol == SlaveProtocol::LegacyText) {
      return remove_slave_by_index(i);
    }
  }
  return false;
}

void master_model_init()
{
  g_slave_count = 0;
  memset(g_slaves, 0, sizeof(g_slaves));
  memset(g_slave_name_rx, 0, sizeof(g_slave_name_rx));
  memset(g_device_name_rx, 0, sizeof(g_device_name_rx));
  MODEL_LOG("init slave_count=%u\n", g_slave_count);
  seed_debug_fake_slaves();
}

bool master_model_update(uint32_t nowMs)
{
  bool changed = false;

  for (uint8_t s = 0; s < g_slave_count; s++) {
    SlaveInfo &slave = g_slaves[s];

    if (slave.protocol == SlaveProtocol::NextGenBinary && slave.online &&
        nowMs - slave.lastSeenMs > MASTER_SLAVE_OFFLINE_TIMEOUT_MS) {
      slave.online = false;
      MODEL_LOG("slave id=%u marked offline\n", slave.id);
      changed = true;
    }

    for (uint8_t d = 0; d < slave.deviceCount && d < MASTER_MAX_DEVICES_PER_SLAVE; d++) {
      DeviceInfo &device = slave.devices[d];
      if (device.pending.active &&
          nowMs - device.pending.sentAtMs > MASTER_PENDING_COMMAND_TIMEOUT_MS) {
        device.pending.active = false;
        device.state = DeviceState::Unknown;
        MODEL_LOG("pending timeout slave=%u device=%u\n", slave.id, d + 1);
        changed = true;
      }
    }
  }

  return changed;
}

uint8_t master_model_get_slave_count()
{
  return g_slave_count;
}

SlaveInfo *master_model_get_slave_by_index(uint8_t index)
{
  if (index >= g_slave_count) return nullptr;
  return &g_slaves[index];
}

SlaveInfo *master_model_find_slave(uint8_t slaveId)
{
  for (uint8_t i = 0; i < g_slave_count; i++) {
    if (g_slaves[i].id == slaveId) return &g_slaves[i];
  }
  return nullptr;
}

SlaveInfo *master_model_get_or_add_slave(uint8_t slaveId, SlaveProtocol protocol)
{
  SlaveInfo *existing = master_model_find_slave(slaveId);
  if (existing) {
    bool protocolChanged = existing->protocol != protocol;
    existing->protocol = protocol;
    existing->lastSeenMs = millis();
    existing->online = true;
    MODEL_LOG("reuse slave id=%u protocol=%s count=%u%s\n",
              slaveId,
              protocol_name(protocol),
              g_slave_count,
              protocolChanged ? " protocol_changed" : "");
    return existing;
  }

  if (g_slave_count >= MASTER_MAX_SLAVES) {
    MODEL_LOG("cannot add slave id=%u protocol=%s: full count=%u\n",
              slaveId,
              protocol_name(protocol),
              g_slave_count);
    return nullptr;
  }

  SlaveInfo *slave = &g_slaves[g_slave_count++];
  set_default_slave(*slave, slaveId, protocol);
  reset_name_rx_slot(g_slave_count - 1);
  MODEL_LOG("add slave id=%u protocol=%s count=%u\n",
            slaveId,
            protocol_name(protocol),
            g_slave_count);
  return slave;
}

SlaveInfo *master_model_ensure_legacy_slave()
{
  SlaveInfo *legacy = master_model_get_or_add_slave(MASTER_LEGACY_SLAVE_ID, SlaveProtocol::LegacyText);
  configure_legacy_slave(legacy);
  return legacy;
}

SlaveInfo *master_model_resolve_legacy_event_slave()
{
  SlaveInfo *singleNextGen = nullptr;
  uint8_t nextGenCount = 0;

  for (uint8_t i = 0; i < g_slave_count; i++) {
    if (g_slaves[i].protocol == SlaveProtocol::NextGenBinary) {
      singleNextGen = &g_slaves[i];
      nextGenCount++;
    }
  }

  if (nextGenCount == 1) {
    MODEL_LOG("legacy event mapped to nextgen slave id=%u\n", singleNextGen->id);
    return singleNextGen;
  }

  if (nextGenCount > 1) {
    MODEL_LOG("legacy event ignored: ambiguous nextgen_count=%u\n", nextGenCount);
    return nullptr;
  }

  MODEL_LOG("legacy event uses virtual legacy slave\n");
  return master_model_ensure_legacy_slave();
}

bool master_model_apply_discovery(uint8_t slaveId,
                                  uint8_t deviceCount,
                                  uint8_t stateBits,
                                  uint8_t faultBits)
{
  if (deviceCount > MASTER_MAX_DEVICES_PER_SLAVE) deviceCount = MASTER_MAX_DEVICES_PER_SLAVE;

  if (slaveId != MASTER_LEGACY_SLAVE_ID) {
    // Legacy text ACKs do not carry slave identity. If a structured slave is
    // discovered, prefer the unique-ID model and drop the virtual legacy page
    // to avoid showing the same physical slave twice.
    remove_legacy_slave();
  }

  bool isNewSlave = master_model_find_slave(slaveId) == nullptr;
  SlaveInfo *slave = master_model_get_or_add_slave(slaveId, SlaveProtocol::NextGenBinary);
  if (!slave) return false;

  if (isNewSlave) {
    // Give the slave's own discovery-triggered name-chunk burst a full retry
    // interval to land before master_model_poll_missing_name starts nagging
    // it with individual NAME_REQUESTs for the same targets.
    uint32_t nowMs = millis();
    for (uint8_t i = 0; i < MASTER_NAME_TARGET_COUNT; i++) {
      slave->nameLastRequestMs[i] = nowMs;
    }
  }

  bool changed = isNewSlave ||
                 !slave->discovered ||
                 !slave->online ||
                 slave->deviceCount != deviceCount;

  slave->deviceCount = deviceCount;
  slave->discovered = true;
  slave->online = true;
  slave->lastSeenMs = millis();
  MODEL_LOG("discovery slave=%u devices=%u state_bits=0x%02X fault_bits=0x%02X count=%u\n",
            slaveId,
            deviceCount,
            stateBits,
            faultBits,
            g_slave_count);

  for (uint8_t i = 0; i < MASTER_MAX_DEVICES_PER_SLAVE; i++) {
    if (i >= deviceCount) {
      if (slave->devices[i].state != DeviceState::Unknown ||
          slave->devices[i].fault != FaultState::None ||
          slave->devices[i].pending.active) {
        changed = true;
      }
      slave->devices[i].state = DeviceState::Unknown;
      slave->devices[i].fault = FaultState::None;
      slave->devices[i].pending.active = false;
      continue;
    }

    DeviceState newState = (stateBits & (1 << i)) ? DeviceState::On : DeviceState::Off;
    FaultState newFault = (faultBits & (1 << i)) ? FaultState::OverCurrent : FaultState::None;
    if (slave->devices[i].state != newState ||
        slave->devices[i].fault != newFault ||
        slave->devices[i].pending.active) {
      changed = true;
    }
    slave->devices[i].state = newState;
    slave->devices[i].fault = newFault;
    slave->devices[i].pending.active = false;
  }

  return changed;
}

bool master_model_apply_name_chunk(uint8_t slaveId,
                                   uint8_t target,
                                   uint8_t offset,
                                   const char *chunk,
                                   uint8_t chunkLen)
{
  SlaveInfo *slave = master_model_get_or_add_slave(slaveId, SlaveProtocol::NextGenBinary);
  if (!slave) return false;
  int8_t slaveIndex = slave_index_for_ptr(slave);
  if (slaveIndex < 0) return false;

  slave->online = true;
  slave->lastSeenMs = millis();
  MODEL_LOG("name rx slave=%u target=%u offset=%u len=%u raw=\"%.*s\"\n",
            slaveId,
            target,
            offset,
            chunkLen,
            chunkLen,
            chunk);

  bool complete = false;
  bool changed;

  if (target == 0) {
    changed = assemble_name_chunk(g_slave_name_rx[slaveIndex],
                                  slave->name,
                                  sizeof(slave->name),
                                  slaveId,
                                  target,
                                  offset,
                                  chunk,
                                  chunkLen,
                                  &complete);
  } else {
    uint8_t deviceIndex = target - 1;
    if (deviceIndex >= MASTER_MAX_DEVICES_PER_SLAVE) return false;

    changed = assemble_name_chunk(g_device_name_rx[slaveIndex][deviceIndex],
                                  slave->devices[deviceIndex].name,
                                  sizeof(slave->devices[deviceIndex].name),
                                  slaveId,
                                  target,
                                  offset,
                                  chunk,
                                  chunkLen,
                                  &complete);
  }

  if (complete && target < MASTER_NAME_TARGET_COUNT) {
    slave->nameReceivedMask |= (1 << target);
    MODEL_LOG("name target complete slave=%u target=%u mask=0x%02X\n",
              slaveId, target, slave->nameReceivedMask);
  }

  return changed;
}

bool master_model_apply_device_state(uint8_t slaveId,
                                     uint8_t deviceIndex,
                                     bool on,
                                     uint8_t sequence,
                                     bool hasSequence)
{
  SlaveInfo *slave = master_model_find_slave(slaveId);
  bool isNewSlave = slave == nullptr;
  if (!slave) slave = master_model_get_or_add_slave(slaveId, SlaveProtocol::NextGenBinary);
  if (!slave || deviceIndex >= MASTER_MAX_DEVICES_PER_SLAVE) return false;

  DeviceInfo &device = slave->devices[deviceIndex];
  if (device.fault == FaultState::OverCurrent) {
    bool changed = device.pending.active;
    device.pending.active = false;
    return changed;
  }

  if (hasSequence && device.pending.active && device.pending.sequence != sequence) {
    device.fault = FaultState::ProtocolError;
    device.pending.active = false;
    return true;
  }

  if (device.pending.active && device.pending.requestedOn != on) {
    device.fault = FaultState::ProtocolError;
    device.pending.active = false;
    return true;
  }

  DeviceState newState = on ? DeviceState::On : DeviceState::Off;
  bool changed = isNewSlave ||
                 device.state != newState ||
                 device.fault != FaultState::None ||
                 device.pending.active ||
                 !slave->online;

  device.state = newState;
  device.fault = FaultState::None;
  device.pending.active = false;
  slave->online = true;
  slave->lastSeenMs = millis();
  MODEL_LOG("state slave=%u device=%u on=%u seq=%u has_seq=%u\n",
            slaveId,
            deviceIndex + 1,
            on ? 1 : 0,
            sequence,
            hasSequence ? 1 : 0);
  return changed;
}

bool master_model_apply_fault(uint8_t slaveId,
                              uint8_t deviceIndex,
                              FaultState fault)
{
  SlaveInfo *slave = master_model_find_slave(slaveId);
  bool isNewSlave = slave == nullptr;
  if (!slave) slave = master_model_get_or_add_slave(slaveId, SlaveProtocol::NextGenBinary);
  if (!slave || deviceIndex >= MASTER_MAX_DEVICES_PER_SLAVE) return false;

  DeviceInfo &device = slave->devices[deviceIndex];
  bool changed = isNewSlave ||
                 device.fault != fault ||
                 device.pending.active ||
                 !slave->online ||
                 (fault == FaultState::OverCurrent && device.state != DeviceState::Off);
  device.fault = fault;
  device.pending.active = false;
  if (fault == FaultState::OverCurrent) {
    device.state = DeviceState::Off;
  }

  slave->online = true;
  slave->lastSeenMs = millis();
  MODEL_LOG("fault slave=%u device=%u fault=%u\n",
            slaveId,
            deviceIndex + 1,
            (uint8_t)fault);
  return changed;
}

bool master_model_apply_clear_fault_ack(uint8_t slaveId,
                                        uint8_t deviceIndex,
                                        bool cleared)
{
  SlaveInfo *slave = master_model_find_slave(slaveId);
  if (!slave || deviceIndex >= MASTER_MAX_DEVICES_PER_SLAVE) return false;

  bool changed = false;
  if (cleared) {
    changed = slave->devices[deviceIndex].fault != FaultState::None ||
              slave->devices[deviceIndex].state != DeviceState::Off;
    slave->devices[deviceIndex].fault = FaultState::None;
    slave->devices[deviceIndex].state = DeviceState::Off;
  }

  if (!slave->online) changed = true;
  slave->online = true;
  slave->lastSeenMs = millis();
  MODEL_LOG("clear fault ack slave=%u device=%u cleared=%u\n",
            slaveId,
            deviceIndex + 1,
            cleared ? 1 : 0);
  return changed;
}

bool master_model_start_pending(uint8_t slaveId,
                                uint8_t deviceIndex,
                                bool requestedOn,
                                uint8_t sequence)
{
  SlaveInfo *slave = master_model_find_slave(slaveId);
  if (!slave || deviceIndex >= slave->deviceCount) return false;

  DeviceInfo &device = slave->devices[deviceIndex];
  if (device.fault == FaultState::OverCurrent || device.pending.active) return false;
  if (!slave->online && slave->protocol != SlaveProtocol::LegacyText) return false;

  device.pending.active = true;
  device.pending.requestedOn = requestedOn;
  device.pending.sequence = sequence;
  device.pending.retries = 0;
  device.pending.sentAtMs = millis();
  device.state = DeviceState::Pending;
  MODEL_LOG("pending start slave=%u device=%u requested_on=%u seq=%u\n",
            slaveId,
            deviceIndex + 1,
            requestedOn ? 1 : 0,
            sequence);
  return true;
}

void master_model_mark_slave_seen(uint8_t slaveId)
{
  SlaveInfo *slave = master_model_find_slave(slaveId);
  if (!slave) return;

  slave->online = true;
  slave->lastSeenMs = millis();
}

int8_t master_model_get_slave_index(uint8_t slaveId)
{
  return slave_index_for_ptr(master_model_find_slave(slaveId));
}

bool master_model_name_target_complete(uint8_t slaveId, uint8_t target)
{
  SlaveInfo *slave = master_model_find_slave(slaveId);
  if (!slave || target >= MASTER_NAME_TARGET_COUNT) return false;
  return (slave->nameReceivedMask & (1 << target)) != 0;
}

int16_t master_model_poll_missing_name(uint8_t slaveId, uint32_t nowMs)
{
  SlaveInfo *slave = master_model_find_slave(slaveId);
  if (!slave || !slave->discovered) return -1;

  uint8_t targetCount = slave->deviceCount + 1;
  if (targetCount > MASTER_NAME_TARGET_COUNT) targetCount = MASTER_NAME_TARGET_COUNT;

  for (uint8_t target = 0; target < targetCount; target++) {
    if (slave->nameReceivedMask & (1 << target)) continue;
    if (slave->nameRetryCount[target] >= MASTER_NAME_MAX_RETRIES) continue;
    if (nowMs - slave->nameLastRequestMs[target] < MASTER_NAME_RETRY_INTERVAL_MS) continue;

    slave->nameRetryCount[target]++;
    slave->nameLastRequestMs[target] = nowMs;
    MODEL_LOG("name retry slave=%u target=%u attempt=%u\n",
              slaveId, target, slave->nameRetryCount[target]);
    return target;
  }

  return -1;
}
