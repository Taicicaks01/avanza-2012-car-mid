#include "SimSerialHandler.h"
#include "ButtonHandler.h"
#include "ButtonLogic.h"
#include "ProtocolParser.h"
#include <Esp.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

void trimWhitespace(char* s) {
    if (s == nullptr) return;
    size_t len = strlen(s);
    while (len > 0 && isspace(static_cast<unsigned char>(s[len - 1]))) {
        s[--len] = '\0';
    }
    size_t start = 0;
    while (s[start] != '\0' && isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    if (start > 0) {
        memmove(s, s + start, len - start + 1);
    }
}

void toUpperInPlace(char* s) {
    for (size_t i = 0; s[i] != '\0'; ++i) {
        s[i] = static_cast<char>(toupper(static_cast<unsigned char>(s[i])));
    }
}

}  // namespace

void SimSerialHandler::begin(const SystemState& state) {
    Serial.begin(115200);
    lastTelemetryMs_ = state.nowMs;
    bannerPrinted_   = false;
}

void SimSerialHandler::update(
    SystemState& state,
    SensorManager& sensors,
    AlarmManager& alarm,
    BLEManager& ble,
    ConfigManager& config
) {
    if (!bannerPrinted_ && Serial) {
        bannerPrinted_ = true;
        Serial.println();
        Serial.println(F("============================================================================"));
        Serial.println(F(" Car MID (1-DIN) Avanza 2012 - ESP32-C3 [Tahap 6: Full BLE HID + Custom GATT]"));
        Serial.println(F("============================================================================"));
        printSystemReport(state, ble, config);
        printHelp();
    }

    while (Serial.available() > 0) {
        const char c = static_cast<char>(Serial.read());
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            cmdBuf_[cmdLen_] = '\0';
            trimWhitespace(cmdBuf_);
            if (cmdBuf_[0] != '\0') {
                processCommand(cmdBuf_, state, sensors, alarm, ble, config);
            }
            cmdLen_ = 0;
            continue;
        }
        if (cmdLen_ < (kCmdBufSize - 1)) {
            cmdBuf_[cmdLen_++] = c;
        }
    }

    if (state.serialPeriodicLog &&
        (uint32_t)(state.nowMs - lastTelemetryMs_) >= Config::SERIAL_TELEMETRY_PERIOD_MS) {
        lastTelemetryMs_ = state.nowMs;
        printPeriodicTelemetry(state);
    }
}

void SimSerialHandler::printHelp() {
    Serial.println(F("\n--- Perintah Mode Simulasi, Alarm, Tombol, & OLED Serial ---"));
    Serial.println(F("  SIM TEMP <C>          : Palsukan suhu mesin dalam °C (mis: SIM TEMP 99.5)"));
    Serial.println(F("  SIM OPEN / SIM SHORT  : Simulasikan probe NTC putus / korslet GND"));
    Serial.println(F("  SIM MV <mV>           : Simulasikan tegangan ADC NTC dalam mV (mis: SIM MV 1080)"));
    Serial.println(F("  SIM CABIN <C> <RH>    : Simulasikan sensor kabin DHT22 (mis: SIM CABIN 27.5 65)"));
    Serial.println(F("  SIM TIME <HH:MM:SS>   : Sinkronkan jam & uji auto-dim (atau SIM TIME OFF)"));
    Serial.println(F("  SIM SPD <kmh> <m>     : Simulasikan kecepatan km/j & tambah jarak meter"));
    Serial.println(F("  SIM MUS <jdl>|<artis> : Simulasikan lagu yang diputar (mis: SIM MUS Separuh Aku|NOAH)"));
    Serial.println(F("  SIM NAV <arah|jrk|jl> : Simulasikan rute Maps (mis: SIM NAV L|150 m|Jl. Sudirman|12 mnt / OFF)"));
    Serial.println(F("  SIM FATIGUE / SIM OIL : Simulasikan pengingat istirahat 2 jam / ganti oli"));
    Serial.println(F("  SIM OFF               : Matikan simulasi sensor, kembali ke pembacaan fisik"));
    Serial.println(F("  BTN <1|2|3|HOLD>      : Simulasikan klik 1x, 2x (Play/Pause), 3x (Next), / tahan 5d"));
    Serial.println(F("  WEB <ON|OFF>          : Aktif/matikan portal Wi-Fi AP 'AvanzaMID-Config' (192.168.4.1)"));
    Serial.println(F("  NVS RESET <MAX|OIL>   : Reset rekor suhu maksimum atau odometer oli di NVS"));
    Serial.println(F("  BLE ALT <KODE>        : Uji kirim Notify TX 'ALT|<KODE>' (mis: BLE ALT OVERHEAT)"));
    Serial.println(F("  BLE CLEAR             : Hapus seluruh data pairing/bonding BLE di ESP32-C3"));
    Serial.println(F("  PAGE <0|1|2|3|4>      : Pilih halaman OLED (0=Mesin, 1=Kabin, 2=Jam/Spd, 3=Musik, 4=Nav)"));
    Serial.println(F("  MUTE                  : Bungkam alarm yang sedang berbunyi"));
    Serial.println(F("  BUZZER TEST           : Bunyikan self-test singkat buzzer LEDC 4 kHz"));
    Serial.println(F("  BOOT                  : Putar ulang animasi booting logo TOYOTA di OLED"));
    Serial.println(F("  STATUS                : Tampilkan laporan lengkap sistem, OLED, tombol, & memori"));
    Serial.println(F("  LOG <ON|OFF>          : Aktif/matikan log telemetri periodik 2 detik"));
    Serial.println(F("  HELP                  : Tampilkan daftar perintah ini\n"));
}

