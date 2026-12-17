#include "SensorManager.h"
#include <math.h>

SensorManager::SensorManager()
    : dht_(Config::PIN_DHT22, DHT22) {}

void SensorManager::begin(SystemState& state) {
    analogReadResolution(12);
    analogSetPinAttenuation(Config::PIN_NTC, ADC_11db);

#if FEATURE_BATTERY_VOLTMETER
    analogSetPinAttenuation(Config::PIN_VOLTMETER, ADC_11db);
    state.voltmeterEnabled = true;
#else
    state.voltmeterEnabled = false;
#endif

    dht_.begin();

    ntcEma_.reset();
    voltEma_.reset();
    tempClassifier_.reset();
    rapidRiseDetector_.reset();

    state.nowMs = millis();
    sampleEngineNtc(state, true);
    // Catatan: DHT22 membutuhkan waktu stabilisasi ~1-2 detik setelah power-up,
    // sehingga pembacaan pertama dijadwalkan non-blocking oleh update().
    lastDhtSampleMs_ = state.nowMs;

#if FEATURE_BATTERY_VOLTMETER
    sampleVoltmeter(state, true);
#endif
}

void SensorManager::onSimulationChanged(SystemState& state, bool resetHistory) {
    if (resetHistory) {
        ntcEma_.reset();
        tempClassifier_.reset();
        rapidRiseDetector_.reset();
    }
    // Evaluasi ulang segera tanpa menunggu interval periodik
    sampleEngineNtc(state, true);
    if (state.simCabinEnabled) {
        sampleCabinDht(state, true);
    } else if (resetHistory) {
        // Bersihkan nilai simulasi kabin lama & baca sensor DHT22 fisik sekarang
        state.cabinValid      = false;
        state.cabinTempC      = 0.0f;
        state.cabinHumidityRh = 0.0f;
        state.cabinDewPointC  = 0.0f;
        state.cabinHeatIndexC = 0.0f;
        sampleCabinDht(state, true);
    }
}

void SensorManager::update(SystemState& state) {
    sampleEngineNtc(state, false);
    sampleCabinDht(state, false);
#if FEATURE_BATTERY_VOLTMETER
    sampleVoltmeter(state, false);
#endif
}

