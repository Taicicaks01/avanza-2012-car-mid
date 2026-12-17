#pragma once

#include <stdint.h>
#include "Config.h"
#include "SystemState.h"

struct StoredConfigData {
    float ntcOffsetC                = 0.0f;
    float voltmeterOffsetV          = 0.0f;
    float oilIntervalKm             = Config::DEFAULT_OIL_INTERVAL_KM;
    float oilDistanceMeters         = 0.0f;
    float rapidRiseThresholdCPerMin = Config::TEMP_RISE_DEFAULT_RATE_C_PER_MIN;
    float maxEngineTempC            = -100.0f;
};

// ============================================================================
// NvsLogic — Validasi Parameter & Pembatas Frekuensi Tulis NVS (Wear-Leveling)
// (Murni C++ tanpa ketergantungan hardware agar diuji penuh di Unity)
// ============================================================================
namespace NvsLogic {

float clampFloat(float val, float minVal, float maxVal, float fallbackVal);
void  sanitizeConfig(StoredConfigData& cfg);
void  applyLoadedConfig(const StoredConfigData& cfg, SystemState& state);

}  // namespace NvsLogic

class NvsWearTracker {
public:
    void init(float initialMaxTempC, float initialOilMeters, uint32_t nowMs);

    // Evaluasi apakah suhu maksimum perlu ditulis ke NVS sekarang:
    // - Menolak nilai selama mode simulasi aktif
    // - Mewajibkan kenaikan >= NVS_MAX_TEMP_MIN_DELTA_C (0.5°C) dari nilai tersimpan
    // - Menerapkan cooldown 60 detik (atau 10 detik saat menembus OVERHEAT >= 105°C)
    bool shouldPersistMaxTemp(const SystemState& state) const;
    void markMaxTempPersisted(float persistedTempC, uint32_t nowMs);

    // Evaluasi apakah akumulasi odometer oli perlu ditulis ke NVS sekarang:
    // - Mewajibkan pertambahan >= NVS_OIL_MIN_DELTA_M (500 m) & cooldown 60 detik
    bool shouldPersistOilDistance(const SystemState& state) const;
    void markOilDistancePersisted(float persistedMeters, uint32_t nowMs);

    float persistedMaxTempC() const { return persistedMaxTempC_; }
    float persistedOilMeters() const { return persistedOilMeters_; }

private:
    float    persistedMaxTempC_  = -100.0f;
    uint32_t lastMaxTempWriteMs_ = 0;

    float    persistedOilMeters_ = 0.0f;
    uint32_t lastOilWriteMs_     = 0;
};
