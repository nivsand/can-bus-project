#ifndef MASTER_MODEL_H
#define MASTER_MODEL_H

#include <Arduino.h>

// Master-side product limits. These are prototype defaults and should be
// adjusted when the final slave ID plan is chosen.
#define MASTER_MAX_SLAVES 4
#define MASTER_MAX_DEVICES_PER_SLAVE 5

// Configurable discovery scan range. Keep this explicit so the master never
// assumes hidden IDs.
#define SLAVE_ID_MIN 1
#define SLAVE_ID_MAX 16

// Backward-compatible aliases for older code in this project.
#define MASTER_SLAVE_ID_FIRST SLAVE_ID_MIN
#define MASTER_SLAVE_ID_LAST SLAVE_ID_MAX

#define MASTER_NAME_LEN 16

// Legacy text messages do not include a slave ID, so the master keeps them on
// a virtual ID outside the normal discovery range.
#define MASTER_LEGACY_SLAVE_ID 0

// UI test hook only. Leave disabled for normal runtime so no fake slave pages
// appear when the CAN bus has no responders.
#define DEBUG_FAKE_SLAVES 0

#define MASTER_PENDING_COMMAND_TIMEOUT_MS 1500UL
#define MASTER_SLAVE_OFFLINE_TIMEOUT_MS 5000UL
#define MASTER_MODEL_DEBUG 1

// Name-transfer recovery: one bit per target (bit0 = slave name, bit(1+i) =
// device i). A target is "missing" until its bit is set. Retries are bounded
// so a slave that genuinely has fewer devices never gets requested forever.
#define MASTER_NAME_TARGET_COUNT (1 + MASTER_MAX_DEVICES_PER_SLAVE)
#define MASTER_NAME_RETRY_INTERVAL_MS 400UL
#define MASTER_NAME_MAX_RETRIES 5

enum class DeviceState : uint8_t {
  Unknown = 0,
  Off,
  On,
  Pending
};

enum class FaultState : uint8_t {
  None = 0,
  OverCurrent,
  Offline,
  ProtocolError
};

enum class SlaveProtocol : uint8_t {
  LegacyText = 0,
  NextGenBinary
};

struct PendingCommand {
  bool active;
  bool requestedOn;
  uint8_t sequence;
  uint8_t retries;
  uint32_t sentAtMs;
};

struct DeviceInfo {
  char name[MASTER_NAME_LEN + 1];
  DeviceState state;
  FaultState fault;
  PendingCommand pending;
  float maxCurrentA;
  bool defaultOn;
};

struct SlaveInfo {
  uint8_t id;
  char name[MASTER_NAME_LEN + 1];
  uint8_t deviceCount;
  DeviceInfo devices[MASTER_MAX_DEVICES_PER_SLAVE];
  SlaveProtocol protocol;
  bool discovered;
  bool online;
  uint32_t lastSeenMs;

  // Name-transfer completion tracking, indexed by target (0=slave name,
  // 1..MASTER_MAX_DEVICES_PER_SLAVE = device name).
  uint8_t nameReceivedMask;
  uint8_t nameRetryCount[MASTER_NAME_TARGET_COUNT];
  uint32_t nameLastRequestMs[MASTER_NAME_TARGET_COUNT];
};

void master_model_init();
bool master_model_update(uint32_t nowMs);

uint8_t master_model_get_slave_count();
SlaveInfo *master_model_get_slave_by_index(uint8_t index);
SlaveInfo *master_model_find_slave(uint8_t slaveId);
SlaveInfo *master_model_get_or_add_slave(uint8_t slaveId, SlaveProtocol protocol);
SlaveInfo *master_model_ensure_legacy_slave();
SlaveInfo *master_model_resolve_legacy_event_slave();

bool master_model_apply_discovery(uint8_t slaveId,
                                  uint8_t deviceCount,
                                  uint8_t stateBits,
                                  uint8_t faultBits);
bool master_model_apply_name_chunk(uint8_t slaveId,
                                   uint8_t target,
                                   uint8_t offset,
                                   const char *chunk,
                                   uint8_t chunkLen);
bool master_model_apply_device_state(uint8_t slaveId,
                                     uint8_t deviceIndex,
                                     bool on,
                                     uint8_t sequence,
                                     bool hasSequence);
bool master_model_apply_fault(uint8_t slaveId,
                              uint8_t deviceIndex,
                              FaultState fault);
bool master_model_apply_clear_fault_ack(uint8_t slaveId,
                                        uint8_t deviceIndex,
                                        bool cleared);
bool master_model_start_pending(uint8_t slaveId,
                                uint8_t deviceIndex,
                                bool requestedOn,
                                uint8_t sequence);
void master_model_mark_slave_seen(uint8_t slaveId);

int8_t master_model_get_slave_index(uint8_t slaveId);
bool master_model_name_target_complete(uint8_t slaveId, uint8_t target);
// Returns the next name target (0..deviceCount) that is missing and due for
// a (re)request, or -1 if nothing needs requesting right now. Side effect:
// bumps that target's retry count and request timestamp, so callers should
// send the NAME_REQUEST immediately after getting a non-negative result.
int16_t master_model_poll_missing_name(uint8_t slaveId, uint32_t nowMs);

#endif
