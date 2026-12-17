#include "DisplayManager.h"
#include "ButtonLogic.h"
#include <Wire.h>
#include <stdio.h>
#include <string.h>

DisplayManager::DisplayManager()
    : u8g2_(U8G2_R0, U8X8_PIN_NONE, Config::PIN_OLED_SCL, Config::PIN_OLED_SDA) {}

void DisplayManager::begin(SystemState& state) {
    Wire.begin(Config::PIN_OLED_SDA, Config::PIN_OLED_SCL);
    Wire.setClock(Config::OLED_I2C_CLOCK_HZ);

    u8g2_.setI2CAddress(Config::OLED_I2C_ADDR_7BIT << 1);
    u8g2_.begin();

    lastAppliedContrast_ = Config::OLED_CONTRAST_DAY;
    u8g2_.setContrast(lastAppliedContrast_);
    state.oledContrast   = lastAppliedContrast_;
    state.oledDimmed     = false;

    lastRefreshMs_ = 0;
    startBootAnimation(state.nowMs);
    update(state);
}

void DisplayManager::startBootAnimation(uint32_t nowMs) {
    bootAnimStartMs_ = nowMs;
    bootAnimRunning_ = true;
    lastRefreshMs_   = 0;
}

bool DisplayManager::isBootAnimActive(uint32_t nowMs) const {
    if (!bootAnimRunning_) {
        return false;
    }
    return ((uint32_t)(nowMs - bootAnimStartMs_) < Config::OLED_BOOT_ANIM_TOTAL_MS);
}

void DisplayManager::updateAutoDim(SystemState& state) {
    // Selama animasi booting Toyota berlangsung, tampilkan dengan kontras terang penuh
    const bool    inBoot   = isBootAnimActive(state.nowMs);
    const bool    wantDim  = !inBoot && UiCycleLogic::shouldDimOled(state);
    const uint8_t contrast = wantDim ? Config::OLED_CONTRAST_NIGHT : Config::OLED_CONTRAST_DAY;

    state.oledDimmed   = wantDim;
    state.oledContrast = contrast;

    if (contrast != lastAppliedContrast_) {
        lastAppliedContrast_ = contrast;
        u8g2_.setContrast(contrast);
    }
}

void DisplayManager::update(SystemState& state) {
    if (state.replayBootAnim) {
        state.replayBootAnim = false;
        startBootAnimation(state.nowMs);
    }

    const bool bootActive = isBootAnimActive(state.nowMs);
    if (bootAnimRunning_ && !bootActive) {
        bootAnimRunning_ = false;
    }

    const uint32_t intervalMs = bootActive
                                  ? Config::OLED_BOOT_FRAME_MS
                                  : Config::OLED_REFRESH_INTERVAL_MS;

    if ((uint32_t)(state.nowMs - lastRefreshMs_) < intervalMs && lastRefreshMs_ != 0) {
        return;
    }
    lastRefreshMs_ = state.nowMs;

    updateAutoDim(state);
    u8g2_.clearBuffer();

    // Prioritas 0: Animasi Booting Logo TOYOTA (kecuali terjadi darurat OVERHEAT)
    if (bootActive && state.soundingAlarm != AlarmId::OVERHEAT) {
        renderBootAnimation(state.nowMs - bootAnimStartMs_);
        u8g2_.sendBuffer();
        return;
    }

    // 1. Alert yang sedang berbunyi SELALU mengambil alih layar penuh
    if (state.soundingAlarm != AlarmId::NONE) {
        renderAlertOverlay(state, state.soundingAlarm);
    }
    // 2. Layar mode WebConfig (dipicu tahan 5 detik pasca-boot)
    else if (state.webConfigActive) {
        renderWebConfigOverlay(state);
    }
    // 3. Meski sudah di-mute, halaman Suhu Mesin TIDAK BOLEH pernah menampilkan COLD saat SENSOR_ERR
    else if (state.currentPage == DisplayPage::ENGINE_TEMP &&
             (state.engineStatus == EngineTempStatus::SENSOR_ERR || !state.engineTempValid)) {
        renderAlertOverlay(state, AlarmId::SENSOR_ERR);
    } else {
        switch (state.currentPage) {
            case DisplayPage::CABIN:
                renderCabinPage(state);
                break;
            case DisplayPage::CLOCK_SPEED_TRIP:
                renderClockSpeedTripPage(state);
                break;
            case DisplayPage::MUSIC:
                renderMusicPage(state);
                break;
            case DisplayPage::NAVIGATION:
                renderNavigationPage(state);
                break;
            case DisplayPage::ENGINE_TEMP:
            default:
                renderEnginePage(state);
                break;
        }
    }

    u8g2_.sendBuffer();
}

