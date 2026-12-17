#pragma once

#include <Arduino.h>
#include "AlarmLogic.h"
#include "Config.h"
#include "SystemState.h"

// ============================================================================
// AlarmManager — Penggerak Buzzer Piezo Pasif TDK PS1240 berbasis LEDC (~4 kHz)
// ============================================================================
class AlarmManager {
public:
    void begin(SystemState& state);
    void update(SystemState& state);

    // Dipanggil oleh tombol 1x tekan (Tahap 3) atau perintah Serial "MUTE".
    // Mengembalikan true bila alarm yang sedang berbunyi berhasil di-mute.
    bool muteIfSounding(SystemState& state);

    // Memicu bunyi singkat self-test LEDC 4 kHz secara non-blocking
    void triggerSelfTest(SystemState& state);

    // Mereset state mute saat keluar dari mode simulasi ("SIM OFF")
    void onSimulationReset(SystemState& state);

private:
    void applyHardwareTone(bool toneOn);

    AlarmController controller_;
    bool            ledcReady_    = false;
    bool            lastHwToneOn_ = false;
};
