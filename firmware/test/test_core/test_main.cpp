// ============================================================================
// Unit Test Inti Car MID Avanza 2012 (Unity pada ESP32-C3)
//   Verifikasi build : pio test -e test --without-uploading --without-testing
//   Jalankan di alat : pio test -e test --upload-port COMx --test-port COMx
// ============================================================================
#include <Arduino.h>
#include <unity.h>
#include <math.h>
#include <string.h>

#include "Config.h"
#include "SystemState.h"
#include "NtcMath.h"
#include "EngineTempLogic.h"
#include "ProtocolParser.h"
#include "AlarmLogic.h"
#include "ButtonLogic.h"
#include "BleHidTypes.h"
#include "NvsLogic.h"

// Sertakan langsung unit implementasi murni yang diuji
#include "../../src/NtcMath.cpp"
#include "../../src/EngineTempLogic.cpp"
#include "../../src/ProtocolParser.cpp"
#include "../../src/AlarmLogic.cpp"
#include "../../src/ButtonLogic.cpp"
#include "../../src/NvsLogic.cpp"

void setUp() {}
void tearDown() {}

// ============================================================================
// 1. Unit Test Konversi NTC & Deteksi Probe Putus/Short
// ============================================================================
static float expectedVoltageForTempC(float tempC) {
    const float tK = tempC + 273.15f;
    const float t0K = Config::NTC_NOMINAL_TEMP_C + 273.15f;
    const float rNtc = Config::NTC_NOMINAL_RESISTANCE_OHM *
                       expf(Config::NTC_BETA_K * ((1.0f / tK) - (1.0f / t0K)));
    return Config::NTC_SUPPLY_V * (rNtc / (Config::NTC_SERIES_RESISTOR_OHM + rNtc));
}

void test_ntc_nominal_25c() {
    // Pada 25°C, R_ntc = 10000 Ohm (menggunakan Config::NTC_SERIES_RESISTOR_OHM = 2000 Ohm -> V = 2.75 V)
    const float v25 = expectedVoltageForTempC(25.0f);
    const NtcConversionResult res = NtcMath::convertNtcVoltage(v25);

    TEST_ASSERT_TRUE(res.valid);
    TEST_ASSERT_EQUAL(NtcFaultType::NONE, res.fault);
    TEST_ASSERT_FLOAT_WITHIN(5.0f, 10000.0f, res.resistanceOhm);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 25.0f, res.tempC);
}

void test_ntc_operating_and_overheat_temps() {
    const float testTemps[] = {45.0f, 60.0f, 85.0f, 98.0f, 105.0f, 115.0f};
    for (size_t i = 0; i < sizeof(testTemps) / sizeof(testTemps[0]); ++i) {
        const float v = expectedVoltageForTempC(testTemps[i]);
        const NtcConversionResult res = NtcMath::convertNtcVoltage(v);
        TEST_ASSERT_TRUE(res.valid);
        TEST_ASSERT_EQUAL(NtcFaultType::NONE, res.fault);
        TEST_ASSERT_FLOAT_WITHIN(0.05f, testTemps[i], res.tempC);
    }
}

void test_ntc_probe_open_and_short_detection() {
    // Probe putus: V > Config::NTC_PROBE_OPEN_VOLTAGE_V (2.90V hasil verifikasi ADC1 ESP32-C3)
    const NtcConversionResult openEdge = NtcMath::convertNtcVoltage(2.91f);
    TEST_ASSERT_FALSE(openEdge.valid);
    TEST_ASSERT_EQUAL(NtcFaultType::PROBE_OPEN, openEdge.fault);

    // Suhu pagi dingin 20°C (V ~ 2.844V pada R_seri 2k) harus tetap VALID (bukan OPEN)
    const float v20 = expectedVoltageForTempC(20.0f);
    const NtcConversionResult cold20 = NtcMath::convertNtcVoltage(v20);
    TEST_ASSERT_TRUE(cold20.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 20.0f, cold20.tempC);

    const NtcConversionResult openRail = NtcMath::convertNtcVoltage(3.30f);
    TEST_ASSERT_FALSE(openRail.valid);
    TEST_ASSERT_EQUAL(NtcFaultType::PROBE_OPEN, openRail.fault);

    // Probe short ke GND: V < 0.10V
    const NtcConversionResult shortEdge = NtcMath::convertNtcVoltage(0.09f);
    TEST_ASSERT_FALSE(shortEdge.valid);
    TEST_ASSERT_EQUAL(NtcFaultType::PROBE_SHORT, shortEdge.fault);

    const NtcConversionResult shortZero = NtcMath::convertNtcVoltage(0.0f);
    TEST_ASSERT_FALSE(shortZero.valid);
    TEST_ASSERT_EQUAL(NtcFaultType::PROBE_SHORT, shortZero.fault);

    // Input NaN harus ditolak aman
    const NtcConversionResult nanRes = NtcMath::convertNtcVoltage(NAN);
    TEST_ASSERT_FALSE(nanRes.valid);
}

void test_ema_filter_and_cabin_formulas() {
    EmaFilter ema;
    TEST_ASSERT_FALSE(ema.isInitialized());
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 80.0f, ema.update(80.0f, 0.2f));
    TEST_ASSERT_TRUE(ema.isInitialized());
    // 0.2 * 90 + 0.8 * 80 = 82.0
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 82.0f, ema.update(90.0f, 0.2f));

    // Saat RH = 100%, titik embun sama dengan suhu udara
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 28.0f, NtcMath::computeDewPointC(28.0f, 100.0f));
    // Saat RH < 100%, titik embun harus lebih rendah dari suhu udara
    TEST_ASSERT_TRUE(NtcMath::computeDewPointC(28.0f, 60.0f) < 28.0f);
    // Saat panas & lembap (33°C, 75%), Heat Index lebih tinggi dari suhu aktual
    TEST_ASSERT_TRUE(NtcMath::computeHeatIndexC(33.0f, 75.0f) > 33.0f);
}

