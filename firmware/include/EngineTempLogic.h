#pragma once

#include <stdint.h>
#include "Config.h"
#include "SystemState.h"

// ============================================================================
// Klasifikasi Status Suhu Mesin dengan Histeresis 2°C
//   COLD     : < 60°C
//   WARMUP   : 60 s.d. < 75°C
//   NORMAL   : 75 s.d. < 98°C
//   WARNING  : 98 s.d. < 105°C
//   OVERHEAT : >= 105°C
//   SENSOR_ERR jika sensor tidak valid (tidak pernah terbaca COLD).
// ============================================================================
class EngineTempClassifier {
public:
    void reset();

    EngineTempStatus update(
        bool  sensorValid,
        float tempC,
        float hysteresisC = Config::TEMP_HYSTERESIS_C
    );

    bool hasValidHistory() const { return hasValidHistory_; }

private:
    bool    hasValidHistory_ = false;
    uint8_t currentLevel_    = 0;  // 0=COLD, 1=WARMUP, 2=NORMAL, 3=WARNING, 4=OVERHEAT
};

// ============================================================================
// Detektor Kenaikan Suhu Cepat (TEMP_RISE)
// Aktif bila suhu saat ini > activeAboveC (90°C) dan laju kenaikan > threshold
// (default 8°C/menit) pada jendela pengamatan [15..60] detik.
// ============================================================================
class RapidRiseDetector {
public:
    static constexpr size_t kMaxSamples = 36;

    void reset();

    bool update(
        uint32_t nowMs,
        bool     sensorValid,
        float    tempC,
        float    activeAboveC         = Config::TEMP_RISE_ACTIVE_ABOVE_C,
        float    thresholdRateCPerMin = Config::TEMP_RISE_DEFAULT_RATE_C_PER_MIN,
        float*   outRateCPerMin       = nullptr
    );

private:
    struct Sample {
        uint32_t timestampMs = 0;
        float    tempC       = 0.0f;
    };

    Sample   ring_[kMaxSamples]{};
    size_t   head_            = 0;
    size_t   count_           = 0;
    uint32_t lastSampleTimeMs_ = 0;
    bool     hasLastSample_   = false;
};
