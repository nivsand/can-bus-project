#include <Arduino.h>
#include <lvgl.h>

#include "drivers.h"
#include "ui.h"
#include "can_bus.h"
#include "device_control.h"
#include "master_model.h"

#define APP_DEBUG 1

#if APP_DEBUG
#define APP_LOG(fmt, ...) Serial.printf("[PAGE_MANAGER] " fmt, ##__VA_ARGS__)
#else
#define APP_LOG(...)
#endif

static bool g_ui_refresh_requested = false;

static void handle_can_event(const CanBusEvent &event)
{
    bool changed = false;

    switch (event.type) {
        case CanEventType::DiscoveryResponse:
            APP_LOG("discovery event slave=%u devices=%u\n",
                    event.slaveId,
                    event.deviceCount);
            changed = master_model_apply_discovery(event.slaveId,
                                                   event.deviceCount,
                                                   event.stateBits,
                                                   event.faultBits);
            break;

        case CanEventType::NameChunk:
            master_model_apply_name_chunk(event.slaveId,
                                          event.nameTarget,
                                          event.nameOffset,
                                          event.nameChunk,
                                          event.nameLength);
            // Deliberately not routed through g_ui_refresh_requested: that
            // path deletes and rebuilds every LVGL slave page, which blocks
            // loop() long enough for the CAN driver's RX queue to overflow
            // mid name-chunk-burst. Patch just the affected label instead.
            if (master_model_name_target_complete(event.slaveId, event.nameTarget)) {
                if (event.nameTarget == 0) {
                    ui_update_slave_name(event.slaveId);
                } else {
                    ui_update_device_name(event.slaveId, event.nameTarget - 1);
                }
            }
            break;

        case CanEventType::DeviceStatus:
            if (event.deviceIndex < MASTER_MAX_DEVICES_PER_SLAVE) {
                if (event.faultBits != 0) {
                    changed = master_model_apply_fault(event.slaveId,
                                                       event.deviceIndex,
                                                       FaultState::OverCurrent);
                } else {
                    changed = master_model_apply_device_state(event.slaveId,
                                                             event.deviceIndex,
                                                             event.on,
                                                             event.sequence,
                                                             true);
                }
            }
            break;

        case CanEventType::FaultReport:
            if (event.deviceIndex < MASTER_MAX_DEVICES_PER_SLAVE) {
                changed = master_model_apply_fault(event.slaveId,
                                                   event.deviceIndex,
                                                   FaultState::OverCurrent);
            }
            break;

        case CanEventType::Heartbeat: {
            APP_LOG("heartbeat event slave=%u state=0x%02X fault=0x%02X\n",
                    event.slaveId,
                    event.stateBits,
                    event.faultBits);
            SlaveInfo *slave = master_model_find_slave(event.slaveId);
            uint8_t deviceCount = slave ? slave->deviceCount : MASTER_MAX_DEVICES_PER_SLAVE;
            changed = master_model_apply_discovery(event.slaveId,
                                                   deviceCount,
                                                   event.stateBits,
                                                   event.faultBits);
            break;
        }

        case CanEventType::ClearFaultAck:
            if (event.deviceIndex < MASTER_MAX_DEVICES_PER_SLAVE) {
                changed = master_model_apply_clear_fault_ack(event.slaveId,
                                                            event.deviceIndex,
                                                            event.success);
            }
            break;

        case CanEventType::LegacyDeviceStatus:
        {
            SlaveInfo *target = master_model_resolve_legacy_event_slave();
            if (target) {
                APP_LOG("legacy state event mapped slave=%u device=%u on=%u\n",
                        target->id,
                        event.deviceIndex + 1,
                        event.on ? 1 : 0);
                changed = master_model_apply_device_state(target->id,
                                                          event.deviceIndex,
                                                          event.on,
                                                          0,
                                                          false);
            }
            break;
        }

        case CanEventType::LegacyFault:
        {
            SlaveInfo *target = master_model_resolve_legacy_event_slave();
            if (target) {
                APP_LOG("legacy fault event mapped slave=%u device=%u\n",
                        target->id,
                        event.deviceIndex + 1);
                changed = master_model_apply_fault(target->id,
                                                   event.deviceIndex,
                                                   FaultState::OverCurrent);
            }
            break;
        }

        case CanEventType::ProtocolError:
            break;
    }

    if (changed) {
        APP_LOG("ui refresh requested slave_count=%u current_page=%u\n",
                master_model_get_slave_count(),
                ui_get_page());
        g_ui_refresh_requested = true;
    }
}

// ----------------- setup -----------------
void setup() {
    drivers_init();
    device_control_init();

    master_model_init();
    ui_create_screen();

    can_set_event_handler(handle_can_event);
    can_init();
    can_start_discovery();
}

// ----------------- loop ------------------
void loop() {
    lvgl_task_handler();
    can_process();   // חובה כדי לקבל overX / okX מהסלייב

    if (master_model_update(millis())) {
        APP_LOG("model update requested ui refresh slave_count=%u current_page=%u\n",
                master_model_get_slave_count(),
                ui_get_page());
        g_ui_refresh_requested = true;
    }

    if (g_ui_refresh_requested) {
        g_ui_refresh_requested = false;
        APP_LOG("ui refresh running slave_count=%u current_page=%u\n",
                master_model_get_slave_count(),
                ui_get_page());
        ui_refresh_slave_pages();
    }

    uint32_t nowMs = millis();
    for (uint8_t i = 0; i < master_model_get_slave_count(); i++) {
        SlaveInfo *slave = master_model_get_slave_by_index(i);
        if (!slave || slave->protocol != SlaveProtocol::NextGenBinary || !slave->online) continue;

        int16_t missingTarget = master_model_poll_missing_name(slave->id, nowMs);
        if (missingTarget >= 0) {
            can_request_name(slave->id, (uint8_t)missingTarget);
        }
    }

    float I0 = device_control_read_current(0);
    float I1 = device_control_read_current(1);
    float I2 = device_control_read_current(2);

    device_control_protect_update(0, I0);
    device_control_protect_update(1, I1);
    device_control_protect_update(2, I2);

    ui_set_device_state(0, I0, device_control_get_state(0));
    ui_set_device_state(1, I1, device_control_get_state(1));
    ui_set_device_state(2, I2, device_control_get_state(2));

    delay(5);

}