void SimSerialHandler::printSystemReport(
    const SystemState& state,
    const BLEManager& ble,
    const ConfigManager& config
) {
    const uint32_t sketchUsed = ESP.getSketchSize();
    const uint32_t sketchFree = ESP.getFreeSketchSpace();
    const uint32_t partTotal  = sketchUsed + sketchFree;
    const float    flashPct   = (partTotal > 0) ? (100.0f * sketchUsed / partTotal) : 0.0f;

    char bleAddr[24];
    ble.getAddressString(bleAddr, sizeof(bleAddr));

    Serial.println(F("--- Laporan Sistem & Memori ESP32-C3 ---"));
    Serial.printf("  Flash App    : %lu / %lu bytes (%.1f%% terpakai)\n",
                  static_cast<unsigned long>(sketchUsed),
                  static_cast<unsigned long>(partTotal),
                  flashPct);
    Serial.printf("  Free Heap    : %lu bytes (Min Free Heap: %lu bytes)\n",
                  static_cast<unsigned long>(ESP.getFreeHeap()),
                  static_cast<unsigned long>(ESP.getMinFreeHeap()));
    Serial.printf("  BLE '%s': Radio=%s | Conn=%s | Enc=%s | TxSub=%s | MTU=%u | Bonds=%d | MAC=%s\n",
                  Config::BLE_DEVICE_NAME,
                  state.bleInitialized ? "AKTIF" : "MATI",
                  state.bleConnected ? "YA" : "TIDAK",
                  state.bleEncrypted ? "YA" : "TIDAK",
                  state.bleTxSubscribed ? "AKTIF" : "OFF",
                  static_cast<unsigned>(state.blePeerMtu),
                  ble.getBondedCount(),
                  bleAddr);
    Serial.printf("  GATT Counter : RxValid=%lu | RxErr=%lu | TxAlert=%lu\n",
                  static_cast<unsigned long>(state.bleRxFrameCount),
                  static_cast<unsigned long>(state.bleRxErrorCount),
                  static_cast<unsigned long>(state.bleTxAlertCount));
    Serial.printf("  Konfig NVS   : OffNTC=%+.2fC | OffVolt=%+.2fV | Oli=%.2f/%.0fkm | Rise=%.1fC/m | PeakNVS=%.1fC (Tulis=%lu)\n",
                  state.ntcOffsetC,
                  state.voltmeterOffsetV,
                  state.oilDistanceMeters / 1000.0f,
                  state.oilIntervalKm,
                  state.rapidRiseThresholdCPerMin,
                  config.persistedMaxTempC(),
                  static_cast<unsigned long>(config.sessionWriteCount()));
    Serial.printf("  ADC NTC GPIO1: Raw=%u (%lu mV, %.3f V) | SimMode=%d\n",
                  state.ntcRawAdc,
                  static_cast<unsigned long>(state.ntcMilliVolts),
                  state.ntcVoltageV,
                  static_cast<int>(state.simMode));
    Serial.printf("  OLED & UI    : Page=%s | Contrast=%u (%s) | WebConfig=%s\n",
                  displayPageToString(state.currentPage),
                  static_cast<unsigned>(state.oledContrast),
                  state.oledDimmed ? "AUTO-DIM MALAM" : "TERANG SIANG",
                  state.webConfigActive ? "AKTIF" : "NONAKTIF");
    Serial.printf("  TTP223 GPIO10: State=%s | LastHold=%lu ms | MaxHold=%lu ms\n",
                  state.buttonPressed ? "HIGH (SENTUH)" : "LOW",
                  static_cast<unsigned long>(state.lastTouchDurationMs),
                  static_cast<unsigned long>(state.maxTouchDurationMs));

    if (state.timeSynced) {
        Serial.printf("  Jam & GPS    : %02u:%02u:%02u | Speed=%.1f km/h | Trip=%.2f km | Oli=%.2f km\n",
                      static_cast<unsigned>(state.clockHour),
                      static_cast<unsigned>(state.clockMinute),
                      static_cast<unsigned>(state.clockSecond),
                      state.speedKmh,
                      state.tripMeters / 1000.0f,
                      state.oilDistanceMeters / 1000.0f);
    } else {
        Serial.printf("  Jam & GPS    : --:-- (belum sinkron) | Speed=%.1f km/h | Trip=%.2f km\n",
                      state.speedKmh,
                      state.tripMeters / 1000.0f);
    }

    Serial.printf("  Musik        : Judul='%s' | Artis='%s'\n",
                  state.musicTitle,
                  state.musicArtist);

    if (state.engineTempValid) {
        Serial.printf("  Suhu Mesin   : %.2f C (Raw=%.2f C, R=%.0f Ohm) | Status=%s | Peak=%.1f C\n",
                      state.engineTempFilteredC,
                      state.engineTempRawC,
                      state.ntcResistanceOhm,
                      engineStatusToString(state.engineStatus),
                      state.maxEngineTempC);
        Serial.printf("  Laju Naik    : %.1f C/mnt | RapidRise=%s\n",
                      state.engineRiseRateCPerMin,
                      state.rapidTempRiseActive ? "AKTIF" : "TIDAK");
    } else {
        Serial.printf("  Suhu Mesin   : TIDAK VALID | Status=%s | Fault=%s\n",
                      engineStatusToString(state.engineStatus),
                      ntcFaultToString(state.ntcFault));
    }

    Serial.printf("  Alarm/Buzzer : Sounding=%s | HighestCond=%s | Muted=%s | LEDC4kHz=%s\n",
                  alarmIdToString(state.soundingAlarm),
                  alarmIdToString(state.highestAlarmCond),
                  state.alarmMuted ? "YA" : "TIDAK",
                  state.buzzerToneOn ? "ON" : "OFF");

    if (state.cabinValid) {
        Serial.printf("  Kabin DHT22  : T=%.1f C | RH=%.1f%% | DewPoint=%.1f C | HeatIndex=%.1f C%s\n",
                      state.cabinTempC,
                      state.cabinHumidityRh,
                      state.cabinDewPointC,
                      state.cabinHeatIndexC,
                      state.simCabinEnabled ? " [SIM]" : "");
    } else {
        Serial.println(F("  Kabin DHT22  : BELUM VALID / SENSOR TIDAK TERDETEKSI"));
    }
}

