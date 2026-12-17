#include "AlarmLogic.h"

namespace {

constexpr uint8_t alertBit(BleAlertCode code) {
    return static_cast<uint8_t>(1U << static_cast<uint8_t>(code));
}

AlarmId thermalSeverityToAlarm(uint8_t sev) {
    switch (sev) {
        case 3:  return AlarmId::OVERHEAT;
        case 2:  return AlarmId::WARNING;
        case 1:  return AlarmId::TEMP_RISE;
        default: return AlarmId::NONE;
    }
}

AlarmId pickHigher(AlarmId a, AlarmId b) {
    return (static_cast<uint8_t>(b) > static_cast<uint8_t>(a)) ? b : a;
}

}  // namespace

void AlarmController::begin(SystemState& state) {
    bootStartMs_          = state.nowMs;
    bootPhaseActive_      = true;
    manualTestActive_     = false;
    manualTestStartMs_    = 0;
    lastFatigueMarkMs_    = state.nowMs;

    mutedThermalSeverity_ = 0;
    sensorErrMuted_       = false;
    lowBattMuted_         = false;
    oilMuted_             = false;

    activePatternAlarm_   = AlarmId::NONE;
    patternStartMs_       = state.nowMs;
    prevConditionMask_    = 0;

    update(state);
}

uint8_t AlarmController::computeThermalSeverity(const SystemState& state) {
    if (!state.engineTempValid || state.engineStatus == EngineTempStatus::SENSOR_ERR) {
        return 0;
    }
    if (state.engineStatus == EngineTempStatus::OVERHEAT) {
        return 3;
    }
    if (state.engineStatus == EngineTempStatus::WARNING) {
        return 2;
    }
    if (state.rapidTempRiseActive) {
        return 1;
    }
    return 0;
}

bool AlarmController::isSensorErrActive(const SystemState& state) {
    return (!state.engineTempValid || state.engineStatus == EngineTempStatus::SENSOR_ERR);
}

bool AlarmController::isLowBattActive(const SystemState& state) {
    return (state.voltmeterEnabled && state.lowBatteryActive);
}

bool AlarmController::isOilDueActive(const SystemState& state) {
    if (state.simOilActive) {
        return true;
    }
    if (state.oilIntervalKm <= 0.0f) {
        return false;
    }
    return (state.oilDistanceMeters >= (state.oilIntervalKm * 1000.0f));
}

