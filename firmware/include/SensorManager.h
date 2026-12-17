#pragma once

#include <Arduino.h>
#include <DHT.h>
#include "Config.h"
#include "EngineTempLogic.h"
#include "NtcMath.h"
#include "SystemState.h"

class SensorManager {
public:
    SensorManager();

    void begin(SystemState& state);
    void update(SystemState& state);

    // Dipanggil oleh SimSerialHandler saat nilai/mode simulasi diubah.
    // resetHistory = true hanya saat berganti jenis mode (mis. kembali ke SIM OFF),
    // sehingga urutan SIM TEMP / SIM MV beruntun tetap mempertahankan histeresis, EMA, dan laju kenaikan.
    void onSimulationChanged(SystemState& state, bool resetHistory);

private:
    void sampleEngineNtc(SystemState& state, bool forceImmediate);
    void sampleCabinDht(SystemState& state, bool forceImmediate);
    void sampleVoltmeter(SystemState& state, bool forceImmediate);

    DHT                  dht_;
    EmaFilter            ntcEma_;
    EmaFilter            voltEma_;
    EngineTempClassifier tempClassifier_;
    RapidRiseDetector    rapidRiseDetector_;

    uint32_t             lastNtcSampleMs_  = 0;
    uint32_t             lastDhtSampleMs_  = 0;
    uint32_t             lastVoltSampleMs_ = 0;
    bool                 firstNtcDone_     = false;
    bool                 firstVoltDone_    = false;
};