void SimSerialHandler::printPeriodicTelemetry(const SystemState& state) {
    if (state.engineTempValid) {
        Serial.printf("[TELEM %lus] T:%.1fC[%s] | ",
                      static_cast<unsigned long>(state.nowMs / 1000UL),
                      state.engineTempFilteredC,
                      engineStatusToString(state.engineStatus));
    } else {
        Serial.printf("[TELEM %lus] [%s:%s] | ",
                      static_cast<unsigned long>(state.nowMs / 1000UL),
                      engineStatusToString(state.engineStatus),
                      ntcFaultToString(state.ntcFault));
    }

    Serial.printf("PG:%s(C:%u) | ALM:%s%s | BLE:%s | ",
                  displayPageToString(state.currentPage),
                  static_cast<unsigned>(state.oledContrast),
                  alarmIdToString(state.soundingAlarm),
                  state.alarmMuted ? "[M]" : "",
                  state.bleConnected ? "OK" : "--");

    if (state.timeSynced) {
        Serial.printf("%02u:%02u:%02u %.0fkm/h | ",
                      static_cast<unsigned>(state.clockHour),
                      static_cast<unsigned>(state.clockMinute),
                      static_cast<unsigned>(state.clockSecond),
                      state.speedKmh);
    } else {
        Serial.print(F("--:-- | "));
    }

    Serial.printf("Heap:%luB\n", static_cast<unsigned long>(ESP.getFreeHeap()));
}

