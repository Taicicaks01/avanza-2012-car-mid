#pragma once

#include <stdint.h>
#include <stddef.h>

namespace Config {

// ============================================================================
// 1. Alokasi Pin Hardware (ESP32-C3 Super Mini) — Acuan: docs/WIRING.md
// ============================================================================
constexpr uint8_t PIN_VOLTMETER        = 0;   // ADC1_CH0 (Opsional: 100k/15k + 100nF)
constexpr uint8_t PIN_NTC              = 1;   // ADC1_CH1 (3.3V -> 2.2k -> GPIO1 -> NTC -> GND)
constexpr uint8_t PIN_CAN_TX_RESERVED  = 3;   // CADANGAN CAN Fase 2 — JANGAN DIPAKAI
constexpr uint8_t PIN_DHT22            = 4;   // DHT22 Kabin
constexpr uint8_t PIN_CAN_RX_RESERVED  = 5;   // CADANGAN CAN Fase 2 — JANGAN DIPAKAI
constexpr uint8_t PIN_OLED_SDA         = 6;   // OLED 128x32 I2C SDA
constexpr uint8_t PIN_OLED_SCL         = 7;   // OLED 128x32 I2C SCL
constexpr uint8_t PIN_BUTTON           = 10;  // TTP223 OUT (INPUT, aktif HIGH, VCC 3.3V)
constexpr uint8_t PIN_BUZZER           = 20;  // Piezo pasif TDK PS1240 via NPN + 1k paralel (LEDC ~4 kHz)

// ============================================================================
// 2. Feature Flags
// ============================================================================
// Voltmeter aki dan alert LOW_BATT di balik flag, default mati (0)
#ifndef FEATURE_BATTERY_VOLTMETER
#define FEATURE_BATTERY_VOLTMETER 0
#endif

// ============================================================================
// 3. Konfigurasi OLED 128x32 I2C & Auto-Dim Berdasarkan Jam
// ============================================================================
constexpr uint8_t  OLED_I2C_ADDR_7BIT       = 0x3C;
constexpr uint32_t OLED_I2C_CLOCK_HZ        = 400000UL;
constexpr uint32_t OLED_REFRESH_INTERVAL_MS = 100UL;
constexpr uint32_t OLED_BOOT_FRAME_MS       = 33UL;    // ~30 FPS selama animasi booting Toyota
constexpr uint32_t OLED_BOOT_ANIM_TOTAL_MS  = 2500UL;  // Durasi total animasi booting Toyota (2.5 detik)
constexpr uint8_t  OLED_CONTRAST_DAY        = 255;     // Siang (06:00 - 17:59) & sebelum jam sinkron
constexpr uint8_t  OLED_CONTRAST_NIGHT      = 20;      // Malam (18:00 - 05:59) auto-dim
constexpr uint8_t  OLED_DIM_START_HOUR      = 18;      // Mulai redup pukul 18:00
constexpr uint8_t  OLED_DIM_END_HOUR        = 6;       // Kembali terang pukul 06:00

// ============================================================================
// 4. Parameter Sensor NTC 10k (B=3435) & Deteksi Probe
//    Rangkaian fisik: 3.3V -> 2x 1k seri (2.0k) -> GPIO1 -> NTC -> GND (+ 100nF)
// ============================================================================
constexpr float    NTC_SUPPLY_V               = 3.30f;
constexpr float    NTC_SERIES_RESISTOR_OHM    = 2000.0f; // 2 buah resistor 1k Ohm diseri = 2000 Ohm
constexpr float    NTC_NOMINAL_RESISTANCE_OHM = 10000.0f;
constexpr float    NTC_NOMINAL_TEMP_C         = 25.0f;
constexpr float    NTC_BETA_K                 = 3435.0f; // Probe NTC 10k waterproof B=3435
constexpr float    NTC_EMA_ALPHA              = 0.20f;
constexpr uint32_t NTC_SAMPLE_INTERVAL_MS     = 200UL;

// Konstanta deteksi probe putus/short (diverifikasi di perangkat ESP32-C3:
// saat probe dilepas open-circuit, ADC1 11dB saturasi di ~2.938 V / ADC 4095)
constexpr float    NTC_PROBE_OPEN_VOLTAGE_V   = 2.90f;  // V > 2.90V -> probe putus (open)
constexpr float    NTC_PROBE_SHORT_VOLTAGE_V  = 0.10f;  // V < 0.10V -> probe short ke GND

// ============================================================================
// 5. Ambang Status Suhu Mesin, Histeresis, & Kenaikan Cepat
// ============================================================================
constexpr float    TEMP_WARMUP_C                    = 60.0f;   // COLD < 60, WARMUP 60..<75
constexpr float    TEMP_NORMAL_C                    = 75.0f;   // NORMAL 75..<98
constexpr float    TEMP_WARNING_C                   = 98.0f;   // WARNING 98..<105
constexpr float    TEMP_OVERHEAT_C                  = 105.0f;  // OVERHEAT >= 105
constexpr float    TEMP_HYSTERESIS_C                = 2.0f;    // Histeresis turun 2°C

// Peringatan kenaikan cepat (nilai awal, dapat diubah lewat WebConfig/NVS)
constexpr float    TEMP_RISE_ACTIVE_ABOVE_C         = 90.0f;   // Aktif di atas 90°C
constexpr float    TEMP_RISE_DEFAULT_RATE_C_PER_MIN = 8.0f;    // > 8°C per menit
constexpr float    TEMP_RISE_MIN_DELTA_C            = 2.0f;    // Minimal selisih absolut agar kebal noise ADC
constexpr uint32_t TEMP_RISE_SAMPLE_PERIOD_MS       = 2000UL;  // Sampling riwayat tiap 2 detik
constexpr uint32_t TEMP_RISE_MIN_WINDOW_MS          = 15000UL; // Jendela evaluasi min 15 detik
constexpr uint32_t TEMP_RISE_MAX_WINDOW_MS          = 60000UL; // Jendela evaluasi maks 60 detik

// ============================================================================
// 6. Sensor Kabin DHT22 & Voltmeter Opsional
// ============================================================================
constexpr uint32_t DHT_SAMPLE_INTERVAL_MS    = 2500UL;

constexpr float    VOLTMETER_R_TOP_OHM       = 100000.0f;
constexpr float    VOLTMETER_R_BOTTOM_OHM    = 15000.0f;
constexpr float    VOLTMETER_DIVIDER_RATIO   = (VOLTMETER_R_TOP_OHM + VOLTMETER_R_BOTTOM_OHM) / VOLTMETER_R_BOTTOM_OHM;
constexpr float    LOW_BATT_THRESHOLD_V      = 11.8f;
constexpr uint32_t VOLTMETER_SAMPLE_MS       = 500UL;

// ============================================================================
// 7. Buzzer Piezo Pasif (LEDC ~4 kHz) & Pengingat
// ============================================================================
constexpr uint32_t BUZZER_FREQ_HZ             = 4000UL; // Resonansi TDK PS1240 ~4 kHz
constexpr uint8_t  BUZZER_LEDC_RES_BITS       = 8;      // Resolusi PWM 8-bit (0..255)
constexpr uint32_t BUZZER_DUTY_ON             = 128UL;  // 50% duty cycle saat nada aktif
constexpr uint32_t BUZZER_DUTY_OFF            = 0UL;    // 0% duty cycle (NPN cut-off total)
constexpr uint32_t BUZZER_BOOT_BEEP_MS        = 120UL;  // Durasi bunyi singkat self-test boot
constexpr uint32_t BUZZER_BOOT_SETTLE_MS      = 250UL;  // Jeda tenang pasca self-test boot

// ============================================================================
// 8. Tombol Sentuh TTP223 (GPIO10, INPUT Aktif HIGH)
// ============================================================================
constexpr uint32_t BUTTON_BOOT_IGNORE_MS      = 1000UL; // Abaikan sentuhan selama kalibrasi awal TTP223
constexpr uint32_t BUTTON_DEBOUNCE_MS         = 30UL;   // Filter debounce tepi sentuh
constexpr uint32_t BUTTON_MULTICLICK_GAP_MS   = 350UL;  // Jendela tunggu klik ganda/tripel (1x/2x/3x)
constexpr uint32_t BUTTON_MAX_TAP_MS          = 1500UL; // Batas durasi sentuh agar dihitung sebagai klik
constexpr uint32_t BUTTON_LONG_HOLD_MS        = 5000UL; // Tahan 5 detik pasca-boot -> mode WebConfig

// ============================================================================
// 9. Pengingat & Batas Protokol BLE (Acuan: docs/PROTOCOL.md)
// ============================================================================
constexpr const char* BLE_DEVICE_NAME          = "AvanzaMID";
constexpr const char* BLE_CARMID_SERVICE_UUID  = "41565A32-3031-3200-8000-00805F9B34FB";
constexpr const char* BLE_CARMID_RX_CHAR_UUID  = "41565A32-3031-3201-8000-00805F9B34FB"; // HP -> ESP32 (WRITE / WRITE_NR)
constexpr const char* BLE_CARMID_TX_CHAR_UUID  = "41565A32-3031-3202-8000-00805F9B34FB"; // ESP32 -> HP (NOTIFY)
constexpr uint16_t    BLE_TARGET_MTU           = 247U;
constexpr uint32_t    BLE_HID_KEY_HOLD_MS      = 40UL;    // Durasi tahan key-down sebelum key-release non-blocking
constexpr size_t      BLE_EVENT_QUEUE_LEN      = 16U;     // Kapasitas FreeRTOS queue event koneksi/subscribe
constexpr size_t      BLE_RX_CHUNK_QUEUE_LEN   = 24U;     // Kapasitas FreeRTOS queue potongan data GATT RX
constexpr size_t      BLE_RX_CHUNK_BYTES       = 32U;     // Ukuran per potongan byte GATT RX di queue
constexpr uint32_t    BLE_ALERT_COOLDOWN_MS    = 10000UL; // Anti-spam cooldown per jenis kode ALT (10 detik)
constexpr uint32_t    BLE_TELEMETRY_PERIOD_MS  = 2000UL;  // Interval kirim telemetri live TLM| ke HP (2 detik)
constexpr uint32_t FATIGUE_INTERVAL_MS       = 2UL * 60UL * 60UL * 1000UL; // 2 jam
constexpr float    DEFAULT_OIL_INTERVAL_KM   = 5000.0f;

constexpr size_t   PROTO_MAX_LINE_LEN        = 128;
constexpr size_t   PROTO_MAX_TITLE_LEN       = 48;
constexpr size_t   PROTO_MAX_ARTIST_LEN      = 36;
constexpr size_t   PROTO_MAX_NAV_DIST_LEN    = 12;
constexpr size_t   PROTO_MAX_NAV_STREET_LEN  = 44;
constexpr size_t   PROTO_MAX_NAV_ETA_LEN     = 16;

// ============================================================================
// 10. Konfigurasi NVS (Wear-Leveling) & Portal WebConfig Wi-Fi AP
// ============================================================================
constexpr const char* NVS_NAMESPACE               = "carmid";
constexpr float       NVS_MAX_TEMP_MIN_DELTA_C    = 0.5f;     // Naik min 0.5°C baru dianggap perlu simpan
constexpr float       NVS_OIL_MIN_DELTA_M         = 500.0f;   // Bertambah min 500 m (0.5 km) baru simpan
constexpr uint32_t    NVS_SAVE_COOLDOWN_MS        = 60000UL;  // Cooldown tulis berkala NVS (60 detik)
constexpr uint32_t    NVS_URGENT_COOLDOWN_MS      = 10000UL;  // Fast-commit saat rekor menembus OVERHEAT

constexpr const char* WEB_AP_SSID                 = "AvanzaMID-Config";
constexpr const char* WEB_AP_PASS                 = "avanza2012"; // WPA2-PSK (min 8 karakter)
constexpr uint16_t    WEB_HTTP_PORT               = 80U;
constexpr uint8_t     WEB_DNS_PORT                = 53U;

// Interval log telemetri Serial
constexpr uint32_t SERIAL_TELEMETRY_PERIOD_MS = 2000UL;

}  // namespace Config