void SensorManager::sampleEngineNtc(SystemState& state, bool forceImmediate) {
    if (!forceImmediate && firstNtcDone_ &&
        (uint32_t)(state.nowMs - lastNtcSampleMs_) < Config::NTC_SAMPLE_INTERVAL_MS) {
        return;
    }
    lastNtcSampleMs_ = state.nowMs;
    firstNtcDone_    = true;

    // 1. Mode Simulasi Suhu Langsung (SIM TEMP <val>)
    if (state.simMode == SimEngineMode::FAKE_TEMP) {
        state.ntcFault            = NtcFaultType::NONE;
        state.engineTempValid     = true;
        state.engineTempRawC      = state.simEngineTempC;
        state.engineTempFilteredC = state.simEngineTempC + state.ntcOffsetC;

        state.engineStatus = tempClassifier_.update(
            true, state.engineTempFilteredC, Config::TEMP_HYSTERESIS_C);

        state.rapidTempRiseActive = rapidRiseDetector_.update(
            state.nowMs,
            true,
            state.engineTempFilteredC,
            Config::TEMP_RISE_ACTIVE_ABOVE_C,
            state.rapidRiseThresholdCPerMin,
            &state.engineRiseRateCPerMin
        );
        return;
    }

    // 2. Pembacaan Tegangan ADC (Fisik atau Simulasi OPEN / SHORT / MV)
    uint32_t mv = 0;
    uint16_t rawAdc = 0;

    switch (state.simMode) {
        case SimEngineMode::FAKE_OPEN:
            rawAdc = 4095;
            mv     = 3280;  // > 3150 mV (3.15V) -> Probe Putus
            break;
        case SimEngineMode::FAKE_SHORT:
            rawAdc = 0;
            mv     = 20;    // < 100 mV (0.10V)  -> Probe Short ke GND
            break;
        case SimEngineMode::FAKE_MILLIVOLTS:
            rawAdc = static_cast<uint16_t>((state.simMilliVolts * 4095UL) / 3300UL);
            mv     = state.simMilliVolts;
            break;
        case SimEngineMode::OFF:
        default:
            rawAdc = analogRead(Config::PIN_NTC);
            mv     = analogReadMilliVolts(Config::PIN_NTC);
            break;
    }

    state.ntcRawAdc     = rawAdc;
    state.ntcMilliVolts = mv;
    state.ntcVoltageV   = static_cast<float>(mv) / 1000.0f;

    // 3. Konversi NTC + Deteksi Probe Putus / Short
    const NtcConversionResult conv = NtcMath::convertNtcVoltage(state.ntcVoltageV);

    if (!conv.valid) {
        ntcEma_.reset();
        state.ntcFault              = conv.fault;
        state.engineTempValid       = false;
        state.ntcResistanceOhm      = 0.0f;
        state.engineTempRawC        = 0.0f;
        state.engineTempFilteredC   = 0.0f;
        state.engineStatus          = tempClassifier_.update(false, NAN);
        state.rapidTempRiseActive   = rapidRiseDetector_.update(
            state.nowMs, false, NAN,
            Config::TEMP_RISE_ACTIVE_ABOVE_C,
            state.rapidRiseThresholdCPerMin,
            &state.engineRiseRateCPerMin
        );
        return;
    }

    // 4. Filter EMA + Offset Kalibrasi
    state.ntcFault            = NtcFaultType::NONE;
    state.engineTempValid     = true;
    state.ntcResistanceOhm    = conv.resistanceOhm;
    state.engineTempRawC      = conv.tempC;

    const float emaTempC      = ntcEma_.update(conv.tempC, Config::NTC_EMA_ALPHA);
    state.engineTempFilteredC = emaTempC + state.ntcOffsetC;

    // 5. Klasifikasi Status (Histeresis 2°C) & Laju Kenaikan Cepat
    state.engineStatus = tempClassifier_.update(
        true, state.engineTempFilteredC, Config::TEMP_HYSTERESIS_C);

    state.rapidTempRiseActive = rapidRiseDetector_.update(
        state.nowMs,
        true,
        state.engineTempFilteredC,
        Config::TEMP_RISE_ACTIVE_ABOVE_C,
        state.rapidRiseThresholdCPerMin,
        &state.engineRiseRateCPerMin
    );

    // Hanya perbarui rekor suhu maksimum dari sensor fisik asli (bukan simulasi)
    if (state.simMode == SimEngineMode::OFF &&
        state.engineTempFilteredC > state.maxEngineTempC) {
        state.maxEngineTempC = state.engineTempFilteredC;
    }
}

void SensorManager::sampleCabinDht(SystemState& state, bool forceImmediate) {
    if (!forceImmediate &&
        (uint32_t)(state.nowMs - lastDhtSampleMs_) < Config::DHT_SAMPLE_INTERVAL_MS) {
        return;
    }
    lastDhtSampleMs_ = state.nowMs;

    float tC = NAN;
    float rh = NAN;

    if (state.simCabinEnabled) {
        tC = state.simCabinTempC;
        rh = state.simCabinRh;
    } else {
        tC = dht_.readTemperature(false);
        rh = dht_.readHumidity();
    }

    if (isnan(tC) || isnan(rh) || rh < 0.0f || rh > 100.0f || tC < -40.0f || tC > 85.0f) {
        state.cabinValid = false;
        return;
    }

    state.cabinValid      = true;
    state.cabinTempC      = tC;
    state.cabinHumidityRh = rh;
    state.cabinDewPointC  = NtcMath::computeDewPointC(tC, rh);
    state.cabinHeatIndexC = NtcMath::computeHeatIndexC(tC, rh);
}

void SensorManager::sampleVoltmeter(SystemState& state, bool forceImmediate) {
#if FEATURE_BATTERY_VOLTMETER
    if (!forceImmediate && firstVoltDone_ &&
        (uint32_t)(state.nowMs - lastVoltSampleMs_) < Config::VOLTMETER_SAMPLE_MS) {
        return;
    }
    lastVoltSampleMs_ = state.nowMs;
    firstVoltDone_    = true;

    const uint32_t mv = analogReadMilliVolts(Config::PIN_VOLTMETER);
    const float pinV  = static_cast<float>(mv) / 1000.0f;
    const float rawBattV = pinV * Config::VOLTMETER_DIVIDER_RATIO;
    state.batteryVoltageV  = voltEma_.update(rawBattV, 0.25f) + state.voltmeterOffsetV;
    state.lowBatteryActive = (state.batteryVoltageV < Config::LOW_BATT_THRESHOLD_V);
#else
    (void)state;
    (void)forceImmediate;
#endif
}
