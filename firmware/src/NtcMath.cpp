#include "NtcMath.h"
#include <math.h>

namespace NtcMath {

NtcConversionResult convertNtcVoltage(
    float voltageV,
    float supplyV,
    float seriesOhm,
    float nominalOhm,
    float nominalTempC,
    float betaK,
    float openThresholdV,
    float shortThresholdV
) {
    NtcConversionResult res{};

    if (isnan(voltageV) || isinf(voltageV)) {
        res.valid = false;
        res.fault = NtcFaultType::PROBE_OPEN;
        return res;
    }

    // Deteksi probe putus (tegangan mendekati Vsupply)
    if (voltageV > openThresholdV || voltageV >= (supplyV - 0.001f)) {
        res.valid = false;
        res.fault = NtcFaultType::PROBE_OPEN;
        return res;
    }

    // Deteksi probe korslet ke GND (tegangan mendekati 0V)
    if (voltageV < shortThresholdV || voltageV <= 0.0001f) {
        res.valid = false;
        res.fault = NtcFaultType::PROBE_SHORT;
        return res;
    }

    const float denom = supplyV - voltageV;
    if (denom <= 0.0001f || seriesOhm <= 0.0f || nominalOhm <= 0.0f || betaK <= 0.0f) {
        res.valid = false;
        res.fault = NtcFaultType::PROBE_OPEN;
        return res;
    }

    // R_ntc = 2200 * V / (Vsupply - V)
    const float rNtc = seriesOhm * (voltageV / denom);
    if (rNtc <= 0.0f) {
        res.valid = false;
        res.fault = NtcFaultType::PROBE_SHORT;
        return res;
    }

    // Persamaan Beta: 1/T = 1/T0 + (1/B) * ln(R_ntc / R0)
    const float t0Kelvin = nominalTempC + 273.15f;
    const float invT = (1.0f / t0Kelvin) + (1.0f / betaK) * logf(rNtc / nominalOhm);
    if (invT <= 0.0f) {
        res.valid = false;
        res.fault = NtcFaultType::PROBE_SHORT;
        return res;
    }

    res.valid         = true;
    res.fault         = NtcFaultType::NONE;
    res.resistanceOhm = rNtc;
    res.tempC         = (1.0f / invT) - 273.15f;
    return res;
}

float computeDewPointC(float tempC, float rhPercent) {
    if (isnan(tempC) || isnan(rhPercent)) {
        return 0.0f;
    }
    float rh = rhPercent;
    if (rh < 1.0f) rh = 1.0f;
    if (rh > 100.0f) rh = 100.0f;

    // Konstanta Magnus-Tetens
    constexpr float kA = 17.62f;
    constexpr float kB = 243.12f;

    const float gamma = logf(rh / 100.0f) + (kA * tempC) / (kB + tempC);
    return (kB * gamma) / (kA - gamma);
}

float computeHeatIndexC(float tempC, float rhPercent) {
    if (isnan(tempC) || isnan(rhPercent)) {
        return 0.0f;
    }
    float rh = rhPercent;
    if (rh < 0.0f) rh = 0.0f;
    if (rh > 100.0f) rh = 100.0f;

    // Konversi ke °F sesuai standar persamaan NOAA / Rothfusz
    const float tF = tempC * 1.8f + 32.0f;

    // Formula Steadman untuk suhu moderat
    float hiF = 0.5f * (tF + 61.0f + ((tF - 68.0f) * 1.2f) + (rh * 0.094f));

    if (hiF >= 80.0f) {
        // Regresi penuh Rothfusz
        hiF = -42.379f
            + 2.04901523f * tF
            + 10.14333127f * rh
            - 0.22475541f * tF * rh
            - 0.00683783f * tF * tF
            - 0.05481717f * rh * rh
            + 0.00122874f * tF * tF * rh
            + 0.00085282f * tF * rh * rh
            - 0.00000199f * tF * tF * rh * rh;

        if (rh < 13.0f && tF >= 80.0f && tF <= 112.0f) {
            const float adj = ((13.0f - rh) * 0.25f) * sqrtf((17.0f - fabsf(tF - 95.0f)) / 17.0f);
            hiF -= adj;
        } else if (rh > 85.0f && tF >= 80.0f && tF <= 87.0f) {
            const float adj = ((rh - 85.0f) * 0.1f) * ((87.0f - tF) * 0.2f);
            hiF += adj;
        }
    }

    return (hiF - 32.0f) / 1.8f;
}

}  // namespace NtcMath
