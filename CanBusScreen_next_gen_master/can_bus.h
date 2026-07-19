#ifndef CAN_BUS_H
#define CAN_BUS_H

#include <Arduino.h>

#include "master_model.h"

#define CAN_DEBUG 1

enum class CanEventType : uint8_t {
  DiscoveryResponse = 0,
  NameChunk,
  DeviceStatus,
  FaultReport,
  Heartbeat,
  ClearFaultAck,
  LegacyDeviceStatus,
  LegacyFault,
  ProtocolError
};

struct CanBusEvent {
  CanEventType type;
  uint8_t slaveId;
  uint8_t deviceIndex;
  uint8_t deviceCount;
  uint8_t sequence;
  uint8_t stateBits;
  uint8_t faultBits;
  uint8_t nameTarget;
  uint8_t nameOffset;
  uint8_t nameLength;
  char nameChunk[6];
  bool on;
  bool success;
};

typedef void (*CanBusEventHandler)(const CanBusEvent &event);

void can_init();
void can_process();
void can_set_event_handler(CanBusEventHandler handler);

void can_start_discovery();
bool can_discovery_active();

void can_send_sw(uint8_t sw_num, bool on);
uint8_t can_send_device_command(uint8_t slaveId, uint8_t deviceIndex, bool on);
uint8_t can_send_clear_fault(uint8_t slaveId, uint8_t deviceIndex);
bool can_request_name(uint8_t slaveId, uint8_t target);

#endif
