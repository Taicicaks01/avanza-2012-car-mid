#include "ButtonHandler.h"

void ButtonHandler::begin(SystemState& state) {
    // TTP223 mengeluarkan logika aktif HIGH (3.3V saat disentuh, 0V saat lepas)
    pinMode(Config::PIN_BUTTON, INPUT);
    const bool rawHigh = (digitalRead(Config::PIN_BUTTON) == HIGH);
    fsm_.begin(state.nowMs, rawHigh);
    state.buttonPressed = false;
}

void ButtonHandler::update(SystemState& state, AlarmManager& alarm) {
    const bool rawHigh = (digitalRead(Config::PIN_BUTTON) == HIGH);
    const ButtonEvent ev = fsm_.update(state.nowMs, rawHigh);

    state.buttonPressed       = fsm_.isPressed();
    state.lastTouchDurationMs = fsm_.lastHoldDurationMs();
    state.maxTouchDurationMs  = fsm_.maxHoldDurationMs();

    // Log durasi sentuh aktual untuk membantu pengujian auto-release TTP223 di perangkat
    if (fsm_.tookPressEdge()) {
        Serial.println(F("[BTN] TTP223 disentuh (HIGH)"));
    }
    if (fsm_.tookReleaseEdge()) {
        Serial.printf("[BTN] TTP223 dilepas (LOW) | Durasi tahan: %lu ms (Maks: %lu ms)\n",
                      static_cast<unsigned long>(state.lastTouchDurationMs),
                      static_cast<unsigned long>(state.maxTouchDurationMs));
    }

    if (ev != ButtonEvent::NONE) {
        dispatchEvent(ev, state, alarm);
    }
}

void ButtonHandler::dispatchEvent(ButtonEvent ev, SystemState& state, AlarmManager& alarm) {
    switch (ev) {
        case ButtonEvent::SINGLE_CLICK:
            // 1x tekan: saat alarm berbunyi = mute, selain itu = ganti halaman
            if (state.soundingAlarm != AlarmId::NONE) {
                const AlarmId prev = state.soundingAlarm;
                alarm.muteIfSounding(state);
                Serial.printf("[BTN] 1x Tekan -> Mute Alarm '%s'\n", alarmIdToString(prev));
            } else if (state.webConfigActive) {
                Serial.println(F("[BTN] 1x Tekan diabaikan (Mode WebConfig sedang aktif)"));
            } else {
                state.currentPage = UiCycleLogic::nextDisplayPage(state.currentPage, state.navActive);
                Serial.printf("[BTN] 1x Tekan -> Ganti Halaman OLED ke %s\n",
                              displayPageToString(state.currentPage));
            }
            break;

        case ButtonEvent::DOUBLE_CLICK:
            // 2x tekan: Play/Pause (BLE HID pada Tahap 4)
            state.pendingHidAction = HidMediaAction::PLAY_PAUSE;
            Serial.println(F("[BTN] 2x Tekan -> Play/Pause (antrean BLE HID)"));
            break;

        case ButtonEvent::TRIPLE_CLICK:
            // 3x tekan: Next Track (BLE HID pada Tahap 4)
            state.pendingHidAction = HidMediaAction::NEXT_TRACK;
            Serial.println(F("[BTN] 3x Tekan -> Next Track (antrean BLE HID)"));
            break;

        case ButtonEvent::LONG_HOLD_5S:
            // Tahan 5 detik pasca-boot: aktif/nonaktifkan mode WebConfig (diimplementasikan penuh Tahap 5)
            state.webConfigRequested = true;
            state.webConfigActive    = !state.webConfigActive;
            alarm.triggerSelfTest(state);
            Serial.printf("[BTN] Tahan 5 Detik -> Mode WebConfig %s (implementasi AP Wi-Fi pada Tahap 5)\n",
                          state.webConfigActive ? "AKTIF" : "NONAKTIF");
            break;

        case ButtonEvent::NONE:
        default:
            break;
    }
}