// ============================================================================
// 2. Unit Test Logika Status Suhu & Histeresis 2°C
// ============================================================================
void test_temp_status_upward_thresholds() {
    EngineTempClassifier clf;

    TEST_ASSERT_EQUAL(EngineTempStatus::COLD,     clf.update(true, 30.0f));
    TEST_ASSERT_EQUAL(EngineTempStatus::COLD,     clf.update(true, 59.9f));
    TEST_ASSERT_EQUAL(EngineTempStatus::WARMUP,   clf.update(true, 60.0f));
    TEST_ASSERT_EQUAL(EngineTempStatus::WARMUP,   clf.update(true, 74.9f));
    TEST_ASSERT_EQUAL(EngineTempStatus::NORMAL,   clf.update(true, 75.0f));
    TEST_ASSERT_EQUAL(EngineTempStatus::NORMAL,   clf.update(true, 97.9f));
    TEST_ASSERT_EQUAL(EngineTempStatus::WARNING,  clf.update(true, 98.0f));
    TEST_ASSERT_EQUAL(EngineTempStatus::WARNING,  clf.update(true, 104.9f));
    TEST_ASSERT_EQUAL(EngineTempStatus::OVERHEAT, clf.update(true, 105.0f));
}

void test_temp_status_downward_2c_hysteresis() {
    EngineTempClassifier clf;

    // Mulai dari OVERHEAT (106°C)
    TEST_ASSERT_EQUAL(EngineTempStatus::OVERHEAT, clf.update(true, 106.0f));
    // Turun ke 103.0°C (ambang 105 - 2 = 103): masih bertahan OVERHEAT
    TEST_ASSERT_EQUAL(EngineTempStatus::OVERHEAT, clf.update(true, 103.0f));
    // Turun ke 102.9°C (< 103): baru turun ke WARNING
    TEST_ASSERT_EQUAL(EngineTempStatus::WARNING,  clf.update(true, 102.9f));

    // Di WARNING, turun ke 96.0°C (98 - 2 = 96): masih bertahan WARNING
    TEST_ASSERT_EQUAL(EngineTempStatus::WARNING,  clf.update(true, 96.0f));
    // Turun ke 95.9°C (< 96): baru turun ke NORMAL
    TEST_ASSERT_EQUAL(EngineTempStatus::NORMAL,   clf.update(true, 95.9f));

    // Di NORMAL, turun ke 73.0°C (75 - 2 = 73): masih bertahan NORMAL
    TEST_ASSERT_EQUAL(EngineTempStatus::NORMAL,   clf.update(true, 73.0f));
    // Turun ke 72.9°C (< 73): baru turun ke WARMUP
    TEST_ASSERT_EQUAL(EngineTempStatus::WARMUP,   clf.update(true, 72.9f));

    // Di WARMUP, turun ke 58.0°C (60 - 2 = 58): masih bertahan WARMUP
    TEST_ASSERT_EQUAL(EngineTempStatus::WARMUP,   clf.update(true, 58.0f));
    // Turun ke 57.9°C (< 58): baru turun ke COLD
    TEST_ASSERT_EQUAL(EngineTempStatus::COLD,     clf.update(true, 57.9f));
}

void test_sensor_error_never_reads_cold_and_recovers_cleanly() {
    EngineTempClassifier clf;

    TEST_ASSERT_EQUAL(EngineTempStatus::OVERHEAT, clf.update(true, 107.0f));

    // Saat sensor error, TIDAK BOLEH terbaca COLD
    const EngineTempStatus errStatus = clf.update(false, 0.0f);
    TEST_ASSERT_EQUAL(EngineTempStatus::SENSOR_ERR, errStatus);
    TEST_ASSERT_NOT_EQUAL(EngineTempStatus::COLD, errStatus);
    TEST_ASSERT_EQUAL_STRING("SENSOR ERR", engineStatusToString(errStatus));

    // Saat pulih di 97.0°C, langsung diklasifikasikan segar sebagai NORMAL (bukan tertahan OVERHEAT)
    TEST_ASSERT_EQUAL(EngineTempStatus::NORMAL, clf.update(true, 97.0f));
}

void test_rapid_temp_rise_detector() {
    RapidRiseDetector det;
    float rate = 0.0f;

    // Kenaikan cepat tetapi masih <= 90°C: tidak boleh memicu TEMP_RISE
    TEST_ASSERT_FALSE(det.update(0,     true, 80.0f, 90.0f, 8.0f, &rate));
    TEST_ASSERT_FALSE(det.update(20000, true, 88.0f, 90.0f, 8.0f, &rate));

    // Sekarang melewati 90°C dengan laju cepat (dari 80°C ke 92°C dalam 30 detik = 24°C/mnt > 8°C/mnt)
    TEST_ASSERT_TRUE(det.update(30000, true, 92.0f, 90.0f, 8.0f, &rate));
    TEST_ASSERT_TRUE(rate > 8.0f);

    // Kenaikan lambat di atas 90°C (91°C ke 93.5°C dalam 60 detik = 2.5°C/mnt <= 8°C/mnt)
    det.reset();
    TEST_ASSERT_FALSE(det.update(0,     true, 91.0f, 90.0f, 8.0f, &rate));
    TEST_ASSERT_FALSE(det.update(60000, true, 93.5f, 90.0f, 8.0f, &rate));
}

// ============================================================================
// 3. Unit Test Parser Protokol BLE & Reassembly Pesan Terpotong
// ============================================================================
void test_protocol_parse_time() {
    ParsedBleCommand cmd;
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("TIME|17:45:09", cmd));
    TEST_ASSERT_EQUAL(BleRxCommandType::TIME, cmd.type);
    TEST_ASSERT_EQUAL_UINT8(17, cmd.hour);
    TEST_ASSERT_EQUAL_UINT8(45, cmd.minute);
    TEST_ASSERT_EQUAL_UINT8(9,  cmd.second);

    // Format jam tidak valid
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("TIME|24:00:00", cmd));
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("TIME|12:60:00", cmd));
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("TIME|7:05:00", cmd));
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("TIME|07:05:00|EXTRA", cmd));
}

void test_protocol_parse_spd() {
    ParsedBleCommand cmd;
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("SPD|62.5|17.25", cmd));
    TEST_ASSERT_EQUAL(BleRxCommandType::SPD, cmd.type);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 62.5f,  cmd.speedKmh);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 17.25f, cmd.deltaMeters);

    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("SPD|0|0", cmd));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, cmd.speedKmh);

    // Nilai negatif atau format rusak harus ditolak
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("SPD|-5|10", cmd));
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("SPD|50|-1", cmd));
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("SPD|50", cmd));
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("SPD|50|10|2", cmd));
}