void DisplayManager::drawToyotaEmblem(int16_t cx, int16_t cy, float scale) {
    if (scale < 0.15f) {
        scale = 0.15f;
    }
    if (scale > 1.0f) {
        scale = 1.0f;
    }

    u8g2_.setDrawColor(1);

    // 1. Oval Luar Utama (proporsi emblem Toyota 21x13 px -> diameter 43x27 px)
    int16_t rxOut = static_cast<int16_t>(21.0f * scale + 0.5f);
    int16_t ryOut = static_cast<int16_t>(13.0f * scale + 0.5f);
    if (rxOut < 3) rxOut = 3;
    if (ryOut < 2) ryOut = 2;

    u8g2_.drawEllipse(cx, cy, rxOut, ryOut, U8G2_DRAW_ALL);
    if (rxOut > 4 && ryOut > 3) {
        u8g2_.drawEllipse(cx, cy, rxOut - 1, ryOut - 1, U8G2_DRAW_ALL);
    }
    if (scale > 0.75f && rxOut > 6) {
        // Tebalkan sedikit ujung kiri-kanan oval luar khas emblem krom Toyota
        u8g2_.drawEllipse(cx, cy, rxOut - 2, ryOut - 1, U8G2_DRAW_ALL);
    }

    // 2. Oval Vertikal Tengah (batang vertikal huruf 'T')
    if (scale > 0.30f) {
        float vScale = (scale - 0.30f) / 0.70f;
        if (vScale > 1.0f) vScale = 1.0f;

        int16_t rxV = static_cast<int16_t>(6.0f * vScale + 0.5f);
        int16_t ryV = static_cast<int16_t>(12.0f * vScale + 0.5f);
        if (rxV < 1) rxV = 1;
        if (ryV < 2) ryV = 2;

        u8g2_.drawEllipse(cx, cy, rxV, ryV, U8G2_DRAW_ALL);
        if (rxV >= 3 && ryV >= 4) {
            u8g2_.drawEllipse(cx, cy, rxV - 1, ryV - 1, U8G2_DRAW_ALL);
        }
    }

    // 3. Oval Horizontal Atas (palang atas huruf 'T', menyentuh bibir atas oval luar)
    if (scale > 0.48f) {
        float hScale = (scale - 0.48f) / 0.52f;
        if (hScale > 1.0f) hScale = 1.0f;

        const int16_t cyTop = cy - static_cast<int16_t>(6.0f * hScale + 0.5f);
        int16_t rxH = static_cast<int16_t>(14.0f * hScale + 0.5f);
        int16_t ryH = static_cast<int16_t>(5.0f * hScale + 0.5f);
        if (rxH < 2) rxH = 2;
        if (ryH < 1) ryH = 1;

        u8g2_.drawEllipse(cx, cyTop, rxH, ryH, U8G2_DRAW_ALL);
        if (rxH >= 4 && ryH >= 3) {
            u8g2_.drawEllipse(cx, cyTop, rxH - 1, ryH - 1, U8G2_DRAW_ALL);
        }
    }
}

