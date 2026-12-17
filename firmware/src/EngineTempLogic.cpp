#include "EngineTempLogic.h"
#include <math.h>

namespace {

constexpr float kUpwardThresholds[4] = {
    Config::TEMP_WARMUP_C,   // 0 -> 1 (60°C)
    Config::TEMP_NORMAL_C,   // 1 -> 2 (75°C)
    Config::TEMP_WARNING_C,  // 2 -> 3 (98°C)
    Config::TEMP_OVERHEAT_C  // 3 -> 4 (105°C)
};

EngineTempStatus levelToStatus(uint8_t level) {
    switch (level) {
        case 0:  return EngineTempStatus::COLD;
        case 1:  return EngineTempStatus::WARMUP;
        case 2:  return EngineTempStatus::NORMAL;
        case 3:  return EngineTempStatus::WARNING;
        default: return EngineTempStatus::OVERHEAT;
    }
}

uint8_t classifyDirect(float tempC) {
    uint8_t lvl = 0;
    while (lvl < 4 && tempC >= kUpwardThresholds[lvl]) {
        ++lvl;
    }
    return lvl;
}

}  // namespace

void EngineTempClassifier::reset() {
    hasValidHistory_ = false;
    currentLevel_    = 0;
}

EngineTempStatus EngineTempClassifier::update(bool sensorValid, float tempC, float hysteresisC) {
    if (!sensorValid || isnan(tempC) || isinf(tempC)) {
        hasValidHistory_ = false;
        return EngineTempStatus::SENSOR_ERR;
    }

    if (hysteresisC < 0.0f) {
        hysteresisC = 0.0f;
    }

    if (!hasValidHistory_) {
        currentLevel_    = classifyDirect(tempC);
        hasValidHistory_ = true;
        return levelToStatus(currentLevel_);
    }

    // Kenaikan suhu: segera naik begitu mencapai ambang nominal (demi keselamatan overheat)
    while (currentLevel_ < 4 && tempC >= kUpwardThresholds[currentLevel_]) {
        ++currentLevel_;
    }

    // Penurunan suhu: harus turun melewati (ambang - histeresis 2°C) sebelum status turun
    while (currentLevel_ > 0 && tempC < (kUpwardThresholds[currentLevel_ - 1] - hysteresisC)) {
        --currentLevel_;
    }

    return levelToStatus(currentLevel_);
}

void RapidRiseDetector::reset() {
    head_             = 0;
    count_            = 0;
    lastSampleTimeMs_ = 0;
    hasLastSample_    = false;
}

bool RapidRiseDetector::update(
    uint32_t nowMs,
    bool     sensorValid,
    float    tempC,
    float    activeAboveC,
    float    thresholdRateCPerMin,
    float*   outRateCPerMin
) {
    if (outRateCPerMin != nullptr) {
        *outRateCPerMin = 0.0f;
    }

    if (!sensorValid || isnan(tempC) || isinf(tempC)) {
        reset();
        return false;
    }

    // Simpan sampel ke ring buffer tiap TEMP_RISE_SAMPLE_PERIOD_MS (2 detik)
    if (!hasLastSample_ || (uint32_t)(nowMs - lastSampleTimeMs_) >= Config::TEMP_RISE_SAMPLE_PERIOD_MS) {
        ring_[head_] = Sample{nowMs, tempC};
        head_ = (head_ + 1) % kMaxSamples;
        if (count_ < kMaxSamples) {
            ++count_;
        }
        lastSampleTimeMs_ = nowMs;
        hasLastSample_    = true;
    }

    float maxRateCPerMin = 0.0f;
    bool  hasWindow      = false;
    bool  triggered      = false;

    for (size_t i = 0; i < count_; ++i) {
        // Iterasi seluruh sampel yang tersimpan
        const size_t idx = (head_ + kMaxSamples - 1 - i) % kMaxSamples;
        const uint32_t dtMs = nowMs - ring_[idx].timestampMs;

        if (dtMs < Config::TEMP_RISE_MIN_WINDOW_MS) {
            continue;
        }
        if (dtMs > Config::TEMP_RISE_MAX_WINDOW_MS + Config::TEMP_RISE_SAMPLE_PERIOD_MS) {
            break;
        }

        const float deltaC = tempC - ring_[idx].tempC;
        const float rate   = (deltaC * 60000.0f) / static_cast<float>(dtMs);

        if (!hasWindow || rate > maxRateCPerMin) {
            maxRateCPerMin = rate;
            hasWindow      = true;
        }

        if (tempC > activeAboveC &&
            deltaC >= Config::TEMP_RISE_MIN_DELTA_C &&
            rate > thresholdRateCPerMin) {
            triggered = true;
        }
    }

    if (outRateCPerMin != nullptr && hasWindow) {
        *outRateCPerMin = maxRateCPerMin;
    }

    return triggered;
}