void SimSerialHandler::processCommand(
    char* line,
    SystemState& state,
    SensorManager& sensors,
    AlarmManager& alarm,
    BLEManager& ble,
    ConfigManager& config
) {
    char upper[kCmdBufSize];
    strncpy(upper, line, sizeof(upper) - 1);
    upper[sizeof(upper) - 1] = '\0';
    toUpperInPlace(upper);

    if (strcmp(upper, "HELP") == 0 || strcmp(upper, "?") == 0) {
        printHelp();
        return;
    }

    if (strcmp(upper, "STATUS") == 0) {
        printSystemReport(state, ble, config);
        return;
    }

    if (strcmp(upper, "WEB ON") == 0) {
        state.webConfigActive = true;
        Serial.println(F("[WEB] Mengaktifkan mode WebConfig Wi-Fi AP (BLE akan dimatikan)..."));
        return;
    }

    if (strcmp(upper, "WEB OFF") == 0) {
        state.webConfigActive = false;
        Serial.println(F("[WEB] Menonaktifkan mode WebConfig (BLE akan diaktifkan kembali)..."));
        return;
    }

    if (strcmp(upper, "NVS RESET MAX") == 0) {
        config.resetMaxEngineTemp(state);
        Serial.printf("[NVS] Rekor suhu maksimum direset ke %.1f C.\n", state.maxEngineTempC);
        return;
    }

    if (strcmp(upper, "NVS RESET OIL") == 0) {
        config.resetOilOdometer(state);
        state.simOilActive = false;
        alarm.update(state);
        Serial.println(F("[NVS] Odometer ganti oli direset ke 0.00 km."));
        return;
    }

    if (strcmp(upper, "BLE CLEAR") == 0) {
        const bool ok = ble.clearAllBonds();
        Serial.printf("[%s] Hapus semua data bonding BLE (tersisa=%d).\n",
                      ok ? "OK" : "ERR",
                      ble.getBondedCount());
        return;
    }

    if (strncmp(upper, "BLE ALT ", 8) == 0) {
        const char* token = upper + 8;
        BleAlertCode code{};
        if (!ProtocolParser::parseAlertToken(token, code)) {
            Serial.println(F("[ERR] Kode tidak dikenal. Pilihan: ENG_HOT, OVERHEAT, TEMP_RISE, SENSOR_ERR, FATIGUE, OIL, LOW_BATT"));
            return;
        }
        if (!state.bleConnected || !state.bleTxSubscribed) {
            Serial.println(F("[BLE-TX] Catatan: Belum ada client yang mengaktifkan Notify TX (3202) di nRF Connect."));
        }
        ble.triggerManualAlert(state, code);
        return;
    }

    if (strcmp(upper, "LOG ON") == 0) {
        state.serialPeriodicLog = true;
        Serial.println(F("[OK] Log telemetri periodik DIAKTIFKAN."));
        return;
    }

    if (strcmp(upper, "LOG OFF") == 0) {
        state.serialPeriodicLog = false;
        Serial.println(F("[OK] Log telemetri periodik DIMATIKAN."));
        return;
    }

    if (strcmp(upper, "MUTE") == 0) {
        const AlarmId prevSounding = state.soundingAlarm;
        if (alarm.muteIfSounding(state)) {
            Serial.printf("[ALARM] Alarm '%s' DIBUNGKAM (Muted). Akan berbunyi lagi jika status memburuk.\n",
                          alarmIdToString(prevSounding));
        } else {
            Serial.println(F("[ALARM] Tidak ada alarm yang sedang berbunyi untuk di-mute."));
        }
        return;
    }

    if (strcmp(upper, "BUZZER TEST") == 0) {
        alarm.triggerSelfTest(state);
        Serial.printf("[BUZZER] Self-test LEDC %lu Hz (%lu ms) dipicu -> Tone=%s\n",
                      static_cast<unsigned long>(Config::BUZZER_FREQ_HZ),
                      static_cast<unsigned long>(Config::BUZZER_BOOT_BEEP_MS),
                      state.buzzerToneOn ? "ON" : "OFF");
        return;
    }

    if (strcmp(upper, "BOOT") == 0) {
        state.replayBootAnim = true;
        alarm.triggerSelfTest(state);
        Serial.println(F("[OLED] Memutar ulang animasi booting logo TOYOTA (2.5 detik)..."));
        return;
    }

    if (strncmp(upper, "BTN ", 4) == 0) {
        const char* arg = upper + 4;
        if (strcmp(arg, "1") == 0) {
            ButtonHandler::dispatchEvent(ButtonEvent::SINGLE_CLICK, state, alarm);
        } else if (strcmp(arg, "2") == 0) {
            ButtonHandler::dispatchEvent(ButtonEvent::DOUBLE_CLICK, state, alarm);
        } else if (strcmp(arg, "3") == 0) {
            ButtonHandler::dispatchEvent(ButtonEvent::TRIPLE_CLICK, state, alarm);
        } else if (strcmp(arg, "HOLD") == 0) {
            ButtonHandler::dispatchEvent(ButtonEvent::LONG_HOLD_5S, state, alarm);
        } else {
            Serial.println(F("[ERR] Gunakan: BTN 1, BTN 2, BTN 3, atau BTN HOLD"));
        }
        return;
    }

    if (strncmp(upper, "PAGE ", 5) == 0) {
        char* endPtr = nullptr;
        const long pageNum = strtol(upper + 5, &endPtr, 10);
        if (endPtr == (upper + 5) || *endPtr != '\0' || pageNum < 0 || pageNum >= static_cast<long>(DisplayPage::COUNT)) {
            Serial.println(F("[ERR] Gunakan: PAGE 0 (Mesin), 1 (Kabin), 2 (Jam/Spd/Trip), 3 (Musik), atau 4 (Navigasi)"));
            return;
        }
        state.currentPage = static_cast<DisplayPage>(pageNum);
        Serial.printf("[OK] Halaman OLED -> %s\n", displayPageToString(state.currentPage));
        return;
    }

    if (strncmp(upper, "SIM TIME ", 9) == 0) {
        const char* arg = upper + 9;
        if (strcmp(arg, "OFF") == 0) {
            state.timeSynced  = false;
            state.clockHour   = 0;
            state.clockMinute = 0;
            state.clockSecond = 0;
            Serial.println(F("[SIM] Sinkronisasi jam direset -> OLED tampil '--:--' (Kontras Siang)"));
            return;
        }
        char protoLine[kCmdBufSize + 8];
        snprintf(protoLine, sizeof(protoLine), "TIME|%s", arg);
        ParsedBleCommand cmd;
        if (!ProtocolParser::parseIncomingLine(protoLine, cmd)) {
            Serial.println(F("[ERR] Format salah. Contoh: SIM TIME 18:30:00 atau SIM TIME OFF"));
            return;
        }
        ProtocolParser::applyCommandToState(cmd, state);
        const bool dimNow = UiCycleLogic::shouldDimOled(state);
        Serial.printf("[SIM] Jam diset ke %02u:%02u:%02u -> AutoDim=%s\n",
                      static_cast<unsigned>(state.clockHour),
                      static_cast<unsigned>(state.clockMinute),
                      static_cast<unsigned>(state.clockSecond),
                      dimNow ? "MALAM (REDUP)" : "SIANG (TERANG)");
        return;
    }

    if (strncmp(upper, "SIM SPD ", 8) == 0) {
        char* end1 = nullptr;
        const float kmh = strtof(upper + 8, &end1);
        if (end1 == (upper + 8)) {
            Serial.println(F("[ERR] Format salah. Contoh: SIM SPD 62.5 150"));
            return;
        }
        char* end2 = nullptr;
        const float deltaM = strtof(end1, &end2);
        if (end2 == end1 || *end2 != '\0') {
            Serial.println(F("[ERR] Format salah. Contoh: SIM SPD 62.5 150"));
            return;
        }
        char protoLine[48];
        snprintf(protoLine, sizeof(protoLine), "SPD|%.2f|%.2f", kmh, deltaM);
        ParsedBleCommand cmd;
        if (!ProtocolParser::parseIncomingLine(protoLine, cmd)) {
            Serial.println(F("[ERR] Nilai diluar batas (km/j 0..400, delta_m 0..50000)"));
            return;
        }
        ProtocolParser::applyCommandToState(cmd, state);
        alarm.update(state);
        Serial.printf("[SIM] Speed=%.1f km/h (+%.1f m) -> Trip=%.2f km, Oli=%.2f km\n",
                      state.speedKmh,
                      cmd.deltaMeters,
                      state.tripMeters / 1000.0f,
                      state.oilDistanceMeters / 1000.0f);
        return;
    }

    if (strncmp(upper, "SIM MUS ", 8) == 0) {
        // Gunakan 'line + 8' agar huruf besar/kecil asli judul & artis tetap terjaga
        char protoLine[Config::PROTO_MAX_LINE_LEN + 8];
        snprintf(protoLine, sizeof(protoLine), "MUS|%s", line + 8);
        ParsedBleCommand cmd;
        if (!ProtocolParser::parseIncomingLine(protoLine, cmd)) {
            Serial.println(F("[ERR] Format salah. Contoh: SIM MUS Separuh Aku|NOAH (pakai tanda '|')"));
            return;
        }
        ProtocolParser::applyCommandToState(cmd, state);
        Serial.printf("[SIM] Musik -> Judul='%s' | Artis='%s'\n",
                      state.musicTitle,
                      state.musicArtist);
        return;
    }

    if (strncmp(upper, "SIM NAV ", 8) == 0) {
        char protoLine[Config::PROTO_MAX_LINE_LEN + 8];
        snprintf(protoLine, sizeof(protoLine), "NAV|%s", line + 8);
        ParsedBleCommand cmd;
        if (!ProtocolParser::parseIncomingLine(protoLine, cmd)) {
            Serial.println(F("[ERR] Format salah. Contoh: SIM NAV L|150 m|Jl. Sudirman|12 mnt  atau  SIM NAV OFF"));
            return;
        }
        ProtocolParser::applyCommandToState(cmd, state);
        if (state.navActive) {
            Serial.printf("[SIM] Navigasi AKTIF -> Arah=%s | Jarak='%s' | Jalan='%s' | ETA='%s' | Page=%s\n",
                          navDirectionToToken(state.navDirection),
                          state.navDistance,
                          state.navStreet,
                          state.navEta,
                          displayPageToString(state.currentPage));
        } else {
            Serial.printf("[SIM] Navigasi OFF -> Kembali ke Page=%s\n",
                          displayPageToString(state.currentPage));
        }
        return;
    }

    if (strcmp(upper, "SIM FATIGUE") == 0) {
        state.simFatigueTrigger = true;
        alarm.update(state);
        Serial.printf("[SIM] Pengingat istirahat 2 jam dipicu -> Sounding: %s\n",
                      alarmIdToString(state.soundingAlarm));
        return;
    }

    if (strcmp(upper, "SIM OIL") == 0) {
        state.simOilActive = true;
        alarm.update(state);
        Serial.printf("[SIM] Pengingat ganti oli diaktifkan -> Sounding: %s\n",
                      alarmIdToString(state.soundingAlarm));
        return;
    }

    if (strcmp(upper, "SIM OFF") == 0) {
        state.simMode            = SimEngineMode::OFF;
        state.simCabinEnabled    = false;
        state.simOilActive       = false;
        state.simFatigueTrigger  = false;
        state.fatigueAlertActive = false;
        state.webConfigActive    = false;
        sensors.onSimulationChanged(state, true);
        alarm.onSimulationReset(state);
        Serial.println(F("[OK] Mode simulasi sensor MATI. Membaca sensor fisik ADC & DHT22."));
        printSystemReport(state, ble, config);
        return;
    }

    if (strcmp(upper, "SIM OPEN") == 0) {
        const bool modeChanged = (state.simMode != SimEngineMode::FAKE_OPEN);
        state.simMode = SimEngineMode::FAKE_OPEN;
        sensors.onSimulationChanged(state, modeChanged);
        alarm.update(state);
        Serial.printf("[SIM] Probe NTC PUTUS (OPEN) -> Status: %s | Alarm: %s\n",
                      engineStatusToString(state.engineStatus),
                      alarmIdToString(state.soundingAlarm));
        return;
    }

    if (strcmp(upper, "SIM SHORT") == 0) {
        const bool modeChanged = (state.simMode != SimEngineMode::FAKE_SHORT);
        state.simMode = SimEngineMode::FAKE_SHORT;
        sensors.onSimulationChanged(state, modeChanged);
        alarm.update(state);
        Serial.printf("[SIM] Probe NTC SHORT ke GND -> Status: %s | Alarm: %s\n",
                      engineStatusToString(state.engineStatus),
                      alarmIdToString(state.soundingAlarm));
        return;
    }

    if (strncmp(upper, "SIM TEMP ", 9) == 0) {
        char* endPtr = nullptr;
        const float tempVal = strtof(upper + 9, &endPtr);
        if (endPtr == (upper + 9) || (*endPtr != '\0') || tempVal < -40.0f || tempVal > 200.0f) {
            Serial.println(F("[ERR] Format salah. Contoh: SIM TEMP 99.5 (rentang -40..200)"));
            return;
        }
        const bool wasOff = (state.simMode == SimEngineMode::OFF);
        state.simMode        = SimEngineMode::FAKE_TEMP;
        state.simEngineTempC = tempVal;
        sensors.onSimulationChanged(state, wasOff);
        alarm.update(state);
        Serial.printf("[SIM] Suhu = %.1f C -> Status: %s | Alarm: %s%s | RapidRise: %s (%.1f C/mnt)\n",
                      state.engineTempFilteredC,
                      engineStatusToString(state.engineStatus),
                      alarmIdToString(state.soundingAlarm),
                      state.alarmMuted ? " [MUTED]" : "",
                      state.rapidTempRiseActive ? "YA" : "TIDAK",
                      state.engineRiseRateCPerMin);
        return;
    }

    if (strncmp(upper, "SIM MV ", 7) == 0) {
        char* endPtr = nullptr;
        const long mvVal = strtol(upper + 7, &endPtr, 10);
        if (endPtr == (upper + 7) || (*endPtr != '\0') || mvVal < 0 || mvVal > 3300) {
            Serial.println(F("[ERR] Format salah. Contoh: SIM MV 1080 (rentang 0..3300 mV)"));
            return;
        }
        const bool modeChanged = (state.simMode != SimEngineMode::FAKE_MILLIVOLTS);
        state.simMode       = SimEngineMode::FAKE_MILLIVOLTS;
        state.simMilliVolts = static_cast<uint32_t>(mvVal);
        sensors.onSimulationChanged(state, modeChanged);
        alarm.update(state);
        if (state.engineTempValid) {
            Serial.printf("[SIM] NTC = %ld mV -> R=%.0f Ohm, T=%.2f C (EMA=%.2f C), Status=%s, Alarm=%s\n",
                          mvVal,
                          state.ntcResistanceOhm,
                          state.engineTempRawC,
                          state.engineTempFilteredC,
                          engineStatusToString(state.engineStatus),
                          alarmIdToString(state.soundingAlarm));
        } else {
            Serial.printf("[SIM] NTC = %ld mV -> Status=%s (%s), Alarm=%s\n",
                          mvVal,
                          engineStatusToString(state.engineStatus),
                          ntcFaultToString(state.ntcFault),
                          alarmIdToString(state.soundingAlarm));
        }
        return;
    }

    if (strncmp(upper, "SIM CABIN ", 10) == 0) {
        char* end1 = nullptr;
        const float tVal = strtof(upper + 10, &end1);
        if (end1 == (upper + 10)) {
            Serial.println(F("[ERR] Format salah. Contoh: SIM CABIN 27.5 65"));
            return;
        }
        char* end2 = nullptr;
        const float rhVal = strtof(end1, &end2);
        if (end2 == end1 || (*end2 != '\0') || tVal < -20.0f || tVal > 80.0f || rhVal < 0.0f || rhVal > 100.0f) {
            Serial.println(F("[ERR] Format salah. Contoh: SIM CABIN 27.5 65 (RH 0..100)"));
            return;
        }
        state.simCabinEnabled = true;
        state.simCabinTempC   = tVal;
        state.simCabinRh      = rhVal;
        sensors.onSimulationChanged(state, false);
        Serial.printf("[SIM] Kabin = %.1f C, RH = %.1f%% -> DewPoint = %.1f C, HeatIndex = %.1f C\n",
                      state.cabinTempC,
                      state.cabinHumidityRh,
                      state.cabinDewPointC,
                      state.cabinHeatIndexC);
        return;
    }

    Serial.printf("[ERR] Perintah tidak dikenal: '%s'. Ketik HELP untuk daftar perintah.\n", line);
}