void test_protocol_parse_mus_and_truncation() {
    ParsedBleCommand cmd;
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("MUS|Separuh Aku|NOAH", cmd));
    TEST_ASSERT_EQUAL(BleRxCommandType::MUS, cmd.type);
    TEST_ASSERT_EQUAL_STRING("Separuh Aku", cmd.title);
    TEST_ASSERT_EQUAL_STRING("NOAH", cmd.artist);

    // Lagu kosong tetap valid (saat media berhenti)
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("MUS||", cmd));
    TEST_ASSERT_EQUAL_STRING("", cmd.title);
    TEST_ASSERT_EQUAL_STRING("", cmd.artist);

    // Judul & artis melebihi batas harus dipotong aman tanpa overflow
    const char* longLine =
        "MUS|Judul Lagu Sangat Panjang Melebihi Empat Puluh Delapan Karakter Disini|"
        "Nama Artis Juga Sangat Panjang Melebihi Tiga Puluh Enam Karakter";
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine(longLine, cmd));
    TEST_ASSERT_EQUAL_UINT32(Config::PROTO_MAX_TITLE_LEN,  strlen(cmd.title));
    TEST_ASSERT_EQUAL_UINT32(Config::PROTO_MAX_ARTIST_LEN, strlen(cmd.artist));
}

void test_protocol_fragmented_stream_and_overflow_recovery() {
    ProtocolLineBuffer lineBuf;
    const char* line = nullptr;
    ParsedBleCommand cmd;

    // 1. Pesan terpotong menjadi 3 paket BLE MTU kecil + akhiran \r\n
    const char* chunk1 = "SPD|58";
    const char* chunk2 = ".4|14";
    const char* chunk3 = ".2\r\n";

    for (size_t i = 0; chunk1[i] != '\0'; ++i) {
        TEST_ASSERT_FALSE(lineBuf.feedByte(chunk1[i], &line));
    }
    for (size_t i = 0; chunk2[i] != '\0'; ++i) {
        TEST_ASSERT_FALSE(lineBuf.feedByte(chunk2[i], &line));
    }
    bool gotLine = false;
    for (size_t i = 0; chunk3[i] != '\0'; ++i) {
        if (lineBuf.feedByte(chunk3[i], &line)) {
            gotLine = true;
        }
    }
    TEST_ASSERT_TRUE(gotLine);
    TEST_ASSERT_NOT_NULL(line);
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine(line, cmd));
    TEST_ASSERT_EQUAL(BleRxCommandType::SPD, cmd.type);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 58.4f, cmd.speedKmh);

    // 2. Baris terlalu panjang (> 128 byte tanpa '\n') harus dibuang,
    //    dan baris valid berikutnya tetap terbaca utuh
    for (size_t i = 0; i < 160; ++i) {
        TEST_ASSERT_FALSE(lineBuf.feedByte('X', &line));
    }
    TEST_ASSERT_FALSE(lineBuf.feedByte('\n', &line));
    TEST_ASSERT_TRUE(lineBuf.hadOverflowOnLastLine());

    const char* nextValid = "TIME|08:15:30\n";
    gotLine = false;
    for (size_t i = 0; nextValid[i] != '\0'; ++i) {
        if (lineBuf.feedByte(nextValid[i], &line)) {
            gotLine = true;
        }
    }
    TEST_ASSERT_TRUE(gotLine);
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine(line, cmd));
    TEST_ASSERT_EQUAL(BleRxCommandType::TIME, cmd.type);
    TEST_ASSERT_EQUAL_UINT8(8, cmd.hour);
}