void AlarmController::update(SystemState& state) {
    // 1. Evaluasi pengingat istirahat tiap 2 jam sejak perangkat menyala
    while ((uint32_t)(state.nowMs - lastFatigueMarkMs_) >= Config::FATIGUE_INTERVAL_MS) {
        lastFatigueMarkMs_ += Config::FATIGUE_INTERVAL_MS;
        state.fatigueAlertActive = true;
    }
    if (state.simFatigueTrigger) {
        state.simFatigueTrigger  = false;
        state.fatigueAlertActive = true;
    }

    // 2. Evaluasi seluruh kondisi alarm saat ini
    const uint8_t thermalSev = computeThermalSeverity(state);
    const bool    sensorErr  = isSensorErrActive(state);
    const bool    lowBatt    = isLowBattActive(state);
    const bool    fatigue    = state.fatigueAlertActive;
    const bool    oilDue     = isOilDueActive(state);

    // 3. Catat transisi tepi naik (0 -> 1) untuk antrean notifikasi BLE Tahap 6
    uint8_t condMask = 0;
    if (state.engineTempValid && state.engineStatus == EngineTempStatus::WARNING) {
        condMask |= alertBit(BleAlertCode::ENG_HOT);
    }
    if (state.engineTempValid && state.engineStatus == EngineTempStatus::OVERHEAT) {
        condMask |= alertBit(BleAlertCode::OVERHEAT);
    }
    if (state.engineTempValid && state.rapidTempRiseActive) {
        condMask |= alertBit(BleAlertCode::TEMP_RISE);
    }
    if (sensorErr) {
        condMask |= alertBit(BleAlertCode::SENSOR_ERR);
    }
    if (fatigue) {
        condMask |= alertBit(BleAlertCode::FATIGUE);
    }
    if (oilDue) {
        condMask |= alertBit(BleAlertCode::OIL);
    }
    if (lowBatt) {
        condMask |= alertBit(BleAlertCode::LOW_BATT);
    }

    const uint8_t risingEdges = static_cast<uint8_t>(condMask & static_cast<uint8_t>(~prevConditionMask_));
    state.pendingBleAlertMask |= risingEdges;
    prevConditionMask_ = condMask;

    // 4. Ratchet mute: reset otomatis saat kondisi membaik, dan bunyi lagi saat memburuk
    if (thermalSev < mutedThermalSeverity_) {
        // Saat mesin mendingin (mis. OVERHEAT -> WARNING -> NORMAL), turunkan batas mute
        // sehingga tidak berbunyi saat mendingin, tetapi LANGSUNG berbunyi lagi bila naik kembali.
        mutedThermalSeverity_ = thermalSev;
    }
    if (!sensorErr) {
        sensorErrMuted_ = false;
    }
    if (!lowBatt) {
        lowBattMuted_ = false;
    }
    if (!oilDue) {
        oilMuted_ = false;
    }

    // 5. Tentukan kondisi tertinggi keseluruhan & alarm tertinggi yang belum di-mute
    AlarmId highestCond = AlarmId::NONE;
    AlarmId sounding    = AlarmId::NONE;

    if (oilDue) {
        highestCond = pickHigher(highestCond, AlarmId::OIL);
        if (!oilMuted_) {
            sounding = pickHigher(sounding, AlarmId::OIL);
        }
    }
    if (fatigue) {
        highestCond = pickHigher(highestCond, AlarmId::FATIGUE);
        sounding    = pickHigher(sounding, AlarmId::FATIGUE);
    }
    if (lowBatt) {
        highestCond = pickHigher(highestCond, AlarmId::LOW_BATT);
        if (!lowBattMuted_) {
            sounding = pickHigher(sounding, AlarmId::LOW_BATT);
        }
    }
    if (sensorErr) {
        highestCond = pickHigher(highestCond, AlarmId::SENSOR_ERR);
        if (!sensorErrMuted_) {
            sounding = pickHigher(sounding, AlarmId::SENSOR_ERR);
        }
    }
    if (thermalSev > 0) {
        const AlarmId thermalAlarm = thermalSeverityToAlarm(thermalSev);
        highestCond = pickHigher(highestCond, thermalAlarm);
        if (thermalSev > mutedThermalSeverity_) {
            sounding = pickHigher(sounding, thermalAlarm);
        }
    }

    state.highestAlarmCond = highestCond;
    state.soundingAlarm    = sounding;
    state.alarmMuted       = (highestCond != AlarmId::NONE) && (sounding == AlarmId::NONE);

    // 6. Pembangkitan pola nada buzzer non-blocking berbasis millis()
    // Prioritas a: Tes manual singkat via CLI Serial ("BUZZER TEST")
    if (manualTestActive_) {
        const uint32_t dt = state.nowMs - manualTestStartMs_;
        if (dt < Config::BUZZER_BOOT_BEEP_MS) {
            state.buzzerToneOn = true;
            return;
        }
        manualTestActive_ = false;
    }

    // Prioritas b: Self-test singkat saat boot (120 ms bunyi + 250 ms jeda tenang)
    if (bootPhaseActive_) {
        const uint32_t bootDt = state.nowMs - bootStartMs_;
        const uint32_t totalBootWindow = Config::BUZZER_BOOT_BEEP_MS + Config::BUZZER_BOOT_SETTLE_MS;
        if (bootDt < Config::BUZZER_BOOT_BEEP_MS) {
            state.buzzerToneOn = true;
            return;
        }
        if (bootDt < totalBootWindow) {
            state.buzzerToneOn = false;
            return;
        }
        bootPhaseActive_    = false;
        activePatternAlarm_ = AlarmId::NONE; // Paksa mulai dari awal siklus pola setelah boot settle
    }

    // Prioritas c: Pola alarm aktif
    if (sounding == AlarmId::NONE) {
        activePatternAlarm_ = AlarmId::NONE;
        state.buzzerToneOn  = false;
        return;
    }

    if (sounding != activePatternAlarm_) {
        activePatternAlarm_ = sounding;
        patternStartMs_     = state.nowMs;
    }

    const uint32_t elapsed = state.nowMs - patternStartMs_;
    state.buzzerToneOn = computePatternTone(sounding, elapsed);
}

