#include "slave_device.h"

#include <math.h>

// ---------------------------------------------------------------------------
// Device configuration
// ---------------------------------------------------------------------------
// Device-specific values live in slave_config.h so generated projects only
// need one configuration file rewritten.
#define DEVICE_CONFIG_ENTRY(index) \
  { \
    DEVICE_NAMES[index], \
    DEVICE_OUTPUT_PINS[index], \
    DEVICE_CURRENT_SENSOR_PINS[index], \
    DEVICE_CURRENT_LIMIT_A[index], \
    DEVICE_DEFAULT_ON[index], \
    DEVICE_CURRENT_OFFSET_MV[index], \
    DEVICE_CURRENT_MV_PER_AMP[index], \
    DEVICE_STORED_FAULT[index] \
  }

const SlaveDeviceConfig DEVICE_CONFIGS[DEVICE_COUNT] = {
  DEVICE_CONFIG_ENTRY(0)
#if DEVICE_COUNT > 1
  , DEVICE_CONFIG_ENTRY(1)
#endif
#if DEVICE_COUNT > 2
  , DEVICE_CONFIG_ENTRY(2)
#endif
#if DEVICE_COUNT > 3
  , DEVICE_CONFIG_ENTRY(3)
#endif
#if DEVICE_COUNT > 4
  , DEVICE_CONFIG_ENTRY(4)
#endif
};

#undef DEVICE_CONFIG_ENTRY

struct SlaveDeviceRuntime {
  bool on;
  bool fault;
  uint32_t overStartMs;
  float currentA;
};

static SlaveDeviceRuntime g_devices[DEVICE_COUNT];

static void write_output(uint8_t deviceIndex, bool on)
{
  int8_t pin = DEVICE_CONFIGS[deviceIndex].outputPin;
  if (pin < 0) return;

#if OUTPUT_ACTIVE_HIGH
  digitalWrite((uint8_t)pin, on ? HIGH : LOW);
#else
  digitalWrite((uint8_t)pin, on ? LOW : HIGH);
#endif
}

static float read_current_now(uint8_t deviceIndex)
{
#if ENABLE_CURRENT_SENSING
  const SlaveDeviceConfig &cfg = DEVICE_CONFIGS[deviceIndex];
  if (cfg.currentSensorPin < 0 || cfg.currentMvPerAmp == 0.0f) return 0.0f;

  float mv = analogReadMilliVolts((uint8_t)cfg.currentSensorPin);
  float current = (mv - cfg.currentOffsetMv) / cfg.currentMvPerAmp;
  if (fabsf(current) < CURRENT_ZERO_CLAMP_A) current = 0.0f;
  return current;
#else
  (void)deviceIndex;
  return 0.0f;
#endif
}

void slave_device_init()
{
  for (uint8_t i = 0; i < DEVICE_COUNT; i++) {
    const SlaveDeviceConfig &cfg = DEVICE_CONFIGS[i];

    if (cfg.outputPin >= 0) {
      pinMode((uint8_t)cfg.outputPin, OUTPUT);
    }

#if ENABLE_CURRENT_SENSING
    if (cfg.currentSensorPin >= 0) {
      pinMode((uint8_t)cfg.currentSensorPin, INPUT);
    }
#endif

    g_devices[i].on = false;
    g_devices[i].fault = false;
    g_devices[i].overStartMs = 0;
    g_devices[i].currentA = read_current_now(i);

#if ENABLE_STORED_FAULTS
    // TODO: Load this from NVS/Preferences after persistent faults are needed.
    g_devices[i].fault = cfg.storedFault;
#else
    g_devices[i].fault = false;
#endif

#if ENABLE_CURRENT_SENSING
    if (fabsf(g_devices[i].currentA) > cfg.maxCurrentA) {
      g_devices[i].fault = true;
    }
#endif

    if (!g_devices[i].fault && cfg.defaultOn) {
      g_devices[i].on = true;
    }

    write_output(i, g_devices[i].on);
  }
}

void slave_device_update_protection(SlaveFaultCallback faultCallback)
{
  for (uint8_t i = 0; i < DEVICE_COUNT; i++) {
    SlaveDeviceRuntime &device = g_devices[i];
    device.currentA = read_current_now(i);

    if (device.fault || !device.on) {
      device.overStartMs = 0;
      continue;
    }

    float absCurrent = fabsf(device.currentA);
    if (absCurrent > DEVICE_CONFIGS[i].maxCurrentA) {
#if CURRENT_TRIP_TIME_MS == 0
      bool shouldTrip = true;
#else
      if (device.overStartMs == 0) {
        device.overStartMs = millis();
      }
      bool shouldTrip = (millis() - device.overStartMs >= CURRENT_TRIP_TIME_MS);
#endif

      if (shouldTrip) {
        device.on = false;
        device.fault = true;
        device.overStartMs = 0;
        write_output(i, false);
        if (faultCallback) faultCallback(i);
      }
    } else {
      device.overStartMs = 0;
    }
  }
}

uint8_t slave_device_count()
{
  return DEVICE_COUNT;
}

bool slave_device_valid_index(uint8_t deviceIndex)
{
  return deviceIndex < DEVICE_COUNT;
}

const char *slave_device_name(uint8_t deviceIndex)
{
  if (!slave_device_valid_index(deviceIndex)) return "";
  return DEVICE_CONFIGS[deviceIndex].name;
}

bool slave_device_is_on(uint8_t deviceIndex)
{
  if (!slave_device_valid_index(deviceIndex)) return false;
  return g_devices[deviceIndex].on;
}

bool slave_device_is_fault(uint8_t deviceIndex)
{
  if (!slave_device_valid_index(deviceIndex)) return false;
  return g_devices[deviceIndex].fault;
}

float slave_device_current_a(uint8_t deviceIndex)
{
  if (!slave_device_valid_index(deviceIndex)) return 0.0f;
  return g_devices[deviceIndex].currentA;
}

bool slave_device_set_state(uint8_t deviceIndex, bool on)
{
  if (!slave_device_valid_index(deviceIndex)) return false;

  SlaveDeviceRuntime &device = g_devices[deviceIndex];
  if (device.fault) return false;

  device.on = on;
  write_output(deviceIndex, on);
  return true;
}

bool slave_device_clear_fault(uint8_t deviceIndex)
{
  if (!slave_device_valid_index(deviceIndex)) return false;

  SlaveDeviceRuntime &device = g_devices[deviceIndex];
  if (device.on) return false;

  device.currentA = read_current_now(deviceIndex);
#if ENABLE_CURRENT_SENSING
  if (fabsf(device.currentA) > DEVICE_CONFIGS[deviceIndex].maxCurrentA) {
    return false;
  }
#endif

  device.fault = false;
  device.overStartMs = 0;
  write_output(deviceIndex, false);
  return true;
}