void test_protocol_outgoing_alert_format() {
    char buf[32];
    TEST_ASSERT_TRUE(ProtocolParser::formatAlertFrame(BleAlertCode::ENG_HOT, buf, sizeof(buf)) > 0);
    TEST_ASSERT_EQUAL_STRING("ALT|ENG_HOT\n", buf);

    ProtocolParser::formatAlertFrame(BleAlertCode::OVERHEAT, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("ALT|OVERHEAT\n", buf);

    ProtocolParser::formatAlertFrame(BleAlertCode::TEMP_RISE, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("ALT|TEMP_RISE\n", buf);

    ProtocolParser::formatAlertFrame(BleAlertCode::SENSOR_ERR, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("ALT|SENSOR_ERR\n", buf);

    ProtocolParser::formatAlertFrame(BleAlertCode::FATIGUE, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("ALT|FATIGUE\n", buf);

    ProtocolParser::formatAlertFrame(BleAlertCode::OIL, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("ALT|OIL\n", buf);

    ProtocolParser::formatAlertFrame(BleAlertCode::LOW_BATT, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("ALT|LOW_BATT\n", buf);
}

// ============================================================================
// 4. Unit Test Tahap 2: Alarm, Pola Buzzer, Mute, & Eskalasi Status
// ============================================================================
void test_alarm_boot_selftest_and_distinct_patterns() {
    SystemState st;
    st.nowMs               = 0;
    st.engineTempValid     = true;
    st.engineTempFilteredC = 85.0f;
    st.engineStatus        = EngineTempStatus::NORMAL;

    AlarmController alm;
    alm.begin(st);

    // Saat t = 0..119 ms: bunyi singkat self-test boot harus aktif
    TEST_ASSERT_TRUE(st.buzzerToneOn);

    // Saat t = 150 ms (masa settle pasca boot beep): harus diam
    st.nowMs = 150;
    alm.update(st);
    TEST_ASSERT_FALSE(st.buzzerToneOn);

    // Saat t = 400 ms (lewat window boot) dan suhu NORMAL: tetap diam
    st.nowMs = 400;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::NONE, st.soundingAlarm);
    TEST_ASSERT_FALSE(st.buzzerToneOn);

    // Verifikasi pola OVERHEAT, WARNING, dan SENSOR_ERR benar-benar berbeda:
    // 1) OVERHEAT: 120ms ON, 120ms OFF -> ON di 50ms, OFF di 150ms, ON lagi di 260ms
    TEST_ASSERT_TRUE(AlarmController::computePatternTone(AlarmId::OVERHEAT, 50));
    TEST_ASSERT_FALSE(AlarmController::computePatternTone(AlarmId::OVERHEAT, 150));
    TEST_ASSERT_TRUE(AlarmController::computePatternTone(AlarmId::OVERHEAT, 260));

    // 2) WARNING: 200ms ON, 150ms OFF, 200ms ON, 1450ms OFF
    TEST_ASSERT_TRUE(AlarmController::computePatternTone(AlarmId::WARNING, 50));
    TEST_ASSERT_FALSE(AlarmController::computePatternTone(AlarmId::WARNING, 260));
    TEST_ASSERT_TRUE(AlarmController::computePatternTone(AlarmId::WARNING, 400));
    TEST_ASSERT_FALSE(AlarmController::computePatternTone(AlarmId::WARNING, 800));

    // 3) SENSOR_ERR: 1 nada panjang 600ms ON, 2400ms OFF
    TEST_ASSERT_TRUE(AlarmController::computePatternTone(AlarmId::SENSOR_ERR, 50));
    TEST_ASSERT_TRUE(AlarmController::computePatternTone(AlarmId::SENSOR_ERR, 500));
    TEST_ASSERT_FALSE(AlarmController::computePatternTone(AlarmId::SENSOR_ERR, 800));
}

void test_alarm_mute_and_retrigger_on_worsening() {
    SystemState st;
    st.nowMs               = 1000;
    st.engineTempValid     = true;
    st.engineTempFilteredC = 85.0f;
    st.engineStatus        = EngineTempStatus::NORMAL;

    AlarmController alm;
    alm.begin(st);

    // Lewati window self-test boot (120 + 250 = 370 ms)
    st.nowMs = 1500;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::NONE, st.soundingAlarm);
    TEST_ASSERT_FALSE(alm.muteIfSounding(st));

    // 1. Masuk WARNING (99°C) -> berbunyi
    st.nowMs               = 2000;
    st.engineTempFilteredC = 99.0f;
    st.engineStatus        = EngineTempStatus::WARNING;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::WARNING, st.soundingAlarm);
    TEST_ASSERT_FALSE(st.alarmMuted);
    TEST_ASSERT_TRUE(st.buzzerToneOn);

    // 2. Di-mute -> berhenti berbunyi, flag alarmMuted = true
    TEST_ASSERT_TRUE(alm.muteIfSounding(st));
    TEST_ASSERT_EQUAL(AlarmId::NONE, st.soundingAlarm);
    TEST_ASSERT_EQUAL(AlarmId::WARNING, st.highestAlarmCond);
    TEST_ASSERT_TRUE(st.alarmMuted);
    TEST_ASSERT_FALSE(st.buzzerToneOn);

    // 3. Status MEMBURUK ke OVERHEAT (106°C) -> WAJIB bunyi lagi otomatis!
    st.nowMs               = 3000;
    st.engineTempFilteredC = 106.0f;
    st.engineStatus        = EngineTempStatus::OVERHEAT;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::OVERHEAT, st.soundingAlarm);
    TEST_ASSERT_FALSE(st.alarmMuted);
    TEST_ASSERT_TRUE(st.buzzerToneOn);

    // 4. Di-mute saat OVERHEAT, lalu suhu MENDINGIN ke WARNING (100°C) -> tetap diam (membaik, bukan memburuk)
    TEST_ASSERT_TRUE(alm.muteIfSounding(st));
    st.nowMs               = 4000;
    st.engineTempFilteredC = 100.0f;
    st.engineStatus        = EngineTempStatus::WARNING;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::NONE, st.soundingAlarm);
    TEST_ASSERT_TRUE(st.alarmMuted);

    // 5. Jika dari WARNING naik kembali ke OVERHEAT -> memburuk lagi, WAJIB bunyi lagi!
    st.nowMs               = 5000;
    st.engineTempFilteredC = 105.5f;
    st.engineStatus        = EngineTempStatus::OVERHEAT;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::OVERHEAT, st.soundingAlarm);
    TEST_ASSERT_FALSE(st.alarmMuted);

    // 6. Kembali NORMAL -> semua mute bersih
    st.nowMs               = 6000;
    st.engineTempFilteredC = 86.0f;
    st.engineStatus        = EngineTempStatus::NORMAL;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::NONE, st.soundingAlarm);
    TEST_ASSERT_EQUAL(AlarmId::NONE, st.highestAlarmCond);
    TEST_ASSERT_FALSE(st.alarmMuted);
}

void test_alarm_fatigue_2h_and_oil_reminder() {
    SystemState st;
    st.nowMs               = 0;
    st.engineTempValid     = true;
    st.engineTempFilteredC = 85.0f;
    st.engineStatus        = EngineTempStatus::NORMAL;

    AlarmController alm;
    alm.begin(st);

    // Sebelum 2 jam: belum ada FATIGUE
    st.nowMs = Config::FATIGUE_INTERVAL_MS - 1;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::NONE, st.soundingAlarm);

    // Tepat 2 jam: FATIGUE aktif & bit BLE FATIGUE tercatat
    st.nowMs = Config::FATIGUE_INTERVAL_MS;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::FATIGUE, st.soundingAlarm);
    TEST_ASSERT_TRUE((st.pendingBleAlertMask & (1U << static_cast<uint8_t>(BleAlertCode::FATIGUE))) != 0);

    // Mute mengakui FATIGUE hingga 2 jam berikutnya (jam ke-4)
    TEST_ASSERT_TRUE(alm.muteIfSounding(st));
    TEST_ASSERT_EQUAL(AlarmId::NONE, st.soundingAlarm);

    st.nowMs = Config::FATIGUE_INTERVAL_MS * 2UL;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::FATIGUE, st.soundingAlarm);
    TEST_ASSERT_TRUE(alm.muteIfSounding(st));

    // Pengingat ganti oli saat jarak >= interval (5000 km = 5.000.000 m)
    st.oilDistanceMeters = 5000000.0f;
    st.nowMs += 1000;
    alm.update(st);
    TEST_ASSERT_EQUAL(AlarmId::OIL, st.soundingAlarm);
    TEST_ASSERT_TRUE(alm.muteIfSounding(st));
    TEST_ASSERT_EQUAL(AlarmId::NONE, st.soundingAlarm);
}

