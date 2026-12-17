#include "NvsLogic.h"
#include <math.h>

namespace NvsLogic {

float clampFloat(float val, float minVal, float maxVal, float fallbackVal) {
    if (isnan(val) || isinf(val)) {
        return fallbackVal;
    }
    if (val < minVal) {
        return minVal;
    }
    if (val > maxVal) {
        return maxVal;
    }
    return val;
}

void sanitizeConfig(StoredConfigData& cfg) {
    cfg.ntcOffsetC = clampFloat(cfg.ntcOffsetC, -15.0f, 15.0f, 0.0f);
    cfg.voltmeterOffsetV = clampFloat(cfg.voltmeterOffsetV, -3.0f, 3.0f, 0.0f);
    cfg.oilIntervalKm = clampFloat(
        cfg.oilIntervalKm, 500.0f, 50000.0f, Config::DEFAULT_OIL_INTERVAL_KM
    );
    cfg.oilDistanceMeters = clampFloat(cfg.oilDistanceMeters, 0.0f, 1000000000.0f, 0.0f);
    cfg.rapidRiseThresholdCPerMin = clampFloat(
        cfg.rapidRiseThresholdCPerMin, 2.0f, 60.0f, Config::TEMP_RISE_DEFAULT_RATE_C_PER_MIN
    );
    cfg.maxEngineTempC = clampFloat(cfg.maxEngineTempC, -100.0f, 250.0f, -100.0f);
}

void applyLoadedConfig(const StoredConfigData& cfg, SystemState& state) {
    state.ntcOffsetC                = cfg.ntcOffsetC;
    state.voltmeterOffsetV          = cfg.voltmeterOffsetV;
    state.oilIntervalKm             = cfg.oilIntervalKm;
    state.oilDistanceMeters         = cfg.oilDistanceMeters;
    state.rapidRiseThresholdCPerMin = cfg.rapidRiseThresholdCPerMin;
    state.maxEngineTempC            = cfg.maxEngineTempC;
}

}  // namespace NvsLogic

void NvsWearTracker::init(float initialMaxTempC, float initialOilMeters, uint32_t nowMs) {
    persistedMaxTempC_  = initialMaxTempC;
    lastMaxTempWriteMs_ = nowMs;
    persistedOilMeters_ = initialOilMeters;
    lastOilWriteMs_     = nowMs;
}

bool NvsWearTracker::shouldPersistMaxTemp(const SystemState& state) const {
    // Jangan pernah menulis suhu palsu mode simulasi ke flash NVS
    if (state.simMode != SimEngineMode::OFF || !state.engineTempValid) {
        return false;
    }
    if (isnan(state.maxEngineTempC) || state.maxEngineTempC < -50.0f) {
        return false;
    }

    // Harus naik minimal 0.5°C di atas nilai yang sudah tersimpan di NVS
    if (state.maxEngineTempC < (persistedMaxTempC_ + Config::NVS_MAX_TEMP_MIN_DELTA_C)) {
        return false;
    }

    const uint32_t elapsed = state.nowMs - lastMaxTempWriteMs_;

    // Fast-commit (10 detik) apabila suhu maksimum menembus zona darurat OVERHEAT (>= 105°C)
    // agar jejak overheat tetap terekam sebelum pengemudi mematikan kunci kontak ACC
    if (state.maxEngineTempC >= Config::TEMP_OVERHEAT_C) {
        if (persistedMaxTempC_ < Config::TEMP_OVERHEAT_C ||
            elapsed >= Config::NVS_URGENT_COOLDOWN_MS) {
            return (elapsed >= Config::NVS_URGENT_COOLDOWN_MS) ||
                   (persistedMaxTempC_ < Config::TEMP_OVERHEAT_C);
        }
    }

    // Kondisi normal: batasi penulisan maksimal 1 kali tiap 60 detik
    return (elapsed >= Config::NVS_SAVE_COOLDOWN_MS);
}

void NvsWearTracker::markMaxTempPersisted(float persistedTempC, uint32_t nowMs) {
    persistedMaxTempC_  = persistedTempC;
    lastMaxTempWriteMs_ = nowMs;
}

bool NvsWearTracker::shouldPersistOilDistance(const SystemState& state) const {
    if (isnan(state.oilDistanceMeters) || state.oilDistanceMeters < 0.0f) {
        return false;
    }
    if (state.oilDistanceMeters < (persistedOilMeters_ + Config::NVS_OIL_MIN_DELTA_M)) {
        return false;
    }

    const uint32_t elapsed = state.nowMs - lastOilWriteMs_;
    return (elapsed >= Config::NVS_SAVE_COOLDOWN_MS);
}

void NvsWearTracker::markOilDistancePersisted(float persistedMeters, uint32_t nowMs) {
    persistedOilMeters_ = persistedMeters;
    lastOilWriteMs_     = nowMs;
}