bool AlarmController::muteIfSounding(SystemState& state) {
    if (state.soundingAlarm == AlarmId::NONE) {
        return false;
    }

    const uint8_t thermalSev = computeThermalSeverity(state);
    if (thermalSev > mutedThermalSeverity_) {
        mutedThermalSeverity_ = thermalSev;
    }
    if (isSensorErrActive(state)) {
        sensorErrMuted_ = true;
    }
    if (isLowBattActive(state)) {
        lowBattMuted_ = true;
    }
    if (state.fatigueAlertActive) {
        state.fatigueAlertActive = false;
    }
    if (isOilDueActive(state)) {
        oilMuted_ = true;
    }

    update(state);
    return true;
}

void AlarmController::triggerSelfTest(SystemState& state) {
    manualTestActive_  = true;
    manualTestStartMs_ = state.nowMs;
    update(state);
}

void AlarmController::resetMutes(SystemState& state) {
    mutedThermalSeverity_ = 0;
    sensorErrMuted_       = false;
    lowBattMuted_         = false;
    oilMuted_             = false;
    activePatternAlarm_   = AlarmId::NONE;
    update(state);
}

bool AlarmController::computePatternTone(AlarmId alarm, uint32_t elapsedMs) {
    switch (alarm) {
        case AlarmId::OVERHEAT: {
            // Darurat cepat kontinu: 120 ms ON, 120 ms OFF (siklus 240 ms)
            const uint32_t phase = elapsedMs % 240UL;
            return (phase < 120UL);
        }

        case AlarmId::WARNING: {
            // Peringatan suhu panas: 2 bip sedang tiap 2 detik
            // [0..200 ON], [200..350 OFF], [350..550 ON], [550..2000 OFF]
            const uint32_t phase = elapsedMs % 2000UL;
            return (phase < 200UL) || (phase >= 350UL && phase < 550UL);
        }

        case AlarmId::TEMP_RISE: {
            // Kenaikan suhu cepat: 3 bip pendek tiap 2.5 detik
            // [0..100 ON], [100..200 OFF], [200..300 ON], [300..400 OFF], [400..500 ON], [500..2500 OFF]
            const uint32_t phase = elapsedMs % 2500UL;
            return (phase < 100UL) ||
                   (phase >= 200UL && phase < 300UL) ||
                   (phase >= 400UL && phase < 500UL);
        }

        case AlarmId::SENSOR_ERR: {
            // Kerusakan sensor NTC: 1 nada panjang tiap 3 detik (600 ms ON, 2400 ms OFF)
            const uint32_t phase = elapsedMs % 3000UL;
            return (phase < 600UL);
        }

        case AlarmId::LOW_BATT: {
            // Aki rendah (opsional): 1 pendek + 1 panjang tiap 3.5 detik
            const uint32_t phase = elapsedMs % 3500UL;
            return (phase < 120UL) || (phase >= 240UL && phase < 640UL);
        }

        case AlarmId::FATIGUE: {
            // Pengingat istirahat 2 jam: 2 chirp ringan tiap 8 detik
            const uint32_t phase = elapsedMs % 8000UL;
            return (phase < 100UL) || (phase >= 250UL && phase < 350UL);
        }

        case AlarmId::OIL: {
            // Pengingat ganti oli: 1 chirp ringan tiap 10 detik
            const uint32_t phase = elapsedMs % 10000UL;
            return (phase < 150UL);
        }

        case AlarmId::NONE:
        default:
            return false;
    }
}
