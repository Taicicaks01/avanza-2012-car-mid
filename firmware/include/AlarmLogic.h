#pragma once

#include <stdint.h>
#include "Config.h"
#include "ProtocolParser.h"
#include "SystemState.h"

// ============================================================================
// AlarmController — Mesin State Murni Alarm, Mute, Eskalasi, & Pola Nada
// (Bebas ketergantungan hardware Arduino agar dapat diuji penuh oleh Unity)
// ============================================================================
class AlarmController {
public:
    void begin(SystemState& state);
    void update(SystemState& state);

    // Membungkam alarm yang sedang berbunyi saat ini.
    // Mengembalikan true apabila ada alarm aktif yang dibungkam, false jika sedang tidak berbunyi.
    bool muteIfSounding(SystemState& state);

    // Memicu bunyi singkat self-test (120 ms) secara non-blocking
    void triggerSelfTest(SystemState& state);

    // Mereset seluruh status mute (dipakai saat keluar dari mode simulasi)
    void resetMutes(SystemState& state);

    // Evaluasi fase ON/OFF pola gelombang buzzer untuk masing-masing jenis alarm
    static bool computePatternTone(AlarmId alarm, uint32_t elapsedMs);

private:
    static uint8_t computeThermalSeverity(const SystemState& state);
    static bool    isSensorErrActive(const SystemState& state);
    static bool    isLowBattActive(const SystemState& state);
    static bool    isOilDueActive(const SystemState& state);

    uint32_t bootStartMs_          = 0;
    bool     bootPhaseActive_      = false;

    uint32_t manualTestStartMs_    = 0;
    bool     manualTestActive_     = false;

    uint32_t lastFatigueMarkMs_    = 0;

    // Pelacak mute & eskalasi ("bunyi lagi jika status memburuk")
    uint8_t  mutedThermalSeverity_ = 0; // 0=none, 1=TEMP_RISE, 2=WARNING, 3=OVERHEAT
    bool     sensorErrMuted_       = false;
    bool     lowBattMuted_         = false;
    bool     oilMuted_             = false;

    // Pelacak pola nada aktif & deteksi tepi naik untuk notifikasi BLE Tahap 6
    AlarmId  activePatternAlarm_   = AlarmId::NONE;
    uint32_t patternStartMs_       = 0;
    uint8_t  prevConditionMask_    = 0;
};