void DisplayManager::renderBootAnimation(uint32_t elapsedMs) {
    u8g2_.setDrawColor(1);

    // Fase 1 (0 .. 650 ms): Garis cakrawala + Emblem 3-Oval Toyota mengembang di tengah layar (x=64, y=15)
    if (elapsedMs < 650UL) {
        const float t = static_cast<float>(elapsedMs) / 650.0f;
        const float inv = 1.0f - t;
        const float easeOut = 1.0f - (inv * inv * inv);

        // Kilatan garis horizontal kiri-kanan saat logo muncul
        if (elapsedMs < 480UL) {
            const int16_t wing = static_cast<int16_t>(easeOut * 58.0f);
            if (wing > 22) {
                u8g2_.drawHLine(64 - wing, 15, wing - 21);
                u8g2_.drawHLine(64 + 22, 15, wing - 21);
            }
        }

        drawToyotaEmblem(64, 15, 0.22f + (0.78f * easeOut));
        return;
    }

    // Fase 2 (650 .. 1150 ms): Emblem Toyota meluncur halus dari tengah (x=64) ke posisi kiri (x=24)
    if (elapsedMs < 1150UL) {
        const float t = static_cast<float>(elapsedMs - 650UL) / 500.0f;
        // Smoothstep ease-in-out
        const float smooth = t * t * (3.0f - 2.0f * t);
        const int16_t cx = static_cast<int16_t>(64.0f - (40.0f * smooth) + 0.5f);
        drawToyotaEmblem(cx, 15, 1.0f);
        return;
    }

    // Fase 3 & 4 (1150 .. 2500 ms): Emblem terkunci di kiri (x=24) + Wipe teks "TOYOTA" & sweep gauge
    drawToyotaEmblem(24, 15, 1.0f);

    float reveal = 1.0f;
    if (elapsedMs < 1850UL) {
        reveal = static_cast<float>(elapsedMs - 1150UL) / 700.0f;
        if (reveal > 1.0f) reveal = 1.0f;
    }

    const int16_t clipRight = static_cast<int16_t>(50.0f + (77.0f * reveal));
    u8g2_.setClipWindow(50, 0, clipRight, 31);

    u8g2_.setFont(u8g2_font_9x15B_tf);
    u8g2_.drawStr(53, 14, "TOYOTA");

    u8g2_.setFont(u8g2_font_5x7_tf);
    u8g2_.drawStr(54, 23, "AVANZA 2012");

    u8g2_.setMaxClipWindow();

    // Bar self-check di bawah teks (menyapu penuh layaknya jarum speedometer OEM)
    u8g2_.drawFrame(53, 26, 70, 4);
    const int16_t barW = static_cast<int16_t>(68.0f * reveal + 0.5f);
    if (barW > 0) {
        u8g2_.drawBox(54, 27, barW, 2);
    }
}

void DisplayManager::renderSimBadge() {
    u8g2_.setDrawColor(1);
    u8g2_.drawBox(102, 23, 26, 9);
    u8g2_.setDrawColor(0);
    u8g2_.setFont(u8g2_font_5x7_tf);
    u8g2_.drawStr(106, 30, "SIM");
    u8g2_.setDrawColor(1);
}

void DisplayManager::renderWebConfigOverlay(const SystemState& state) {
    (void)state;
    u8g2_.setDrawColor(1);
    u8g2_.drawFrame(0, 0, 128, 32);
    u8g2_.drawBox(0, 0, 128, 11);

    u8g2_.setDrawColor(0);
    u8g2_.setFont(u8g2_font_5x7_tf);
    u8g2_.drawStr(9, 8, "AP: AvanzaMID-Config");

    u8g2_.setDrawColor(1);
    u8g2_.drawStr(6, 20, "PW: avanza2012");
    u8g2_.drawStr(6, 29, "IP: 192.168.4.1 (5D=X)");
}

