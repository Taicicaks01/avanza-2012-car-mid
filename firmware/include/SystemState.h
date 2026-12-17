#pragma once

#include <stdint.h>
#include "Config.h"

enum class EngineTempStatus : uint8_t {
    COLD = 0,
    WARMUP,
    NORMAL,
    WARNING,
    OVERHEAT,
    SENSOR_ERR
};

enum class NtcFaultType : uint8_t {
    NONE = 0,
    PROBE_OPEN,
    PROBE_SHORT
};

enum class DisplayPage : uint8_t {
    ENGINE_TEMP = 0,
    CABIN = 1,
    CLOCK_SPEED_TRIP = 2,
    MUSIC = 3,
    NAVIGATION = 4,
    COUNT = 5
};

enum class NavDirection : uint8_t {
    OFF = 0,
    STRAIGHT,     // STR
    LEFT,         // L
    RIGHT,        // R
    SLIGHT_LEFT,  // SL
    SLIGHT_RIGHT, // SR
    SHARP_LEFT,   // HL
    SHARP_RIGHT,  // HR
    UTURN,        // UT
    ROUNDABOUT,   // RND
    MERGE,        // MRG
    ARRIVE        // END
};

enum class SimEngineMode : uint8_t {
    OFF = 0,
    FAKE_TEMP,
    FAKE_MILLIVOLTS,
    FAKE_OPEN,
    FAKE_SHORT
};

// Urutan nilai enum sekaligus mencerminkan prioritas alarm (rendah -> tinggi)
enum class AlarmId : uint8_t {
    NONE = 0,
    OIL = 1,
    FATIGUE = 2,
    LOW_BATT = 3,
    SENSOR_ERR = 4,
    TEMP_RISE = 5,
    WARNING = 6,
    OVERHEAT = 7
};

enum class HidMediaAction : uint8_t {
    NONE = 0,
    PLAY_PAUSE,
    NEXT_TRACK
};

inline const char* displayPageToString(DisplayPage page) {
    switch (page) {
        case DisplayPage::ENGINE_TEMP:      return "0:MESIN";
        case DisplayPage::CABIN:            return "1:KABIN";
        case DisplayPage::CLOCK_SPEED_TRIP: return "2:JAM/SPD/TRIP";
        case DisplayPage::MUSIC:            return "3:MUSIK";
        case DisplayPage::NAVIGATION:       return "4:NAVIGASI";
        default:                            return "0:MESIN";
    }
}

inline const char* navDirectionToToken(NavDirection dir) {
    switch (dir) {
        case NavDirection::STRAIGHT:     return "STR";
        case NavDirection::LEFT:         return "L";
        case NavDirection::RIGHT:        return "R";
        case NavDirection::SLIGHT_LEFT:  return "SL";
        case NavDirection::SLIGHT_RIGHT: return "SR";
        case NavDirection::SHARP_LEFT:   return "HL";
        case NavDirection::SHARP_RIGHT:  return "HR";
        case NavDirection::UTURN:        return "UT";
        case NavDirection::ROUNDABOUT:   return "RND";
        case NavDirection::MERGE:        return "MRG";
        case NavDirection::ARRIVE:       return "END";
        case NavDirection::OFF:
        default:                         return "OFF";
    }
}

inline const char* alarmIdToString(AlarmId id) {
    switch (id) {
        case AlarmId::NONE:       return "NONE";
        case AlarmId::OIL:        return "OIL";
        case AlarmId::FATIGUE:    return "FATIGUE";
        case AlarmId::LOW_BATT:   return "LOW_BATT";
        case AlarmId::SENSOR_ERR: return "SENSOR_ERR";
        case AlarmId::TEMP_RISE:  return "TEMP_RISE";
        case AlarmId::WARNING:    return "WARNING";
        case AlarmId::OVERHEAT:   return "OVERHEAT";
        default:                  return "NONE";
    }
}

inline const char* engineStatusToString(EngineTempStatus status) {
    switch (status) {
        case EngineTempStatus::COLD:       return "COLD";
        case EngineTempStatus::WARMUP:     return "WARMUP";
        case EngineTempStatus::NORMAL:     return "NORMAL";
        case EngineTempStatus::WARNING:    return "WARNING";
        case EngineTempStatus::OVERHEAT:   return "OVERHEAT";
        case EngineTempStatus::SENSOR_ERR: return "SENSOR ERR";
        default:                           return "SENSOR ERR";
    }
}

inline const char* ntcFaultToString(NtcFaultType fault) {
    switch (fault) {
        case NtcFaultType::NONE:        return "OK";
        case NtcFaultType::PROBE_OPEN:  return "OPEN";
        case NtcFaultType::PROBE_SHORT: return "SHORT";
        default:                        return "ERR";
    }
}

// ============================================================================
// SystemState — State Terpusat Seluruh Modul Firmware
// Catatan Thread-Safety: Hanya boleh diakses/diubah dari task loop utama.
// Task lain (mis. callback NimBLE pada Tahap 4/6) WAJIB mengirim pesan lewat
// FreeRTOS queue untuk diproses di loop utama.
// ============================================================================
struct SystemState {
    uint32_t nowMs = 0;

