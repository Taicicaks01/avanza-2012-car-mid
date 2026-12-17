#pragma once

#include <stddef.h>
#include <stdint.h>
#include "Config.h"
#include "SystemState.h"

enum class BleRxCommandType : uint8_t {
    INVALID = 0,
    TIME,
    SPD,
    MUS,
    NAV
};

enum class BleAlertCode : uint8_t {
    ENG_HOT = 0,
    OVERHEAT,
    TEMP_RISE,
    SENSOR_ERR,
    FATIGUE,
    OIL,
    LOW_BATT
};

struct ParsedBleCommand {
    BleRxCommandType type        = BleRxCommandType::INVALID;

    // Untuk TIME|HH:MM:SS
    uint8_t          hour        = 0;
    uint8_t          minute      = 0;
    uint8_t          second      = 0;

    // Untuk SPD|kmh|delta_meter
    float            speedKmh    = 0.0f;
    float            deltaMeters = 0.0f;

    // Untuk MUS|judul|artis
    char             title[Config::PROTO_MAX_TITLE_LEN + 1]   = "";
    char             artist[Config::PROTO_MAX_ARTIST_LEN + 1] = "";

    // Untuk NAV|arah|jarak|jalan|eta (atau NAV|OFF)
    NavDirection     navDir                                        = NavDirection::OFF;
    char             navDist[Config::PROTO_MAX_NAV_DIST_LEN + 1]     = "";
    char             navStreet[Config::PROTO_MAX_NAV_STREET_LEN + 1] = "";
    char             navEta[Config::PROTO_MAX_NAV_ETA_LEN + 1]       = "";
};

// ============================================================================
// Reassembler Baris BLE (menangani paket terpotong MTU & multi-baris per paket)
// ============================================================================
class ProtocolLineBuffer {
public:
    void reset();

    // Masukkan 1 karakter dari stream BLE RX.
    // Mengembalikan true apabila satu baris lengkap (diakhiri '\n') siap dibaca
    // melalui *outLine (tetap valid sampai panggilan feedByte berikutnya).
    bool feedByte(char c, const char** outLine);

    bool   hadOverflowOnLastLine() const { return lastOverflow_; }
    size_t pendingLength() const { return clearOnNext_ ? 0U : len_; }

private:
    char   buf_[Config::PROTO_MAX_LINE_LEN + 1]{};
    size_t len_          = 0;
    bool   overflowing_  = false;
    bool   clearOnNext_  = false;
    bool   lastOverflow_ = false;
};

namespace ProtocolParser {

// Parse satu baris teks tanpa '\r'/'\n' sesuai docs/PROTOCOL.md:
//   TIME|HH:MM:SS
//   SPD|kmh|delta_meter
//   MUS|judul|artis
bool parseIncomingLine(const char* line, ParsedBleCommand& outCmd);

// Terapkan hasil parse perintah BLE ke SystemState (dipakai bersama oleh BLE GATT & Simulasi)
void applyCommandToState(const ParsedBleCommand& cmd, SystemState& state);

// Hentikan sesi navigasi aktif & kembalikan OLED ke halaman sebelum navigasi dimulai
void clearNavigationState(SystemState& state);

// Konversi token arah manuver (STR, L, R, SL, SR, HL, HR, UT, RND, MRG, END, OFF)
bool parseNavDirectionToken(const char* token, size_t len, NavDirection& outDir);

// Format pesan alert ESP32 -> HP dengan akhiran '\n', mis. "ALT|OVERHEAT\n"
size_t formatAlertFrame(BleAlertCode code, char* outBuf, size_t outBufSize);

// Format pesan telemetri live & black box ESP32 -> HP, mis. "TLM|84.2|NORMAL|91.5|27.8|68|21.3|1240.5\n"
size_t formatTelemetryFrame(const SystemState& state, char* outBuf, size_t outBufSize);

const char* alertCodeToToken(BleAlertCode code);
bool parseAlertToken(const char* token, BleAlertCode& outCode);

// Hitung bitmask kondisi BleAlertCode yang sedang aktif saat ini pada SystemState
uint8_t computeActiveAlertMask(const SystemState& state);

}  // namespace ProtocolParser

// ============================================================================
// BleAlertDispatcher — Pengatur Pengiriman & Anti-Spam Cooldown Notifikasi ALT
// (Murni C++ tanpa ketergantungan NimBLE agar diuji penuh di Unity)
// ============================================================================
class BleAlertDispatcher {
public:
    void reset();

    // Dipanggil saat HP baru mengaktifkan CCCD Notify pada karakteristik TX:
    // membuang bit usang yang sudah pulih, dan langsung mengantrekan kondisi yang sedang aktif sekarang.
    void onClientSubscribed(SystemState& state);

    // Mengambil 1 kode alert berikutnya yang siap dikirim (mematuhi anti-spam cooldown per kode,
    // tanpa pernah menghambat eskalasi ke kode berbeda seperti ENG_HOT -> OVERHEAT).
    bool popNextAlertToSend(SystemState& state, BleAlertCode& outCode);

    // Memaksa antrean 1 kode alert spesifik (mengabaikan cooldown, untuk uji manual CLI / nRF Connect)
    void forceQueueAlert(SystemState& state, BleAlertCode code);

private:
    static constexpr size_t kAlertCount = 7U;
    uint32_t lastSentMs_[kAlertCount]{};
    bool     everSent_[kAlertCount]{};
};