void DisplayManager::renderAlertOverlay(const SystemState& state, AlarmId alarmToShow) {
    const char* title = "PERINGATAN";
    char detail[28]   = "";
    bool flashHeader  = false;

    switch (alarmToShow) {
        case AlarmId::OVERHEAT:
            title       = "!! OVERHEAT !!";
            flashHeader = (state.soundingAlarm != AlarmId::NONE);
            snprintf(detail, sizeof(detail), "SUHU %.1fC - MENEPI!", state.engineTempFilteredC);
            break;

        case AlarmId::WARNING:
            title       = "! SUHU PANAS !";
            flashHeader = (state.soundingAlarm != AlarmId::NONE);
            snprintf(detail, sizeof(detail), "SUHU MESIN: %.1f C", state.engineTempFilteredC);
            break;

        case AlarmId::TEMP_RISE:
            title       = "! NAIK CEPAT !";
            flashHeader = (state.soundingAlarm != AlarmId::NONE);
            snprintf(detail, sizeof(detail), "%.1fC (+%.0fC/MNT)",
                     state.engineTempFilteredC, state.engineRiseRateCPerMin);
            break;

        case AlarmId::SENSOR_ERR:
            title       = "SENSOR ERR";
            flashHeader = (state.soundingAlarm != AlarmId::NONE);
            if (state.ntcFault == NtcFaultType::PROBE_OPEN) {
                snprintf(detail, sizeof(detail), "%s",
                         state.alarmMuted ? "OPEN [MUTE]" : "PROBE PUTUS (OPEN)");
            } else if (state.ntcFault == NtcFaultType::PROBE_SHORT) {
                snprintf(detail, sizeof(detail), "%s",
                         state.alarmMuted ? "SHORT [MUTE]" : "PROBE SHORT GND");
            } else {
                snprintf(detail, sizeof(detail), "%s",
                         state.alarmMuted ? "CEK NTC [MUTE]" : "CEK SENSOR NTC");
            }
            break;

        case AlarmId::LOW_BATT:
            title = "! AKI RENDAH !";
            snprintf(detail, sizeof(detail), "TEGANGAN: %.1f V", state.batteryVoltageV);
            break;

        case AlarmId::FATIGUE:
            title = "ISTIRAHAT 2 JAM";
            snprintf(detail, sizeof(detail), "SUDAH 2 JAM JALAN");
            break;

        case AlarmId::OIL:
            title = "WAKTU GANTI OLI";
            snprintf(detail, sizeof(detail), "JARAK: %.0f KM", state.oilDistanceMeters / 1000.0f);
            break;

        case AlarmId::NONE:
        default:
            break;
    }

    u8g2_.setDrawColor(1);
    u8g2_.drawFrame(0, 0, 128, 32);

    const bool invertTop = !flashHeader || (((state.nowMs / 400UL) % 2UL) == 0UL);
    if (invertTop) {
        u8g2_.drawBox(0, 0, 128, 16);
        u8g2_.setDrawColor(0);
    } else {
        u8g2_.drawHLine(0, 15, 128);
        u8g2_.setDrawColor(1);
    }

    u8g2_.setFont(u8g2_font_7x13B_tf);
    const int16_t titleW = u8g2_.getStrWidth(title);
    const int16_t titleX = (titleW < 124) ? ((128 - titleW) / 2) : 2;
    u8g2_.drawStr(titleX, 13, title);

    u8g2_.setDrawColor(1);
    u8g2_.setFont(u8g2_font_5x7_tf);
    u8g2_.drawStr(4, 28, detail);

    if (state.simMode != SimEngineMode::OFF || state.simOilActive) {
        renderSimBadge();
    }
}

void DisplayManager::renderEnginePage(const SystemState& state) {
    char tempBuf[12];
    if (state.engineTempFilteredC >= 100.0f || state.engineTempFilteredC <= -10.0f) {
        snprintf(tempBuf, sizeof(tempBuf), "%.0f", state.engineTempFilteredC);
    } else {
        snprintf(tempBuf, sizeof(tempBuf), "%.1f", state.engineTempFilteredC);
    }

    u8g2_.setDrawColor(1);
    u8g2_.setFont(u8g2_font_logisoso22_tn);
    u8g2_.drawStr(0, 27, tempBuf);
    const int16_t numWidth = u8g2_.getStrWidth(tempBuf);

    u8g2_.drawCircle(numWidth + 4, 8, 2, U8G2_DRAW_ALL);
    u8g2_.setFont(u8g2_font_6x12_tf);
    u8g2_.drawStr(numWidth + 8, 15, "C");

    const char* statusStr = engineStatusToString(state.engineStatus);
    const bool isUrgent = (state.engineStatus == EngineTempStatus::WARNING ||
                           state.engineStatus == EngineTempStatus::OVERHEAT ||
                           state.rapidTempRiseActive);

    u8g2_.setFont(u8g2_font_6x10_tf);
    const int16_t badgeW = 54;
    const int16_t badgeX = 128 - badgeW;

    if (isUrgent) {
        u8g2_.drawBox(badgeX, 0, badgeW, 13);
        u8g2_.setDrawColor(0);
    } else {
        u8g2_.drawFrame(badgeX, 0, badgeW, 13);
        u8g2_.setDrawColor(1);
    }

    const int16_t textW = u8g2_.getStrWidth(statusStr);
    const int16_t textX = badgeX + ((badgeW - textW) / 2);
    u8g2_.drawStr(textX > badgeX ? textX : badgeX + 1, 10, statusStr);
    u8g2_.setDrawColor(1);

    u8g2_.setFont(u8g2_font_5x7_tf);
    if (state.alarmMuted) {
        u8g2_.drawStr(badgeX, 21, "[ALARM MUTE]");
    } else if (state.rapidTempRiseActive) {
        u8g2_.drawStr(badgeX, 21, "NAIK CEPAT!");
    } else if (state.maxEngineTempC > -50.0f) {
        char maxBuf[16];
        snprintf(maxBuf, sizeof(maxBuf), "PK:%.0fC", state.maxEngineTempC);
        u8g2_.drawStr(badgeX, 21, maxBuf);
    }

    if (state.simMode != SimEngineMode::OFF) {
        renderSimBadge();
    } else {
        u8g2_.drawStr(badgeX, 30, state.oledDimmed ? "MESIN [DIM]" : "MESIN");
    }
}

