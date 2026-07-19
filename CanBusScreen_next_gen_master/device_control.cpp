#include "device_control.h"
#include "ui.h"
#include <Arduino.h>
#include <math.h>


// ================== הגדרות משתמש ==================

// זרם מקסימלי לכל Device (אמפר)
#define DEVICE1_MAX_CURRENT_A  0.2f
#define DEVICE2_MAX_CURRENT_A  0.2f
#define DEVICE3_MAX_CURRENT_A  0.2f

// זמן חריגה לפני ניתוק (מילישניות)
#define CURRENT_TRIP_TIME_MS   200

// סינון רעש סביב אפס
#define CURRENT_ZERO_CLAMP_A   0.03f

// ===================================================

// ---------------- זרם ----------------

// חיישני זרם — רגישות במיליוולט/אמפר
const float SENS[3] = {-170, -195, -180};

// offset לכל חיישן
float OFFSET[3] = {1170, 1196, 1189};

// פיני ADC האמיתיים
const uint8_t CURRENT_PINS[3] = {4, 5, 6};


static float readCurrentRaw(int pin, float offset, float sens) {
    float mv = analogReadMilliVolts(pin);
    return (mv - offset) / sens;
}

float device_control_read_current(uint8_t idx) {
    if (idx >= 3) return 0.0f;

    float I = readCurrentRaw(CURRENT_PINS[idx], OFFSET[idx], SENS[idx]);

    // קלמפ לאזור רעש
    if (fabsf(I) < CURRENT_ZERO_CLAMP_A) I = 0.0f;

    return I;
}

// ---------------- יציאות ----------------

// פינים של המתגים
const uint8_t DEVICE_PINS[3] = {7, 15, 16};
bool deviceOn[3] = {false, false, false};

// ---------------- הגנות זרם גבוהה ----------------

// ספים (תעדכן לפי מה שבטוח אצלך)
static const float CURRENT_LIMIT_A[3] = {
    DEVICE1_MAX_CURRENT_A,
    DEVICE2_MAX_CURRENT_A,
    DEVICE3_MAX_CURRENT_A
};
static const uint32_t TRIP_MS = CURRENT_TRIP_TIME_MS;
static const float ZERO_CLAMP_A = CURRENT_ZERO_CLAMP_A;

static bool deviceFault[3] = {false, false, false};
static uint32_t overStartMs[3] = {0, 0, 0};

bool device_control_is_fault(uint8_t idx) {
    if (idx >= 3) return false;
    return deviceFault[idx];
}

void device_control_clear_fault(uint8_t idx) {
    if (idx >= 3) return;
    deviceFault[idx] = false;
    overStartMs[idx] = 0;
}

// לקרוא לזה כל loop אחרי שקראת זרם
void device_control_protect_update(uint8_t idx, float current) {
    if (idx >= 3) return;
    if (deviceFault[idx]) return;

    float a = fabsf(current);

    if (a >= CURRENT_LIMIT_A[idx]) {
        if (overStartMs[idx] == 0) overStartMs[idx] = millis();

        if (millis() - overStartMs[idx] >= TRIP_MS) {
        deviceFault[idx] = true;
        deviceOn[idx] = false;
        digitalWrite(DEVICE_PINS[idx], LOW);

        ui_set_device_fault(idx, true);   // <- צובע לאדום
        ui_set_device_state(idx, current, false); // <- מעדכן OFF + זרם
        }   
    } else {
        overStartMs[idx] = 0;
    }
}

// ---------------- init / toggle ----------------

void device_control_init() {
    for (uint8_t i = 0; i < 3; i++) {
        pinMode(DEVICE_PINS[i], OUTPUT);
        digitalWrite(DEVICE_PINS[i], LOW);
        deviceOn[i] = false;

        deviceFault[i] = false;
        overStartMs[i] = 0;
    }
}

void device_control_toggle(uint8_t idx) {
    if (idx >= 3) return;

    // אם יש FAULT – לא מאפשר הדלקה
    if (deviceFault[idx]) return;

    deviceOn[idx] = !deviceOn[idx];
    digitalWrite(DEVICE_PINS[idx], deviceOn[idx] ? HIGH : LOW);
}

bool device_control_get_state(uint8_t idx) {
    if (idx >= 3) return false;
    return deviceOn[idx];
}

// ---------------- UI click ----------------

// Local page click handler. Remote CAN buttons are handled by ui.cpp.
void ui_on_device_clicked(uint8_t idx) {
    device_control_toggle(idx);

    float I = device_control_read_current(idx);
    ui_set_device_state(idx, I, deviceOn[idx]);
}