// ============================================================================
// 5. Unit Test Tahap 3: Tombol TTP223 (Boot Guard, 1x/2x/3x, 5s Hold) & Auto-Dim
// ============================================================================
void test_button_boot_calibration_ignore_and_5s_hold() {
    ButtonStateMachine btn;
    // Simulasikan TTP223 sedang HIGH sejak boot (mis. kalibrasi diri / tersentuh saat nyala)
    btn.begin(0, true);

    // Selama masa kalibrasi boot (< 1000 ms) dan selama masih tertahan dari boot (hingga 7 dtk),
    // TIDAK BOLEH memicu LONG_HOLD_5S maupun klik!
    for (uint32_t t = 50; t <= 7000; t += 50) {
        TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(t, true));
    }

    // Dilepas bersih setelah boot
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(7050, false));
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(7100, false));
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(7500, false));

    // Sekarang pasca-boot: sentuh baru mulai di t = 8000 ms dan tahan 5000 ms -> LONG_HOLD_5S
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(8000, true));
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(8040, true)); // lolos debounce 30ms
    TEST_ASSERT_TRUE(btn.isPressed());

    // Di t = 12950 (baru 4950 ms): belum memicu 5s hold
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(12950, true));

    // Tepat di t = 13000 (5000 ms sejak t = 8000): langsung memicu LONG_HOLD_5S tanpa menunggu lepas
    TEST_ASSERT_EQUAL(ButtonEvent::LONG_HOLD_5S, btn.update(13000, true));

    // Tahan terus sampai t = 14200 ms lalu lepas (simulasi auto-release TTP223):
    // tidak boleh memicu SINGLE_CLICK, dan durasi tahan tercatat akurat (6200 ms)
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(14200, false));
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(14240, false));
    TEST_ASSERT_EQUAL_UINT32(6200UL, btn.lastHoldDurationMs());
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(14700, false));
}

void test_button_single_double_triple_clicks() {
    ButtonStateMachine btn;
    btn.begin(0, false);
    // Lewati masa kalibrasi boot 1000 ms
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(1100, false));

    // 1) 1x Klik (tekan 100 ms, jeda 360 ms)
    btn.update(2000, true);
    btn.update(2040, true);
    btn.update(2100, false);
    btn.update(2140, false);
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(2400, false));
    TEST_ASSERT_EQUAL(ButtonEvent::SINGLE_CLICK, btn.update(2500, false));

    // 2) 2x Klik
    btn.update(3000, true);  btn.update(3040, true);
    btn.update(3120, false); btn.update(3160, false);
    btn.update(3300, true);  btn.update(3340, true);
    btn.update(3420, false); btn.update(3460, false);
    TEST_ASSERT_EQUAL(ButtonEvent::DOUBLE_CLICK, btn.update(3850, false));

    // 3) 3x Klik
    btn.update(5000, true);  btn.update(5040, true);
    btn.update(5100, false); btn.update(5140, false);
    btn.update(5250, true);  btn.update(5290, true);
    btn.update(5350, false); btn.update(5390, false);
    btn.update(5500, true);  btn.update(5540, true);
    btn.update(5600, false); btn.update(5640, false);
    TEST_ASSERT_EQUAL(ButtonEvent::TRIPLE_CLICK, btn.update(6020, false));

    // 4) Tahan tanggung (2.5 detik < 5 detik) lalu dilepas -> dibatalkan bersih
    btn.update(7000, true);  btn.update(7040, true);
    btn.update(9500, false); btn.update(9540, false);
    TEST_ASSERT_EQUAL(ButtonEvent::NONE, btn.update(10000, false));
}

void test_ui_page_cycle_clock_tick_and_autodim() {
    // Siklus 4 halaman OLED
    DisplayPage p = DisplayPage::ENGINE_TEMP;
    p = UiCycleLogic::nextDisplayPage(p);
    TEST_ASSERT_EQUAL(DisplayPage::CABIN, p);
    p = UiCycleLogic::nextDisplayPage(p);
    TEST_ASSERT_EQUAL(DisplayPage::CLOCK_SPEED_TRIP, p);
    p = UiCycleLogic::nextDisplayPage(p);
    TEST_ASSERT_EQUAL(DisplayPage::MUSIC, p);
    p = UiCycleLogic::nextDisplayPage(p);
    TEST_ASSERT_EQUAL(DisplayPage::ENGINE_TEMP, p);

    // Sebelum jam sinkron: tidak boleh auto-dim
    SystemState st;
    st.nowMs = 10000;
    TEST_ASSERT_FALSE(st.timeSynced);
    TEST_ASSERT_FALSE(UiCycleLogic::shouldDimOled(st));

    // Sinkronisasi jam sore 17:59:58 -> masih terang
    ParsedBleCommand cmd;
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("TIME|17:59:58", cmd));
    ProtocolParser::applyCommandToState(cmd, st);
    TEST_ASSERT_TRUE(st.timeSynced);
    TEST_ASSERT_FALSE(UiCycleLogic::shouldDimOled(st));

    // Maju 2 detik -> 18:00:00 -> otomatis masuk mode malam (auto-dim aktif)
    st.nowMs = 12000;
    UiCycleLogic::tickLocalClock(st);
    TEST_ASSERT_EQUAL_UINT8(18, st.clockHour);
    TEST_ASSERT_EQUAL_UINT8(0,  st.clockMinute);
    TEST_ASSERT_EQUAL_UINT8(0,  st.clockSecond);
    TEST_ASSERT_TRUE(UiCycleLogic::shouldDimOled(st));

    // Saat alarm darurat berbunyi di malam hari -> layar dipaksa terang penuh
    st.soundingAlarm = AlarmId::OVERHEAT;
    TEST_ASSERT_FALSE(UiCycleLogic::shouldDimOled(st));
    st.soundingAlarm = AlarmId::NONE;
    TEST_ASSERT_TRUE(UiCycleLogic::shouldDimOled(st));

    // Pukul 05:59:59 -> masih redup; maju 1 detik ke 06:00:00 -> kembali terang siang
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("TIME|05:59:59", cmd));
    ProtocolParser::applyCommandToState(cmd, st);
    TEST_ASSERT_TRUE(UiCycleLogic::shouldDimOled(st));

    st.nowMs += 1000;
    UiCycleLogic::tickLocalClock(st);
    TEST_ASSERT_EQUAL_UINT8(6, st.clockHour);
    TEST_ASSERT_FALSE(UiCycleLogic::shouldDimOled(st));
}