void DisplayManager::renderCabinPage(const SystemState& state) {
    u8g2_.setDrawColor(1);
    u8g2_.setFont(u8g2_font_5x7_tf);
    u8g2_.drawStr(0, 7, "KABIN");
    if (state.alarmMuted) {
        u8g2_.drawStr(98, 7, "[MUTE]");
    }
    u8g2_.drawHLine(0, 9, 128);

    if (!state.cabinValid) {
        u8g2_.setFont(u8g2_font_6x12_tf);
        u8g2_.drawStr(8, 25, "DHT22: MENUNGGU/--");
        if (state.simCabinEnabled) {
            renderSimBadge();
        }
        return;
    }

    char rhBuf[16];
    snprintf(rhBuf, sizeof(rhBuf), "RH:%.0f%%", state.cabinHumidityRh);
    u8g2_.drawStr(42, 7, rhBuf);

    char tBuf[16];
    snprintf(tBuf, sizeof(tBuf), "%.1fC", state.cabinTempC);
    u8g2_.setFont(u8g2_font_9x15B_tf);
    u8g2_.drawStr(0, 28, tBuf);

    char dpBuf[20];
    snprintf(dpBuf, sizeof(dpBuf), "DP:%.1fC", state.cabinDewPointC);
    u8g2_.setFont(u8g2_font_6x10_tf);
    u8g2_.drawStr(52, 22, dpBuf);

    if (state.simCabinEnabled) {
        renderSimBadge();
    }
}

void DisplayManager::renderClockSpeedTripPage(const SystemState& state) {
    u8g2_.setDrawColor(1);

    char clockBuf[8];
    if (!state.timeSynced) {
        strcpy(clockBuf, "--:--");
    } else {
        snprintf(clockBuf, sizeof(clockBuf), "%02u:%02u",
                 static_cast<unsigned>(state.clockHour),
                 static_cast<unsigned>(state.clockMinute));
    }

    u8g2_.setFont(u8g2_font_9x15B_tf);
    u8g2_.drawStr(1, 13, clockBuf);

    if (state.timeSynced && ((state.clockSecond % 2U) == 1U)) {
        u8g2_.drawBox(54, 4, 2, 2);
    }
    if (state.oledDimmed) {
        u8g2_.setFont(u8g2_font_5x7_tf);
        u8g2_.drawStr(53, 14, "D");
    }

    u8g2_.drawHLine(0, 17, 60);

    const float tripKm = state.tripMeters / 1000.0f;
    char tripBuf[16];
    if (tripKm >= 100.0f) {
        snprintf(tripBuf, sizeof(tripBuf), "TR:%.0fkm", tripKm);
    } else {
        snprintf(tripBuf, sizeof(tripBuf), "TR:%.1fkm", tripKm);
    }
    u8g2_.setFont(u8g2_font_6x10_tf);
    u8g2_.drawStr(1, 29, tripBuf);

    u8g2_.drawVLine(62, 0, 32);

    uint32_t spdInt = (state.speedKmh > 0.0f)
                        ? static_cast<uint32_t>(state.speedKmh + 0.5f)
                        : 0UL;
    if (spdInt > 999UL) {
        spdInt = 999UL;
    }

    char spdBuf[8];
    snprintf(spdBuf, sizeof(spdBuf), "%lu", static_cast<unsigned long>(spdInt));

    u8g2_.setFont(u8g2_font_logisoso22_tn);
    u8g2_.drawStr(66, 27, spdBuf);
    const int16_t spdW = u8g2_.getStrWidth(spdBuf);

    u8g2_.setFont(u8g2_font_5x7_tf);
    const int16_t unitX = 66 + spdW + 3;
    if (unitX <= 116) {
        u8g2_.drawStr(unitX, 13, "km");
        u8g2_.drawStr(unitX, 22, "/h");
    }
}

