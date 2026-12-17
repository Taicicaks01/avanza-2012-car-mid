#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include "Config.h"
#include "NvsLogic.h"
#include "SystemState.h"

// ============================================================================
// ConfigManager — Penyimpanan NVS (Preferences) dengan Wear-Leveling
// ============================================================================
class ConfigManager {
public:
    void begin(SystemState& state);
    void update(SystemState& state);

    bool saveSettings(
        SystemState& state,
        float ntcOffsetC,
        float voltmeterOffsetV,
        float oilIntervalKm,
        float rapidRiseThresholdCPerMin
    );

    bool resetOilOdometer(SystemState& state);
    bool resetMaxEngineTemp(SystemState& state);

    uint32_t sessionWriteCount() const { return sessionWrites_; }
    float    persistedMaxTempC() const { return wearTracker_.persistedMaxTempC(); }
    float    persistedOilMeters() const { return wearTracker_.persistedOilMeters(); }

private:
    Preferences    prefs_;
    NvsWearTracker wearTracker_;
    bool           nvsReady_      = false;
    uint32_t       sessionWrites_ = 0;
};
