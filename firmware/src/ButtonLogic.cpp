#include "ButtonLogic.h"

void ButtonStateMachine::begin(uint32_t nowMs, bool rawActiveHigh) {
    bootStartMs_        = nowMs;
    bootGuardDone_      = false;
    waitingBootRelease_ = false;

    rawLast_            = rawActiveHigh;
    stablePressed_      = false;
    lastRawChangeMs_    = nowMs;
    pressStartMs_       = nowMs;
    lastReleaseMs_      = nowMs;

    clickCount_         = 0;
    longHoldFired_      = false;

    pressEdge_          = false;
    releaseEdge_        = false;
    lastHoldMs_         = 0;
    maxHoldMs_          = 0;
}

ButtonEvent ButtonStateMachine::update(uint32_t nowMs, bool rawActiveHigh) {
    pressEdge_   = false;
    releaseEdge_ = false;

    // 1. Jendela kalibrasi diri TTP223 saat baru menyala: abaikan semua sentuhan saat boot
    if (!bootGuardDone_) {
        if ((uint32_t)(nowMs - bootStartMs_) < Config::BUTTON_BOOT_IGNORE_MS) {
            return ButtonEvent::NONE;
        }
        bootGuardDone_      = true;
        rawLast_            = rawActiveHigh;
        lastRawChangeMs_    = nowMs;
        stablePressed_      = false;
        // Jika pad sedang HIGH ketika masa boot berakhir, tunggu sampai dilepas bersih dulu
        waitingBootRelease_ = rawActiveHigh;
        if (waitingBootRelease_) {
            return ButtonEvent::NONE;
        }
    }

    if (waitingBootRelease_) {
        if (rawActiveHigh) {
            lastRawChangeMs_ = nowMs;
            return ButtonEvent::NONE;
        }
        if ((uint32_t)(nowMs - lastRawChangeMs_) >= Config::BUTTON_DEBOUNCE_MS) {
            waitingBootRelease_ = false;
            rawLast_            = false;
            stablePressed_      = false;
        }
        return ButtonEvent::NONE;
    }

    // 2. Filter debounce tepi sinyal TTP223
    if (rawActiveHigh != rawLast_) {
        rawLast_         = rawActiveHigh;
        lastRawChangeMs_ = nowMs;
    }

    if ((uint32_t)(nowMs - lastRawChangeMs_) >= Config::BUTTON_DEBOUNCE_MS &&
        stablePressed_ != rawLast_) {
        stablePressed_ = rawLast_;

        if (stablePressed_) {
            // Tepi naik (mulai disentuh)
            pressEdge_     = true;
            pressStartMs_  = lastRawChangeMs_;
            longHoldFired_ = false;
        } else {
            // Tepi turun (sentuhan lepas / auto-release TTP223)
            releaseEdge_          = true;
            const uint32_t holdMs = lastRawChangeMs_ - pressStartMs_;
            lastHoldMs_           = holdMs;
            if (holdMs > maxHoldMs_) {
                maxHoldMs_ = holdMs;
            }

            if (longHoldFired_) {
                longHoldFired_ = false;
                clickCount_    = 0;
            } else if (holdMs <= Config::BUTTON_MAX_TAP_MS) {
                if (clickCount_ < 3) {
                    ++clickCount_;
                }
                lastReleaseMs_ = nowMs;
            } else {
                // Tahan tanggung (1.5 dtk .. < 5 dtk) lalu dilepas: batalkan agar tidak salah klik
                clickCount_ = 0;
            }
        }
    }

    // 3. Deteksi tahan 5 detik pasca-boot (langsung aktif saat mencapai 5000 ms tanpa menunggu lepas)
    if (stablePressed_ && rawLast_ && !longHoldFired_) {
        if ((uint32_t)(nowMs - pressStartMs_) >= Config::BUTTON_LONG_HOLD_MS) {
            longHoldFired_ = true;
            clickCount_    = 0;
            return ButtonEvent::LONG_HOLD_5S;
        }
    }

    // 4. Resolusi multi-klik (1x / 2x / 3x) setelah jeda tenang pasca-lepas
    if (!stablePressed_ && !rawLast_ && clickCount_ > 0) {
        if ((uint32_t)(nowMs - lastReleaseMs_) >= Config::BUTTON_MULTICLICK_GAP_MS) {
            const uint8_t n = clickCount_;
            clickCount_     = 0;
            if (n == 1) {
                return ButtonEvent::SINGLE_CLICK;
            }
            if (n == 2) {
                return ButtonEvent::DOUBLE_CLICK;
            }
            return ButtonEvent::TRIPLE_CLICK;
        }
    }

    return ButtonEvent::NONE;
}

namespace UiCycleLogic {

DisplayPage nextDisplayPage(DisplayPage current, bool navActive) {
    // Saat tidak ada rute navigasi aktif, siklus tombol 1x hanya memutar 4 halaman utama (0..3)
    const uint8_t pageLimit = navActive
                                ? static_cast<uint8_t>(DisplayPage::COUNT)
                                : static_cast<uint8_t>(DisplayPage::NAVIGATION);
    const uint8_t curIdx    = static_cast<uint8_t>(current);
    if (curIdx >= pageLimit) {
        return DisplayPage::ENGINE_TEMP;
    }
    const uint8_t nextIdx = static_cast<uint8_t>((curIdx + 1U) % pageLimit);
    return static_cast<DisplayPage>(nextIdx);
}

void tickLocalClock(SystemState& state) {
    if (!state.timeSynced) {
        return;
    }

    while ((uint32_t)(state.nowMs - state.clockLastSyncTickMs) >= 1000UL) {
        state.clockLastSyncTickMs += 1000UL;
        ++state.clockSecond;
        if (state.clockSecond >= 60U) {
            state.clockSecond = 0U;
            ++state.clockMinute;
            if (state.clockMinute >= 60U) {
                state.clockMinute = 0U;
                state.clockHour   = static_cast<uint8_t>((state.clockHour + 1U) % 24U);
            }
        }
    }
}

bool shouldDimOled(const SystemState& state) {
    if (!state.timeSynced) {
        return false;
    }
    // Saat ada alarm aktif berbunyi, paksa layar terang penuh agar langsung terbaca
    if (state.soundingAlarm != AlarmId::NONE) {
        return false;
    }
    return (state.clockHour >= Config::OLED_DIM_START_HOUR) ||
           (state.clockHour < Config::OLED_DIM_END_HOUR);
}

}  // namespace UiCycleLogic
