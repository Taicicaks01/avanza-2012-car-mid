#pragma once

#include <stdint.h>
#include "Config.h"
#include "SystemState.h"

enum class ButtonEvent : uint8_t {
    NONE = 0,
    SINGLE_CLICK,   // 1x tekan: mute alarm aktif, atau ganti halaman OLED
    DOUBLE_CLICK,   // 2x tekan: Play/Pause (BLE HID)
    TRIPLE_CLICK,   // 3x tekan: Next Track (BLE HID)
    LONG_HOLD_5S    // Tahan >= 5 detik (setelah boot selesai): mode WebConfig
};

inline const char* buttonEventToString(ButtonEvent ev) {
    switch (ev) {
        case ButtonEvent::SINGLE_CLICK: return "1X_CLICK";
        case ButtonEvent::DOUBLE_CLICK: return "2X_CLICK";
        case ButtonEvent::TRIPLE_CLICK: return "3X_CLICK";
        case ButtonEvent::LONG_HOLD_5S: return "HOLD_5S";
        default:                        return "NONE";
    }
}

// ============================================================================
// ButtonStateMachine — Mesin State Murni Sensor Sentuh TTP223 (Aktif HIGH)
// - Mengabaikan sentuhan selama kalibrasi awal boot (BUTTON_BOOT_IGNORE_MS)
// - Menolak sentuhan yang sudah tertahan sejak boot sampai dilepas bersih
// - Mengukur durasi tahan aktual (ms) untuk uji auto-release TTP223
// ============================================================================
class ButtonStateMachine {
public:
    void begin(uint32_t nowMs, bool rawActiveHigh = false);
    ButtonEvent update(uint32_t nowMs, bool rawActiveHigh);

    bool     isPressed() const { return stablePressed_; }
    bool     tookPressEdge() const { return pressEdge_; }
    bool     tookReleaseEdge() const { return releaseEdge_; }
    uint32_t lastHoldDurationMs() const { return lastHoldMs_; }
    uint32_t maxHoldDurationMs() const { return maxHoldMs_; }
    uint32_t currentHoldDurationMs(uint32_t nowMs) const {
        return stablePressed_ ? (nowMs - pressStartMs_) : 0UL;
    }

private:
    uint32_t bootStartMs_        = 0;
    bool     bootGuardDone_      = false;
    bool     waitingBootRelease_ = false;

    bool     rawLast_            = false;
    bool     stablePressed_      = false;
    uint32_t lastRawChangeMs_    = 0;
    uint32_t pressStartMs_       = 0;
    uint32_t lastReleaseMs_      = 0;

    uint8_t  clickCount_         = 0;
    bool     longHoldFired_      = false;

    bool     pressEdge_          = false;
    bool     releaseEdge_        = false;
    uint32_t lastHoldMs_         = 0;
    uint32_t maxHoldMs_          = 0;
};

// ============================================================================
// UiCycleLogic — Siklus Halaman, Detak Jam Lokal (millis), & Auto-Dim OLED
// ============================================================================
namespace UiCycleLogic {

DisplayPage nextDisplayPage(DisplayPage current, bool navActive = false);

// Memajukan jam HH:MM:SS tiap 1000 ms setelah disinkronkan
void tickLocalClock(SystemState& state);

// Menentukan apakah layar OLED harus diredupkan berdasarkan jam (18:00 - 05:59).
// Tetap terang apabila jam belum disinkronkan atau sedang ada alarm berbunyi.
bool shouldDimOled(const SystemState& state);

}  // namespace UiCycleLogic
