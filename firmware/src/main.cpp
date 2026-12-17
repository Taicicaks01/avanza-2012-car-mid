#include <Arduino.h>
#include "AlarmManager.h"
#include "BLEManager.h"
#include "ButtonHandler.h"
#include "ButtonLogic.h"
#include "Config.h"
#include "ConfigManager.h"
#include "DisplayManager.h"
#include "SensorManager.h"
#include "SimSerialHandler.h"
#include "SystemState.h"
#include "WebConfig.h"

namespace {

SystemState      gState;
ConfigManager    gConfig;
SensorManager    gSensors;
DisplayManager   gDisplay;
SimSerialHandler gSimSerial;
AlarmManager     gAlarm;
ButtonHandler    gButton;
BLEManager       gBle;
WebConfig        gWebConfig;

}  // namespace

void setup() {
    // Pastikan pin buzzer aman (LOW / mati) sejak awal boot
    pinMode(Config::PIN_BUZZER, OUTPUT);
    digitalWrite(Config::PIN_BUZZER, LOW);

    gState.nowMs = millis();

    gConfig.begin(gState);
    gWebConfig.begin(gState);
    gSimSerial.begin(gState);
    gSensors.begin(gState);
    gAlarm.begin(gState);
    gButton.begin(gState);
    gDisplay.begin(gState);
    gBle.begin(gState);
}

void loop() {
    // Loop utama berbasis millis() murni tanpa delay()
    gState.nowMs = millis();

    UiCycleLogic::tickLocalClock(gState);
    gSimSerial.update(gState, gSensors, gAlarm, gBle, gConfig);
    gButton.update(gState, gAlarm);
    gSensors.update(gState);
    gAlarm.update(gState);

    // Aturan koeksistensi radio eksklusif:
    // Saat WebConfig Wi-Fi AP aktif, BLE dimatikan sepenuhnya (dan sebaliknya)
    if (gState.webConfigActive) {
        if (gState.bleInitialized) {
            gBle.stop(gState);
        }
        if (!gWebConfig.isRunning()) {
            gWebConfig.start(gState, gConfig, gSensors, gAlarm);
        }
    } else {
        if (gWebConfig.isRunning()) {
            gWebConfig.stop(gState);
        }
        if (!gState.bleInitialized) {
            gBle.begin(gState);
        }
    }

    gBle.update(gState);
    gConfig.update(gState);
    gWebConfig.update(gState);
    gDisplay.update(gState);
}
