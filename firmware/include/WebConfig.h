#pragma once

#include <Arduino.h>
#include <DNSServer.h>
#include <WebServer.h>
#include "AlarmManager.h"
#include "Config.h"
#include "ConfigManager.h"
#include "SensorManager.h"
#include "SystemState.h"

// ============================================================================
// WebConfig — Portal Konfigurasi Wi-Fi AP Berpassword (BLE Dimatikan Saat Aktif)
// Isi: Offset NTC, Offset Voltmeter, Interval Oli, Reset Odometer Oli,
//      Ambang Kenaikan Cepat, Lihat/Reset Suhu Maksimum.
// ============================================================================
class WebConfig {
public:
    WebConfig();

    void begin(SystemState& state);
    void start(SystemState& state, ConfigManager& config, SensorManager& sensors, AlarmManager& alarm);
    void stop(SystemState& state);
    void update(SystemState& state);

    bool isRunning() const { return running_; }

private:
    void registerRoutes();
    void handleRoot();
    void handleSave();
    void handleResetOil();
    void handleResetMaxTemp();
    void handleExit();

    WebServer      server_;
    DNSServer      dnsServer_;
    bool           running_       = false;
    bool           routesBound_   = false;
    bool           exitScheduled_ = false;
    uint32_t       exitAtMs_      = 0;

    SystemState*   statePtr_      = nullptr;
    ConfigManager* configPtr_     = nullptr;
    SensorManager* sensorsPtr_    = nullptr;
    AlarmManager*  alarmPtr_      = nullptr;
};
