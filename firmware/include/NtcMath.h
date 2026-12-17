#pragma once

#include <stdint.h>
#include "Config.h"
#include "SystemState.h"

struct NtcConversionResult {
    bool         valid         = false;
    NtcFaultType fault         = NtcFaultType::NONE;
    float        resistanceOhm = 0.0f;
    float        tempC         = 0.0f;
};

namespace NtcMath {

// Konversi tegangan titik bagi NTC ke resistansi & suhu (°C) menggunakan persamaan Beta:
//   R_ntc = R_series * V / (V_supply - V)
//   1/T   = 1/T0 + (1/Beta) * ln(R_ntc / R0)
// Sekaligus mendeteksi kondisi probe putus (V > openThresholdV) dan short (V < shortThresholdV).
NtcConversionResult convertNtcVoltage(
    float voltageV,
    float supplyV         = Config::NTC_SUPPLY_V,
    float seriesOhm       = Config::NTC_SERIES_RESISTOR_OHM,
    float nominalOhm      = Config::NTC_NOMINAL_RESISTANCE_OHM,
    float nominalTempC    = Config::NTC_NOMINAL_TEMP_C,
    float betaK           = Config::NTC_BETA_K,
    float openThresholdV  = Config::NTC_PROBE_OPEN_VOLTAGE_V,
    float shortThresholdV = Config::NTC_PROBE_SHORT_VOLTAGE_V
);

// Hitung titik embun (Dew Point) dalam °C dengan rumus Magnus-Tetens
float computeDewPointC(float tempC, float rhPercent);

// Hitung Heat Index dalam °C (regresi Rothfusz / Steadman)
float computeHeatIndexC(float tempC, float rhPercent);

}  // namespace NtcMath

// Filter Exponential Moving Average (EMA) ringan tanpa alokasi dinamis
class EmaFilter {
public:
    void reset() {
        initialized_ = false;
        value_ = 0.0f;
    }

    bool isInitialized() const { return initialized_; }
    float value() const { return value_; }

    float update(float sample, float alpha) {
        if (!initialized_) {
            value_ = sample;
            initialized_ = true;
        } else {
            value_ = alpha * sample + (1.0f - alpha) * value_;
        }
        return value_;
    }

private:
    bool  initialized_ = false;
    float value_       = 0.0f;
};
