#pragma once

#include <Arduino.h>
#include <U8g2lib.h>
#include "Config.h"
#include "SystemState.h"

class DisplayManager {
public:
    DisplayManager();

    void begin(SystemState& state);
    void update(SystemState& state);
    void startBootAnimation(uint32_t nowMs);

private:
    void updateAutoDim(SystemState& state);
    bool isBootAnimActive(uint32_t nowMs) const;
    void renderBootAnimation(uint32_t elapsedMs);
    void drawToyotaEmblem(int16_t cx, int16_t cy, float scale);

    void renderEnginePage(const SystemState& state);
    void renderCabinPage(const SystemState& state);
    void renderClockSpeedTripPage(const SystemState& state);
    void renderMusicPage(const SystemState& state);
    void renderNavigationPage(const SystemState& state);
    void drawNavArrow(NavDirection dir);
    void renderAlertOverlay(const SystemState& state, AlarmId alarmToShow);
    void renderWebConfigOverlay(const SystemState& state);
    void drawScrollingLine(int16_t y, const char* text, uint32_t elapsedMs);
    void drawScrollingLineClipped(int16_t xLeft, int16_t xRight, int16_t y, const char* text, uint32_t elapsedMs);
    void renderSimBadge();

    // U8g2 Full Buffer (_F_) untuk SSD1306 128x32 I2C Hardware
    U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C u8g2_;
    uint32_t lastRefreshMs_       = 0;
    uint32_t bootAnimStartMs_     = 0;
    bool     bootAnimRunning_     = true;
    uint8_t  lastAppliedContrast_ = Config::OLED_CONTRAST_DAY;
};