void DisplayManager::drawScrollingLine(int16_t y, const char* text, uint32_t elapsedMs) {
    drawScrollingLineClipped(2, 126, y, text, elapsedMs);
}

void DisplayManager::drawScrollingLineClipped(
    int16_t xLeft,
    int16_t xRight,
    int16_t y,
    const char* text,
    uint32_t elapsedMs
) {
    const int16_t availW = xRight - xLeft;
    const int16_t textW  = u8g2_.getStrWidth(text);

    if (textW <= availW) {
        u8g2_.drawStr(xLeft, y, text);
        return;
    }

    const uint32_t overflowPx  = static_cast<uint32_t>(textW - availW);
    const uint32_t startHoldMs = 1200UL;
    const uint32_t scrollMs    = overflowPx * 40UL;
    const uint32_t endHoldMs   = 1000UL;
    const uint32_t cycleMs     = startHoldMs + scrollMs + endHoldMs;
    const uint32_t phaseMs     = elapsedMs % cycleMs;

    int16_t offsetPx = 0;
    if (phaseMs < startHoldMs) {
        offsetPx = 0;
    } else if (phaseMs < (startHoldMs + scrollMs)) {
        offsetPx = static_cast<int16_t>((phaseMs - startHoldMs) / 40UL);
    } else {
        offsetPx = static_cast<int16_t>(overflowPx);
    }

    u8g2_.setClipWindow(xLeft, 0, xRight, 31);
    u8g2_.drawStr(xLeft - offsetPx, y, text);
    u8g2_.setMaxClipWindow();
}

void DisplayManager::renderMusicPage(const SystemState& state) {
    u8g2_.setDrawColor(1);

    if (state.musicTitle[0] == '\0' && state.musicArtist[0] == '\0') {
        u8g2_.setFont(u8g2_font_5x7_tf);
        u8g2_.drawStr(0, 7, "MUSIK");
        u8g2_.drawStr(96, 7, state.bleConnected ? "BLE:OK" : "BLE:--");
        u8g2_.drawHLine(0, 9, 128);

        u8g2_.setFont(u8g2_font_6x10_tf);
        u8g2_.drawStr(20, 24, "BELUM ADA LAGU");
        return;
    }

    const uint32_t elapsed = state.nowMs - state.musicUpdatedMs;
    const char* titleStr   = (state.musicTitle[0] != '\0') ? state.musicTitle : "(Tanpa Judul)";
    const char* artistStr  = (state.musicArtist[0] != '\0') ? state.musicArtist : "-";

    u8g2_.setFont(u8g2_font_7x13B_tf);
    drawScrollingLine(12, titleStr, elapsed);

    u8g2_.drawHLine(0, 15, 128);

    u8g2_.setFont(u8g2_font_6x10_tf);
    drawScrollingLine(28, artistStr, elapsed);
}