// ============================================================================
// 6. Unit Test Tahap 4: Deskriptor & Pemetaan Media Key BLE HID Consumer
// ============================================================================
void test_ble_hid_consumer_descriptor_and_mapping() {
    TEST_ASSERT_EQUAL_UINT8(BleHidSpec::kMaskRelease,       BleHidSpec::actionToConsumerMask(HidMediaAction::NONE));
    TEST_ASSERT_EQUAL_UINT8(BleHidSpec::kMaskPlayPause,     BleHidSpec::actionToConsumerMask(HidMediaAction::PLAY_PAUSE));
    TEST_ASSERT_EQUAL_UINT8(BleHidSpec::kMaskScanNextTrack, BleHidSpec::actionToConsumerMask(HidMediaAction::NEXT_TRACK));

    // Verifikasi struktur dasar HID Report Descriptor Consumer Control (0x0C)
    const size_t mapLen = sizeof(BleHidSpec::kConsumerReportMap);
    TEST_ASSERT_TRUE(mapLen >= 20);
    TEST_ASSERT_EQUAL_UINT8(0x05, BleHidSpec::kConsumerReportMap[0]); // Usage Page
    TEST_ASSERT_EQUAL_UINT8(0x0C, BleHidSpec::kConsumerReportMap[1]); // Consumer (0x0C), BUKAN Keyboard (0x07)
    TEST_ASSERT_EQUAL_UINT8(0xC0, BleHidSpec::kConsumerReportMap[mapLen - 1]); // End Collection

    bool hasPlayPause = false;
    bool hasNextTrack = false;
    for (size_t i = 0; i + 1 < mapLen; ++i) {
        if (BleHidSpec::kConsumerReportMap[i] == 0x09 && BleHidSpec::kConsumerReportMap[i + 1] == 0xCD) {
            hasPlayPause = true;
        }
        if (BleHidSpec::kConsumerReportMap[i] == 0x09 && BleHidSpec::kConsumerReportMap[i + 1] == 0xB5) {
            hasNextTrack = true;
        }
    }
    TEST_ASSERT_TRUE(hasPlayPause);
    TEST_ASSERT_TRUE(hasNextTrack);
}

// ============================================================================
// 7. Unit Test Tahap 5: Sanitasi Parameter NVS & Wear-Leveling Flash
// ============================================================================
void test_nvs_config_sanitization_and_apply() {
    StoredConfigData cfg;
    cfg.ntcOffsetC                = 99.0f;    // Harus di-clamp ke +15.0
    cfg.voltmeterOffsetV          = -10.0f;   // Harus di-clamp ke -3.0
    cfg.oilIntervalKm             = 100.0f;   // Harus di-clamp ke min 500
    cfg.oilDistanceMeters         = -50.0f;   // Harus di-clamp ke 0
    cfg.rapidRiseThresholdCPerMin = NAN;      // Harus fallback ke default 8.0
    cfg.maxEngineTempC            = 91.5f;

    NvsLogic::sanitizeConfig(cfg);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 15.0f,  cfg.ntcOffsetC);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -3.0f,  cfg.voltmeterOffsetV);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 500.0f, cfg.oilIntervalKm);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f,   cfg.oilDistanceMeters);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, Config::TEMP_RISE_DEFAULT_RATE_C_PER_MIN, cfg.rapidRiseThresholdCPerMin);

    SystemState st;
    NvsLogic::applyLoadedConfig(cfg, st);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 15.0f, st.ntcOffsetC);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 91.5f, st.maxEngineTempC);
}

void test_nvs_wear_leveling_max_temp_and_oil() {
    SystemState st;
    st.nowMs           = 1000;
    st.engineTempValid = true;
    st.simMode         = SimEngineMode::OFF;
    st.maxEngineTempC  = 80.0f;

    NvsWearTracker wear;
    wear.init(80.0f, 1000.0f, 1000);

    // 1. Kenaikan kecil < 0.5°C tidak boleh memicu tulis NVS meski sudah lewat 2 menit
    st.maxEngineTempC = 80.3f;
    st.nowMs          = 130000;
    TEST_ASSERT_FALSE(wear.shouldPersistMaxTemp(st));

    // 2. Kenaikan >= 0.5°C tetapi belum lewat cooldown 60 detik -> tahan dulu (tidak menulis terus-menerus)
    wear.init(80.0f, 1000.0f, 100000);
    st.maxEngineTempC = 88.0f;
    st.nowMs          = 120000; // baru 20 detik
    TEST_ASSERT_FALSE(wear.shouldPersistMaxTemp(st));

    // Lewat 60 detik -> baru disimpan sekali
    st.nowMs = 160000;
    TEST_ASSERT_TRUE(wear.shouldPersistMaxTemp(st));
    wear.markMaxTempPersisted(st.maxEngineTempC, st.nowMs);
    TEST_ASSERT_FALSE(wear.shouldPersistMaxTemp(st));

    // 3. Mode simulasi TIDAK BOLEH pernah memicu penulisan NVS
    st.simMode        = SimEngineMode::FAKE_TEMP;
    st.maxEngineTempC = 115.0f;
    st.nowMs          = 300000;
    TEST_ASSERT_FALSE(wear.shouldPersistMaxTemp(st));

    // 4. Saat mode fisik menembus OVERHEAT (>= 105°C) pertama kali -> fast-commit segera!
    st.simMode        = SimEngineMode::OFF;
    st.maxEngineTempC = 106.0f;
    st.nowMs          = 165000; // baru 5 detik sejak simpan 88°C, tapi darurat OVERHEAT
    TEST_ASSERT_TRUE(wear.shouldPersistMaxTemp(st));
    wear.markMaxTempPersisted(106.0f, st.nowMs);

    // 5. Odometer oli: wajib bertambah >= 500 m DAN lewat cooldown 60 detik
    st.oilDistanceMeters = 1300.0f; // baru +300 m
    st.nowMs             = 250000;
    TEST_ASSERT_FALSE(wear.shouldPersistOilDistance(st));

    st.oilDistanceMeters = 1600.0f; // +600 m (>= 500 m) & sudah > 60 detik
    TEST_ASSERT_TRUE(wear.shouldPersistOilDistance(st));
}

