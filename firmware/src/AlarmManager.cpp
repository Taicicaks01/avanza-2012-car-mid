#include "AlarmManager.h"

void AlarmManager::begin(SystemState& state) {
    // Konfigurasi PWM LEDC ESP32-C3 (API Arduino-ESP32 v3.x) pada ~4 kHz untuk TDK PS1240
    ledcReady_ = ledcAttach(
        Config::PIN_BUZZER,
        Config::BUZZER_FREQ_HZ,
        Config::BUZZER_LEDC_RES_BITS
    );
    if (ledcReady_) {
        ledcWrite(Config::PIN_BUZZER, Config::BUZZER_DUTY_OFF);
    }
    lastHwToneOn_ = false;

    controller_.begin(state);
    applyHardwareTone(state.buzzerToneOn);
}

void AlarmManager::update(SystemState& state) {
    controller_.update(state);
    applyHardwareTone(state.buzzerToneOn);
}

bool AlarmManager::muteIfSounding(SystemState& state) {
    const bool muted = controller_.muteIfSounding(state);
    applyHardwareTone(state.buzzerToneOn);
    return muted;
}

void AlarmManager::triggerSelfTest(SystemState& state) {
    controller_.triggerSelfTest(state);
    applyHardwareTone(state.buzzerToneOn);
}

void AlarmManager::onSimulationReset(SystemState& state) {
    controller_.resetMutes(state);
    applyHardwareTone(state.buzzerToneOn);
}

void AlarmManager::applyHardwareTone(bool toneOn) {
    if (!ledcReady_ || toneOn == lastHwToneOn_) {
        return;
    }
    lastHwToneOn_ = toneOn;
    ledcWrite(
        Config::PIN_BUZZER,
        toneOn ? Config::BUZZER_DUTY_ON : Config::BUZZER_DUTY_OFF
    );
}