void DisplayManager::drawNavArrow(NavDirection dir) {
    u8g2_.setDrawColor(1);

    switch (dir) {
        case NavDirection::LEFT:
            u8g2_.drawBox(19, 11, 4, 19);
            u8g2_.drawBox(10, 11, 13, 4);
            u8g2_.drawTriangle(2, 12, 11, 5, 11, 20);
            break;

        case NavDirection::RIGHT:
            u8g2_.drawBox(7, 11, 4, 19);
            u8g2_.drawBox(7, 11, 13, 4);
            u8g2_.drawTriangle(27, 12, 18, 5, 18, 20);
            break;

        case NavDirection::SLIGHT_LEFT:
            u8g2_.drawBox(17, 18, 4, 12);
            for (int16_t dx = -1; dx <= 2; ++dx) {
                u8g2_.drawLine(18 + dx, 19, 8 + dx, 9);
            }
            u8g2_.drawTriangle(4, 4, 15, 5, 5, 15);
            break;

        case NavDirection::SLIGHT_RIGHT:
            u8g2_.drawBox(9, 18, 4, 12);
            for (int16_t dx = -1; dx <= 2; ++dx) {
                u8g2_.drawLine(10 + dx, 19, 20 + dx, 9);
            }
            u8g2_.drawTriangle(25, 4, 14, 5, 24, 15);
            break;

        case NavDirection::SHARP_LEFT:
            u8g2_.drawBox(20, 4, 4, 25);
            for (int16_t dx = -1; dx <= 2; ++dx) {
                u8g2_.drawLine(21 + dx, 6, 7 + dx, 20);
            }
            u8g2_.drawTriangle(3, 24, 4, 13, 14, 23);
            break;

        case NavDirection::SHARP_RIGHT:
            u8g2_.drawBox(6, 4, 4, 25);
            for (int16_t dx = -1; dx <= 2; ++dx) {
                u8g2_.drawLine(8 + dx, 6, 22 + dx, 20);
            }
            u8g2_.drawTriangle(26, 24, 25, 13, 15, 23);
            break;

        case NavDirection::UTURN:
            u8g2_.drawBox(20, 6, 4, 24);
            u8g2_.drawBox(9, 3, 13, 4);
            u8g2_.drawBox(7, 6, 4, 13);
            u8g2_.drawTriangle(8, 27, 2, 18, 15, 18);
            break;

        case NavDirection::ROUNDABOUT:
            u8g2_.drawCircle(15, 14, 9);
            u8g2_.drawCircle(15, 14, 8);
            u8g2_.drawCircle(15, 14, 7);
            u8g2_.drawBox(14, 23, 3, 7);
            u8g2_.drawTriangle(3, 8, 9, 3, 10, 12);
            break;

        case NavDirection::MERGE:
            u8g2_.drawBox(16, 10, 4, 20);
            u8g2_.drawTriangle(17, 2, 10, 11, 25, 11);
            for (int16_t dx = -1; dx <= 1; ++dx) {
                u8g2_.drawLine(5 + dx, 27, 16 + dx, 17);
            }
            break;

        case NavDirection::ARRIVE:
            u8g2_.drawDisc(15, 10, 7);
            u8g2_.drawTriangle(8, 13, 22, 13, 15, 28);
            u8g2_.setDrawColor(0);
            u8g2_.drawDisc(15, 10, 3);
            u8g2_.setDrawColor(1);
            break;

        case NavDirection::STRAIGHT:
        case NavDirection::OFF:
        default:
            u8g2_.drawBox(13, 10, 5, 20);
            u8g2_.drawTriangle(15, 1, 6, 12, 24, 12);
            break;
    }
}

void DisplayManager::renderNavigationPage(const SystemState& state) {
    u8g2_.setDrawColor(1);

    if (!state.navActive || state.navDirection == NavDirection::OFF) {
        u8g2_.setFont(u8g2_font_5x7_tf);
        u8g2_.drawStr(0, 7, "NAVIGASI");
        u8g2_.drawStr(96, 7, state.bleConnected ? "BLE:OK" : "BLE:--");
        u8g2_.drawHLine(0, 9, 128);

        u8g2_.setFont(u8g2_font_6x10_tf);
        u8g2_.drawStr(16, 24, "BELUM ADA RUTE");
        return;
    }

    // Kolom kiri (0..30): ikon panah manuver besar
    drawNavArrow(state.navDirection);
    u8g2_.drawVLine(32, 0, 32);

    // Baris kanan-atas: jarak besar + ETA opsional di pojok kanan
    const char* distStr = (state.navDistance[0] != '\0')
                            ? state.navDistance
                            : navDirectionToToken(state.navDirection);
    u8g2_.setFont(u8g2_font_7x13B_tf);
    u8g2_.drawStr(36, 12, distStr);
    const int16_t distRightX = 36 + u8g2_.getStrWidth(distStr);

    if (state.navEta[0] != '\0') {
        u8g2_.setFont(u8g2_font_5x7_tf);
        const int16_t etaW = u8g2_.getStrWidth(state.navEta);
        const int16_t etaX = 127 - etaW;
        if (etaX > (distRightX + 4)) {
            u8g2_.drawStr(etaX, 10, state.navEta);
        }
    }

    u8g2_.drawHLine(33, 15, 95);

    // Baris kanan-bawah: nama jalan / instruksi (auto-scroll di dalam kolom kanan)
    const char* streetStr = (state.navStreet[0] != '\0') ? state.navStreet : "Ikuti rute";
    const uint32_t elapsed = state.nowMs - state.navUpdatedMs;
    u8g2_.setFont(u8g2_font_6x10_tf);
    drawScrollingLineClipped(36, 127, 28, streetStr, elapsed);
}