// ============================================================================
// 8. Unit Test Tahap 6: BleAlertDispatcher (Cooldown/Eskalasi) & Stream GATT
// ============================================================================
void test_ble_alert_dispatcher_priority_cooldown_and_escalation() {
    SystemState st;
    st.nowMs           = 1000;
    st.bleConnected    = true;
    st.bleTxSubscribed = true;
    st.engineTempValid = true;
    st.engineStatus    = EngineTempStatus::NORMAL;

    // Bit usang OVERHEAT dari masa sebelum HP konek harus dibersihkan saat subscribe jika mesin sudah NORMAL
    st.pendingBleAlertMask = static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::OVERHEAT));

    BleAlertDispatcher disp;
    disp.onClientSubscribed(st);
    BleAlertCode out{};
    TEST_ASSERT_FALSE(disp.popNextAlertToSend(st, out));

    // Jika saat subscribe mesin memang sedang WARNING (ENG_HOT), langsung terkirim
    st.engineStatus = EngineTempStatus::WARNING;
    disp.onClientSubscribed(st);
    TEST_ASSERT_TRUE(disp.popNextAlertToSend(st, out));
    TEST_ASSERT_EQUAL(BleAlertCode::ENG_HOT, out);

    // Anti-spam: 2 detik kemudian kode ENG_HOT yang sama tidak dikirim berulang
    st.nowMs = 3000;
    st.pendingBleAlertMask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::ENG_HOT));
    TEST_ASSERT_FALSE(disp.popNextAlertToSend(st, out));

    // Eskalasi ke OVERHEAT 1 detik kemudian TIDAK BOLEH tertahan cooldown ENG_HOT!
    st.nowMs        = 4000;
    st.engineStatus = EngineTempStatus::OVERHEAT;
    st.pendingBleAlertMask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::OVERHEAT));
    st.pendingBleAlertMask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::OIL));

    // Prioritas: OVERHEAT wajib keluar lebih dulu dibanding OIL
    TEST_ASSERT_TRUE(disp.popNextAlertToSend(st, out));
    TEST_ASSERT_EQUAL(BleAlertCode::OVERHEAT, out);
    TEST_ASSERT_TRUE(disp.popNextAlertToSend(st, out));
    TEST_ASSERT_EQUAL(BleAlertCode::OIL, out);
    TEST_ASSERT_FALSE(disp.popNextAlertToSend(st, out));

    // Setelah melewati cooldown 10 detik, ENG_HOT boleh dikirim lagi
    st.nowMs = 15000;
    st.pendingBleAlertMask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::ENG_HOT));
    TEST_ASSERT_TRUE(disp.popNextAlertToSend(st, out));
    TEST_ASSERT_EQUAL(BleAlertCode::ENG_HOT, out);
}

void test_ble_gatt_end_to_end_stream_to_state() {
    SystemState st;
    st.nowMs = 5000;

    ProtocolLineBuffer buf;
    const char* stream = "TIME|19:05:30\nSPD|52.4|320.5\r\nMUS|Laskar Pelangi|Nidji\n";

    size_t validCount = 0;
    for (size_t i = 0; stream[i] != '\0'; ++i) {
        const char* line = nullptr;
        if (buf.feedByte(stream[i], &line)) {
            ParsedBleCommand cmd{};
            TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine(line, cmd));
            ProtocolParser::applyCommandToState(cmd, st);
            ++validCount;
        }
    }

    TEST_ASSERT_EQUAL_UINT32(3, validCount);
    TEST_ASSERT_TRUE(st.timeSynced);
    TEST_ASSERT_EQUAL_UINT8(19, st.clockHour);
    TEST_ASSERT_EQUAL_UINT8(5,  st.clockMinute);
    TEST_ASSERT_EQUAL_UINT8(30, st.clockSecond);
    TEST_ASSERT_TRUE(UiCycleLogic::shouldDimOled(st)); // 19:05 -> auto-dim malam aktif!

    TEST_ASSERT_FLOAT_WITHIN(0.01f, 52.4f,  st.speedKmh);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 320.5f, st.tripMeters);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 320.5f, st.oilDistanceMeters);
    TEST_ASSERT_EQUAL_STRING("Laskar Pelangi", st.musicTitle);
    TEST_ASSERT_EQUAL_STRING("Nidji", st.musicArtist);
}

