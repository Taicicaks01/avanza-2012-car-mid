#pragma once

#include <Arduino.h>
#include "AlarmManager.h"
#include "ButtonLogic.h"
#include "Config.h"
#include "SystemState.h"

// ============================================================================
// ButtonHandler — Pengelola Sensor Sentuh TTP223 (GPIO10, INPUT Aktif HIGH)
// ============================================================================
class ButtonHandler {
public:
    void begin(SystemState& state);
    void update(SystemState& state, AlarmManager& alarm);

    // Menjalankan aksi tombol secara langsung (dipakai oleh TTP223 maupun simulasi Serial)
    static void dispatchEvent(ButtonEvent ev, SystemState& state, AlarmManager& alarm);

private:
    ButtonStateMachine fsm_;
};
