#include "ConfigManager.h"

namespace {

constexpr const char* kKeyNtcOffset   = "ntc_off";
constexpr const char* kKeyVoltOffset  = "v_off";
constexpr const char* kKeyOilInterval = "oil_int";
constexpr const char* kKeyOilMeters   = "oil_m";
constexpr const char* kKeyRiseThresh  = "rise_thr";
constexpr const char* kKeyMaxTemp     = "max_t";

}  // namespace

void ConfigManager::begin(SystemState& state) {
    nvsReady_ = prefs_.begin(Config::NVS_NAMESPACE, false);

    StoredConfigData cfg{};
    if (nvsReady_) {
        cfg.ntcOffsetC = prefs_.getFloat(kKeyNtcOffset, 0.0f);
        cfg.voltmeterOffsetV = prefs_.getFloat(kKeyVoltOffset, 0.0f);
        cfg.oilIntervalKm = prefs_.getFloat(kKeyOilInterval, Config::DEFAULT_OIL_INTERVAL_KM);
        cfg.oilDistanceMeters = prefs_.getFloat(kKeyOilMeters, 0.0f);
        cfg.rapidRiseThresholdCPerMin = prefs_.getFloat(
            kKeyRiseThresh, Config::TEMP_RISE_DEFAULT_RATE_C_PER_MIN
        );
        cfg.maxEngineTempC = prefs_.getFloat(kKeyMaxTemp, -100.0f);
    }

    NvsLogic::sanitizeConfig(cfg);
    NvsLogic::applyLoadedConfig(cfg, state);
    wearTracker_.init(cfg.maxEngineTempC, cfg.oilDistanceMeters, state.nowMs);
}

void ConfigManager::update(SystemState& state) {
    if (!nvsReady_) {
        return;
    }

    // 1. Simpan rekor suhu maksimum ke NVS secara terkendali (wear-leveling)
    if (wearTracker_.shouldPersistMaxTemp(state)) {
        prefs_.putFloat(kKeyMaxTemp, state.maxEngineTempC);
        wearTracker_.markMaxTempPersisted(state.maxEngineTempC, state.nowMs);
        ++sessionWrites_;
        Serial.printf("[NVS] Rekor suhu maksimum disimpan: %.1f C (total tulis sesi=%lu)\n",
                      state.maxEngineTempC,
                      static_cast<unsigned long>(sessionWrites_));
    }

    // 2. Simpan akumulasi jarak oli GPS secara terkendali (tiap >= 500 m & >= 60 detik)
    if (wearTracker_.shouldPersistOilDistance(state)) {
        prefs_.putFloat(kKeyOilMeters, state.oilDistanceMeters);
        wearTracker_.markOilDistancePersisted(state.oilDistanceMeters, state.nowMs);
        ++sessionWrites_;
        Serial.printf("[NVS] Odometer oli disimpan: %.2f km (total tulis sesi=%lu)\n",
                      state.oilDistanceMeters / 1000.0f,
                      static_cast<unsigned long>(sessionWrites_));
    }
}

bool ConfigManager::saveSettings(
    SystemState& state,
    float ntcOffsetC,
    float voltmeterOffsetV,
    float oilIntervalKm,
    float rapidRiseThresholdCPerMin
) {
    StoredConfigData cfg{};
    cfg.ntcOffsetC                = ntcOffsetC;
    cfg.voltmeterOffsetV          = voltmeterOffsetV;
    cfg.oilIntervalKm             = oilIntervalKm;
    cfg.oilDistanceMeters         = state.oilDistanceMeters;
    cfg.rapidRiseThresholdCPerMin = rapidRiseThresholdCPerMin;
    cfg.maxEngineTempC            = state.maxEngineTempC;

    NvsLogic::sanitizeConfig(cfg);

    state.ntcOffsetC                = cfg.ntcOffsetC;
    state.voltmeterOffsetV          = cfg.voltmeterOffsetV;
    state.oilIntervalKm             = cfg.oilIntervalKm;
    state.rapidRiseThresholdCPerMin = cfg.rapidRiseThresholdCPerMin;

    if (!nvsReady_) {
        return false;
    }

    prefs_.putFloat(kKeyNtcOffset,   cfg.ntcOffsetC);
    prefs_.putFloat(kKeyVoltOffset,  cfg.voltmeterOffsetV);
    prefs_.putFloat(kKeyOilInterval, cfg.oilIntervalKm);
    prefs_.putFloat(kKeyRiseThresh,  cfg.rapidRiseThresholdCPerMin);
    ++sessionWrites_;
    return true;
}

bool ConfigManager::resetOilOdometer(SystemState& state) {
    state.oilDistanceMeters = 0.0f;
    wearTracker_.markOilDistancePersisted(0.0f, state.nowMs);

    if (!nvsReady_) {
        return false;
    }

    prefs_.putFloat(kKeyOilMeters, 0.0f);
    ++sessionWrites_;
    return true;
}

bool ConfigManager::resetMaxEngineTemp(SystemState& state) {
    const float newBaseline =
        (state.simMode == SimEngineMode::OFF && state.engineTempValid)
            ? state.engineTempFilteredC
            : -100.0f;

    state.maxEngineTempC = newBaseline;
    wearTracker_.markMaxTempPersisted(newBaseline, state.nowMs);

    if (!nvsReady_) {
        return false;
    }

    prefs_.putFloat(kKeyMaxTemp, newBaseline);
    ++sessionWrites_;
    return true;
}
