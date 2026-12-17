#pragma once

#include <Arduino.h>
#include "AlarmManager.h"
#include "BLEManager.h"
#include "ConfigManager.h"
#include "SensorManager.h"
#include "SystemState.h"

class SimSerialHandler {
public:
    void begin(const SystemState& state);
    void update(
        SystemState& state,
        SensorManager& sensors,
        AlarmManager& alarm,
        BLEManager& ble,
        ConfigManager& config
    );

    static void printSystemReport(
        const SystemState& state,
        const BLEManager& ble,
        const ConfigManager& config
    );
    static void printHelp();

private:
    void processCommand(
        char* line,
        SystemState& state,
        SensorManager& sensors,
        AlarmManager& alarm,
        BLEManager& ble,
        ConfigManager& config
    );
    void printPeriodicTelemetry(const SystemState& state);

    static constexpr size_t kCmdBufSize = 96;
    char     cmdBuf_[kCmdBufSize]{};
    size_t   cmdLen_          = 0;
    uint32_t lastTelemetryMs_ = 0;
    bool     bannerPrinted_   = false;
};