    // --- Sensor Suhu Mesin (NTC) ---
    uint16_t         ntcRawAdc            = 0;
    uint32_t         ntcMilliVolts        = 0;
    float            ntcVoltageV          = 0.0f;
    float            ntcResistanceOhm     = 0.0f;
    float            engineTempRawC       = 0.0f;
    float            engineTempFilteredC  = 0.0f;
    float            maxEngineTempC       = -100.0f;
    bool             engineTempValid      = false;
    EngineTempStatus engineStatus         = EngineTempStatus::SENSOR_ERR;
    NtcFaultType     ntcFault             = NtcFaultType::NONE;
    float            engineRiseRateCPerMin = 0.0f;
    bool             rapidTempRiseActive  = false;

    // --- Mode Simulasi (Serial CLI) ---
    SimEngineMode    simMode              = SimEngineMode::OFF;
    float            simEngineTempC       = 85.0f;
    uint32_t         simMilliVolts        = 1080;
    bool             simCabinEnabled      = false;
    float            simCabinTempC        = 26.0f;
    float            simCabinRh           = 60.0f;
    bool             simFatigueTrigger    = false;
    bool             simOilActive         = false;

    // --- Sensor Kabin (DHT22) ---
    bool             cabinValid           = false;
    float            cabinTempC           = 0.0f;
    float            cabinHumidityRh      = 0.0f;
    float            cabinDewPointC       = 0.0f;
    float            cabinHeatIndexC      = 0.0f; // Dihitung tanpa halaman sendiri

    // --- Voltmeter Aki (Opsional, di balik FEATURE_BATTERY_VOLTMETER) ---
    bool             voltmeterEnabled     = (FEATURE_BATTERY_VOLTMETER != 0);
    float            batteryVoltageV      = 0.0f;
    bool             lowBatteryActive     = false;

    // --- Jam, Kecepatan GPS, Trip, & Odometer Oli (Disiapkan untuk Tahap 3-8) ---
    bool             timeSynced           = false;
    uint8_t          clockHour            = 0;
    uint8_t          clockMinute          = 0;
    uint8_t          clockSecond          = 0;
    uint32_t         clockLastSyncTickMs  = 0;
    float            speedKmh             = 0.0f;
    float            tripMeters           = 0.0f;
    float            oilDistanceMeters    = 0.0f;

    // --- Info Musik (BLE) ---
    char             musicTitle[Config::PROTO_MAX_TITLE_LEN + 1]   = "";
    char             musicArtist[Config::PROTO_MAX_ARTIST_LEN + 1] = "";
    uint32_t         musicUpdatedMs       = 0;

    // --- Navigasi Turn-by-Turn Google Maps (BLE Fase 2) ---
    bool             navActive            = false;
    NavDirection     navDirection         = NavDirection::OFF;
    char             navDistance[Config::PROTO_MAX_NAV_DIST_LEN + 1]   = "";
    char             navStreet[Config::PROTO_MAX_NAV_STREET_LEN + 1]   = "";
    char             navEta[Config::PROTO_MAX_NAV_ETA_LEN + 1]         = "";
    uint32_t         navUpdatedMs         = 0;
    DisplayPage      pageBeforeNav        = DisplayPage::ENGINE_TEMP;

    // --- Diagnostik Tombol TTP223 & Antrean Media Key BLE HID (Tahap 3-4) ---
    bool             buttonPressed        = false;
    uint32_t         lastTouchDurationMs  = 0;
    uint32_t         maxTouchDurationMs   = 0;
    HidMediaAction   pendingHidAction     = HidMediaAction::NONE;

    // --- Parameter Konfigurasi & Kalibrasi (NVS / WebConfig pada Tahap 5) ---
    float            ntcOffsetC                   = 0.0f;
    float            voltmeterOffsetV             = 0.0f;
    float            rapidRiseThresholdCPerMin    = Config::TEMP_RISE_DEFAULT_RATE_C_PER_MIN;
    float            oilIntervalKm                = Config::DEFAULT_OIL_INTERVAL_KM;

    // --- Status UI, Alarm, & Konektivitas ---
    DisplayPage      currentPage          = DisplayPage::ENGINE_TEMP;
    bool             replayBootAnim       = false;
    bool             oledDimmed           = false;
    uint8_t          oledContrast         = Config::OLED_CONTRAST_DAY;
    bool             bleInitialized       = false;
    bool             bleConnected         = false;
    bool             bleEncrypted         = false;
    bool             bleTxSubscribed      = false;
    uint16_t         blePeerMtu           = 23;
    uint8_t          bleConnectedCount    = 0;
    uint32_t         bleRxFrameCount      = 0;
    uint32_t         bleRxErrorCount      = 0;
    uint32_t         bleTxAlertCount      = 0;
    bool             webConfigActive      = false;
    bool             webConfigRequested   = false;
    AlarmId          highestAlarmCond     = AlarmId::NONE; // Kondisi tertinggi yang sedang terjadi (meski di-mute)
    AlarmId          soundingAlarm        = AlarmId::NONE; // Alarm aktif yang sedang berbunyi & mengambil alih OLED
    bool             alarmMuted           = false;         // True bila ada kondisi aktif namun sedang dibungkam
    bool             buzzerToneOn         = false;         // Status fase ON sinyal LEDC ~4 kHz saat ini
    bool             fatigueAlertActive   = false;         // Aktif tiap 2 jam berkendara sampai di-mute
    uint8_t          pendingBleAlertMask  = 0;             // Bitmask BleAlertCode siap dikirim pada Tahap 6
    bool             serialPeriodicLog    = true;
};