// ============================================================================
// 9. Unit Test Tahap 9 (Fase 2.1): Protokol NAV| & Auto-Switch Halaman OLED
// ============================================================================
void test_protocol_parse_nav_and_page_autoswitch() {
    ParsedBleCommand cmd{};

    // 1. Parse frame NAV lengkap 4 field (arah, jarak, jalan, eta)
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("NAV|L|150 m|Jl. Bypass Ngurah Rai|12 mnt", cmd));
    TEST_ASSERT_EQUAL(BleRxCommandType::NAV, cmd.type);
    TEST_ASSERT_EQUAL(NavDirection::LEFT, cmd.navDir);
    TEST_ASSERT_EQUAL_STRING("150 m", cmd.navDist);
    TEST_ASSERT_EQUAL_STRING("Jl. Bypass Ngurah Rai", cmd.navStreet);
    TEST_ASSERT_EQUAL_STRING("12 mnt", cmd.navEta);

    // 2. Parse frame NAV tanpa ETA opsional (3 field) & token arah lainnya
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("NAV|UT|60 m|Putar balik di depan", cmd));
    TEST_ASSERT_EQUAL(NavDirection::UTURN, cmd.navDir);
    TEST_ASSERT_EQUAL_STRING("60 m", cmd.navDist);
    TEST_ASSERT_EQUAL_STRING("Putar balik di depan", cmd.navStreet);
    TEST_ASSERT_EQUAL_STRING("", cmd.navEta);

    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("NAV|RND|80 m|Bundaran HI|5 mnt", cmd));
    TEST_ASSERT_EQUAL(NavDirection::ROUNDABOUT, cmd.navDir);

    // 3. Tolak token arah tidak valid atau pipa berlebih
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("NAV|XYZ|100 m|Jalan", cmd));
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("NAV|L|100 m", cmd));
    TEST_ASSERT_FALSE(ProtocolParser::parseIncomingLine("NAV|L|100 m|Jalan|12 mnt|EXTRA", cmd));

    // 4. Perilaku auto-switch saat rute dimulai & manual override tombol 1x
    SystemState st;
    st.nowMs       = 1000;
    st.currentPage = DisplayPage::CABIN; // Pengemudi sedang di halaman Kabin

    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("NAV|R|300 m|Jl. Sudirman|9 mnt", cmd));
    ProtocolParser::applyCommandToState(cmd, st);
    TEST_ASSERT_TRUE(st.navActive);
    TEST_ASSERT_EQUAL(DisplayPage::NAVIGATION, st.currentPage); // Otomatis pindah ke Navigasi!
    TEST_ASSERT_EQUAL(DisplayPage::CABIN, st.pageBeforeNav);

    // Saat rute aktif, siklus tombol 1x mencakup 5 halaman (termasuk NAVIGATION)
    DisplayPage nextFromMusic = UiCycleLogic::nextDisplayPage(DisplayPage::MUSIC, st.navActive);
    TEST_ASSERT_EQUAL(DisplayPage::NAVIGATION, nextFromMusic);
    TEST_ASSERT_EQUAL(DisplayPage::ENGINE_TEMP, UiCycleLogic::nextDisplayPage(DisplayPage::NAVIGATION, st.navActive));

    // Pengemudi menekan 1x pindah manual ke Suhu Mesin: update jarak berikutnya TIDAK boleh memaksa pindah balik
    st.currentPage = DisplayPage::ENGINE_TEMP;
    st.nowMs       = 2500;
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("NAV|R|200 m|Jl. Sudirman|8 mnt", cmd));
    ProtocolParser::applyCommandToState(cmd, st);
    TEST_ASSERT_EQUAL(DisplayPage::ENGINE_TEMP, st.currentPage);
    TEST_ASSERT_EQUAL_STRING("200 m", st.navDistance);

    // Jika pengemudi kembali ke halaman Navigasi lalu rute selesai (NAV|OFF), otomatis balik ke pageBeforeNav (CABIN)
    st.currentPage = DisplayPage::NAVIGATION;
    TEST_ASSERT_TRUE(ProtocolParser::parseIncomingLine("NAV|OFF", cmd));
    ProtocolParser::applyCommandToState(cmd, st);
    TEST_ASSERT_FALSE(st.navActive);
    TEST_ASSERT_EQUAL(DisplayPage::CABIN, st.currentPage);
    TEST_ASSERT_EQUAL(DisplayPage::ENGINE_TEMP, UiCycleLogic::nextDisplayPage(DisplayPage::MUSIC, st.navActive));
}

// ============================================================================
// 10. Unit Test Tahap 10 (Fase 2.2): Format Telemetri Live & Black Box (TLM|)
// ============================================================================
void test_protocol_outgoing_telemetry_format() {
    SystemState st;
    st.engineTempValid     = true;
    st.engineTempFilteredC = 84.24f;
    st.engineStatus        = EngineTempStatus::NORMAL;
    st.maxEngineTempC      = 91.5f;
    st.cabinValid          = true;
    st.cabinTempC          = 27.8f;
    st.cabinHumidityRh     = 68.2f;
    st.cabinDewPointC      = 21.3f;
    st.oilDistanceMeters   = 1240500.0f; // 1240.5 km

    char out[Config::PROTO_MAX_LINE_LEN + 2]{};
    size_t len = ProtocolParser::formatTelemetryFrame(st, out, sizeof(out));
    TEST_ASSERT_GREATER_THAN_UINT32(0, len);
    TEST_ASSERT_EQUAL_STRING("TLM|84.2|NORMAL|91.5|27.8|68|21.3|1240.5\n", out);

    // Saat sensor NTC error & DHT22 belum valid -> tampilkan ERR dan -- secara aman
    st.engineTempValid = false;
    st.engineStatus    = EngineTempStatus::SENSOR_ERR;
    st.cabinValid      = false;
    len = ProtocolParser::formatTelemetryFrame(st, out, sizeof(out));
    TEST_ASSERT_GREATER_THAN_UINT32(0, len);
    TEST_ASSERT_EQUAL_STRING("TLM|ERR|ERR|91.5|--|--|--|1240.5\n", out);
}

void setup() {
    delay(2000);
    UNITY_BEGIN();

    RUN_TEST(test_ntc_nominal_25c);
    RUN_TEST(test_ntc_operating_and_overheat_temps);
    RUN_TEST(test_ntc_probe_open_and_short_detection);
    RUN_TEST(test_ema_filter_and_cabin_formulas);

    RUN_TEST(test_temp_status_upward_thresholds);
    RUN_TEST(test_temp_status_downward_2c_hysteresis);
    RUN_TEST(test_sensor_error_never_reads_cold_and_recovers_cleanly);
    RUN_TEST(test_rapid_temp_rise_detector);

    RUN_TEST(test_protocol_parse_time);
    RUN_TEST(test_protocol_parse_spd);
    RUN_TEST(test_protocol_parse_mus_and_truncation);
    RUN_TEST(test_protocol_fragmented_stream_and_overflow_recovery);
    RUN_TEST(test_protocol_outgoing_alert_format);

    RUN_TEST(test_alarm_boot_selftest_and_distinct_patterns);
    RUN_TEST(test_alarm_mute_and_retrigger_on_worsening);
    RUN_TEST(test_alarm_fatigue_2h_and_oil_reminder);

    RUN_TEST(test_button_boot_calibration_ignore_and_5s_hold);
    RUN_TEST(test_button_single_double_triple_clicks);
    RUN_TEST(test_ui_page_cycle_clock_tick_and_autodim);

    RUN_TEST(test_ble_hid_consumer_descriptor_and_mapping);

    RUN_TEST(test_nvs_config_sanitization_and_apply);
    RUN_TEST(test_nvs_wear_leveling_max_temp_and_oil);

    RUN_TEST(test_ble_alert_dispatcher_priority_cooldown_and_escalation);
    RUN_TEST(test_ble_gatt_end_to_end_stream_to_state);

    RUN_TEST(test_protocol_parse_nav_and_page_autoswitch);
    RUN_TEST(test_protocol_outgoing_telemetry_format);

    UNITY_END();
}

void loop() {}
