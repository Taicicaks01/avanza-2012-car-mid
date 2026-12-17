#include "ProtocolParser.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ProtocolLineBuffer::reset() {
    len_          = 0;
    overflowing_  = false;
    clearOnNext_  = false;
    lastOverflow_ = false;
    buf_[0]       = '\0';
}

bool ProtocolLineBuffer::feedByte(char c, const char** outLine) {
    if (outLine != nullptr) {
        *outLine = nullptr;
    }

    if (clearOnNext_) {
        len_         = 0;
        buf_[0]      = '\0';
        clearOnNext_ = false;
    }

    // Abaikan '\r'
    if (c == '\r') {
        return false;
    }

    if (c == '\n') {
        if (overflowing_) {
            // Selesai membuang baris yang terlalu panjang
            overflowing_  = false;
            len_          = 0;
            buf_[0]       = '\0';
            lastOverflow_ = true;
            return false;
        }

        lastOverflow_ = false;
        if (len_ == 0) {
            return false;  // Baris kosong diabaikan
        }

        buf_[len_]   = '\0';
        clearOnNext_ = true;
        if (outLine != nullptr) {
            *outLine = buf_;
        }
        return true;
    }

    if (overflowing_) {
        return false;
    }

    if (len_ >= Config::PROTO_MAX_LINE_LEN) {
        // Baris melebihi batas protokol: buang hingga '\n' berikutnya
        overflowing_ = true;
        len_         = 0;
        buf_[0]      = '\0';
        return false;
    }

    buf_[len_++] = c;
    return false;
}

namespace ProtocolParser {

namespace {

bool parseTwoDigits(const char* p, uint8_t maxVal, uint8_t& outVal) {
    if (!isdigit(static_cast<unsigned char>(p[0])) ||
        !isdigit(static_cast<unsigned char>(p[1]))) {
        return false;
    }
    const uint8_t val = static_cast<uint8_t>((p[0] - '0') * 10 + (p[1] - '0'));
    if (val > maxVal) {
        return false;
    }
    outVal = val;
    return true;
}

bool parseStrictNonNegativeFloat(const char* start, const char* end, float maxAllowed, float& outVal) {
    const size_t n = static_cast<size_t>(end - start);
    if (n == 0 || n > 24) {
        return false;
    }
    // Tolak spasi di awal agar format ketat
    if (isspace(static_cast<unsigned char>(start[0]))) {
        return false;
    }

    char tmp[25];
    memcpy(tmp, start, n);
    tmp[n] = '\0';

    char* parseEnd = nullptr;
    const float val = strtof(tmp, &parseEnd);
    if (parseEnd != (tmp + n) || isnan(val) || isinf(val) || val < 0.0f || val > maxAllowed) {
        return false;
    }

    outVal = val;
    return true;
}

void copySanitizedText(char* dst, size_t maxLen, const char* src, size_t srcLen) {
    const size_t copyLen = (srcLen < maxLen) ? srcLen : maxLen;
    for (size_t i = 0; i < copyLen; ++i) {
        char ch = src[i];
        // Sanitasi karakter kontrol atau delimiter pipa berlebih menjadi spasi
        if (ch == '|' || (static_cast<unsigned char>(ch) < 0x20)) {
            ch = ' ';
        }
        dst[i] = ch;
    }

    // Pastikan tidak memotong di tengah multi-byte UTF-8 continuation byte di ujung buffer
    size_t finalLen = copyLen;
    if (finalLen == maxLen && srcLen > maxLen) {
        // Jika byte berikutnya pada src adalah UTF-8 continuation byte (10xxxxxx),
        // mundur hingga awal sequence multi-byte yang terpotong
        if ((static_cast<uint8_t>(src[maxLen]) & 0xC0) == 0x80) {
            while (finalLen > 0 && (static_cast<uint8_t>(dst[finalLen - 1]) & 0xC0) == 0x80) {
                --finalLen;
            }
            if (finalLen > 0 && (static_cast<uint8_t>(dst[finalLen - 1]) & 0x80) != 0) {
                --finalLen;
            }
        }
    }

    dst[finalLen] = '\0';
}

}  // namespace

bool parseIncomingLine(const char* line, ParsedBleCommand& outCmd) {
    outCmd = ParsedBleCommand{};
    if (line == nullptr || line[0] == '\0') {
        return false;
    }

    // 1. TIME|HH:MM:SS
    if (strncmp(line, "TIME|", 5) == 0) {
        const char* payload = line + 5;
        if (strlen(payload) != 8 || payload[2] != ':' || payload[5] != ':') {
            return false;
        }
        uint8_t hh = 0, mm = 0, ss = 0;
        if (!parseTwoDigits(payload, 23, hh) ||
            !parseTwoDigits(payload + 3, 59, mm) ||
            !parseTwoDigits(payload + 6, 59, ss)) {
            return false;
        }
        outCmd.type   = BleRxCommandType::TIME;
        outCmd.hour   = hh;
        outCmd.minute = mm;
        outCmd.second = ss;
        return true;
    }

    // 2. SPD|kmh|delta_meter
    if (strncmp(line, "SPD|", 4) == 0) {
        const char* p1 = line + 4;
        const char* sep = strchr(p1, '|');
        if (sep == nullptr) {
            return false;
        }
        const char* p2 = sep + 1;
        // Pastikan tidak ada field ke-3 tambahan
        if (strchr(p2, '|') != nullptr) {
            return false;
        }
        const char* end = p2 + strlen(p2);

        float kmh = 0.0f;
        float deltaM = 0.0f;
        if (!parseStrictNonNegativeFloat(p1, sep, 400.0f, kmh) ||
            !parseStrictNonNegativeFloat(p2, end, 50000.0f, deltaM)) {
            return false;
        }

        outCmd.type        = BleRxCommandType::SPD;
        outCmd.speedKmh    = kmh;
        outCmd.deltaMeters = deltaM;
        return true;
    }

    // 3. MUS|judul|artis
    if (strncmp(line, "MUS|", 4) == 0) {
        const char* titleStart = line + 4;
        const char* sep = strchr(titleStart, '|');
        if (sep == nullptr) {
            return false;
        }
        const char* artistStart = sep + 1;
        const size_t titleLen   = static_cast<size_t>(sep - titleStart);
        const size_t artistLen  = strlen(artistStart);

        copySanitizedText(outCmd.title, Config::PROTO_MAX_TITLE_LEN, titleStart, titleLen);
        copySanitizedText(outCmd.artist, Config::PROTO_MAX_ARTIST_LEN, artistStart, artistLen);
        outCmd.type = BleRxCommandType::MUS;
        return true;
    }

    // 4. NAV|arah|jarak|jalan[|eta]  atau  NAV|OFF
    if (strncmp(line, "NAV|", 4) == 0) {
        const char* dirStart = line + 4;
        const char* sep1     = strchr(dirStart, '|');
        const size_t dirLen  = (sep1 != nullptr)
                                 ? static_cast<size_t>(sep1 - dirStart)
                                 : strlen(dirStart);

        NavDirection dir = NavDirection::OFF;
        if (!parseNavDirectionToken(dirStart, dirLen, dir)) {
            return false;
        }

        if (dir == NavDirection::OFF) {
            outCmd.type   = BleRxCommandType::NAV;
            outCmd.navDir = NavDirection::OFF;
            return true;
        }

        // Selain OFF, minimal wajib ada '|jarak|jalan'
        if (sep1 == nullptr) {
            return false;
        }
        const char* distStart = sep1 + 1;
        const char* sep2      = strchr(distStart, '|');
        if (sep2 == nullptr) {
            return false;
        }
        const size_t distLen   = static_cast<size_t>(sep2 - distStart);
        const char* streetStart = sep2 + 1;
        const char* sep3        = strchr(streetStart, '|');

        size_t streetLen = 0;
        if (sep3 == nullptr) {
            streetLen = strlen(streetStart);
            outCmd.navEta[0] = '\0';
        } else {
            streetLen = static_cast<size_t>(sep3 - streetStart);
            const char* etaStart = sep3 + 1;
            // Tolak jika masih ada pipa ke-5
            if (strchr(etaStart, '|') != nullptr) {
                return false;
            }
            copySanitizedText(outCmd.navEta, Config::PROTO_MAX_NAV_ETA_LEN, etaStart, strlen(etaStart));
        }

        copySanitizedText(outCmd.navDist, Config::PROTO_MAX_NAV_DIST_LEN, distStart, distLen);
        copySanitizedText(outCmd.navStreet, Config::PROTO_MAX_NAV_STREET_LEN, streetStart, streetLen);
        outCmd.navDir = dir;
        outCmd.type   = BleRxCommandType::NAV;
        return true;
    }

    return false;
}

bool parseNavDirectionToken(const char* token, size_t len, NavDirection& outDir) {
    if (token == nullptr || len == 0 || len > 4) {
        return false;
    }
    char up[5]{};
    for (size_t i = 0; i < len; ++i) {
        char c = token[i];
        if (c >= 'a' && c <= 'z') {
            c = static_cast<char>(c - ('a' - 'A'));
        }
        up[i] = c;
    }
    up[len] = '\0';

    if (strcmp(up, "OFF") == 0) { outDir = NavDirection::OFF;          return true; }
    if (strcmp(up, "STR") == 0) { outDir = NavDirection::STRAIGHT;     return true; }
    if (strcmp(up, "L")   == 0) { outDir = NavDirection::LEFT;         return true; }
    if (strcmp(up, "R")   == 0) { outDir = NavDirection::RIGHT;        return true; }
    if (strcmp(up, "SL")  == 0) { outDir = NavDirection::SLIGHT_LEFT;  return true; }
    if (strcmp(up, "SR")  == 0) { outDir = NavDirection::SLIGHT_RIGHT; return true; }
    if (strcmp(up, "HL")  == 0) { outDir = NavDirection::SHARP_LEFT;   return true; }
    if (strcmp(up, "HR")  == 0) { outDir = NavDirection::SHARP_RIGHT;  return true; }
    if (strcmp(up, "UT")  == 0) { outDir = NavDirection::UTURN;        return true; }
    if (strcmp(up, "RND") == 0) { outDir = NavDirection::ROUNDABOUT;   return true; }
    if (strcmp(up, "MRG") == 0) { outDir = NavDirection::MERGE;        return true; }
    if (strcmp(up, "END") == 0) { outDir = NavDirection::ARRIVE;       return true; }
    return false;
}

void clearNavigationState(SystemState& state) {
    const bool wasNavActive = state.navActive;
    state.navActive      = false;
    state.navDirection   = NavDirection::OFF;
    state.navDistance[0] = '\0';
    state.navStreet[0]   = '\0';
    state.navEta[0]      = '\0';
    if (wasNavActive && state.currentPage == DisplayPage::NAVIGATION) {
        state.currentPage = (state.pageBeforeNav != DisplayPage::NAVIGATION)
                              ? state.pageBeforeNav
                              : DisplayPage::ENGINE_TEMP;
    }
}

void applyCommandToState(const ParsedBleCommand& cmd, SystemState& state) {
    switch (cmd.type) {
        case BleRxCommandType::TIME:
            state.clockHour           = cmd.hour;
            state.clockMinute         = cmd.minute;
            state.clockSecond         = cmd.second;
            state.timeSynced          = true;
            state.clockLastSyncTickMs = state.nowMs;
            break;

        case BleRxCommandType::SPD:
            state.speedKmh           = cmd.speedKmh;
            state.tripMeters        += cmd.deltaMeters;
            state.oilDistanceMeters += cmd.deltaMeters;
            break;

        case BleRxCommandType::MUS:
            strncpy(state.musicTitle, cmd.title, Config::PROTO_MAX_TITLE_LEN);
            state.musicTitle[Config::PROTO_MAX_TITLE_LEN] = '\0';
            strncpy(state.musicArtist, cmd.artist, Config::PROTO_MAX_ARTIST_LEN);
            state.musicArtist[Config::PROTO_MAX_ARTIST_LEN] = '\0';
            state.musicUpdatedMs = state.nowMs;
            break;

        case BleRxCommandType::NAV: {
            if (cmd.navDir == NavDirection::OFF) {
                clearNavigationState(state);
                break;
            }
            const bool wasActive     = state.navActive;
            const bool streetChanged = (strcmp(state.navStreet, cmd.navStreet) != 0);

            state.navActive    = true;
            state.navDirection = cmd.navDir;
            strncpy(state.navDistance, cmd.navDist, Config::PROTO_MAX_NAV_DIST_LEN);
            state.navDistance[Config::PROTO_MAX_NAV_DIST_LEN] = '\0';
            strncpy(state.navStreet, cmd.navStreet, Config::PROTO_MAX_NAV_STREET_LEN);
            state.navStreet[Config::PROTO_MAX_NAV_STREET_LEN] = '\0';
            strncpy(state.navEta, cmd.navEta, Config::PROTO_MAX_NAV_ETA_LEN);
            state.navEta[Config::PROTO_MAX_NAV_ETA_LEN] = '\0';

            if (!wasActive || streetChanged) {
                state.navUpdatedMs = state.nowMs;
            }
            if (!wasActive) {
                state.pageBeforeNav = (state.currentPage != DisplayPage::NAVIGATION)
                                        ? state.currentPage
                                        : DisplayPage::ENGINE_TEMP;
                state.currentPage   = DisplayPage::NAVIGATION;
            }
            break;
        }

        case BleRxCommandType::INVALID:
        default:
            break;
    }
}

const char* alertCodeToToken(BleAlertCode code) {
    switch (code) {
        case BleAlertCode::ENG_HOT:    return "ENG_HOT";
        case BleAlertCode::OVERHEAT:   return "OVERHEAT";
        case BleAlertCode::TEMP_RISE:  return "TEMP_RISE";
        case BleAlertCode::SENSOR_ERR: return "SENSOR_ERR";
        case BleAlertCode::FATIGUE:    return "FATIGUE";
        case BleAlertCode::OIL:        return "OIL";
        case BleAlertCode::LOW_BATT:   return "LOW_BATT";
        default:                       return "SENSOR_ERR";
    }
}

size_t formatAlertFrame(BleAlertCode code, char* outBuf, size_t outBufSize) {
    if (outBuf == nullptr || outBufSize == 0) {
        return 0;
    }
    const int written = snprintf(outBuf, outBufSize, "ALT|%s\n", alertCodeToToken(code));
    if (written < 0 || static_cast<size_t>(written) >= outBufSize) {
        outBuf[0] = '\0';
        return 0;
    }
    return static_cast<size_t>(written);
}

size_t formatTelemetryFrame(const SystemState& state, char* outBuf, size_t outBufSize) {
    if (outBuf == nullptr || outBufSize == 0) {
        return 0;
    }

    char engBuf[12];
    const char* statusTok = "ERR";
    if (!state.engineTempValid || state.engineStatus == EngineTempStatus::SENSOR_ERR) {
        snprintf(engBuf, sizeof(engBuf), "ERR");
        statusTok = "ERR";
    } else {
        snprintf(engBuf, sizeof(engBuf), "%.1f", state.engineTempFilteredC);
        switch (state.engineStatus) {
            case EngineTempStatus::COLD:     statusTok = "COLD";     break;
            case EngineTempStatus::WARMUP:   statusTok = "WARMUP";   break;
            case EngineTempStatus::NORMAL:   statusTok = "NORMAL";   break;
            case EngineTempStatus::WARNING:  statusTok = "WARN";     break;
            case EngineTempStatus::OVERHEAT: statusTok = "OVERHEAT"; break;
            default:                         statusTok = "ERR";      break;
        }
    }

    char maxBuf[12];
    if (state.maxEngineTempC > -50.0f) {
        snprintf(maxBuf, sizeof(maxBuf), "%.1f", state.maxEngineTempC);
    } else {
        snprintf(maxBuf, sizeof(maxBuf), "--");
    }

    char cabBuf[12];
    char rhBuf[12];
    char dpBuf[12];
    if (state.cabinValid) {
        snprintf(cabBuf, sizeof(cabBuf), "%.1f", state.cabinTempC);
        snprintf(rhBuf, sizeof(rhBuf), "%.0f", state.cabinHumidityRh);
        snprintf(dpBuf, sizeof(dpBuf), "%.1f", state.cabinDewPointC);
    } else {
        snprintf(cabBuf, sizeof(cabBuf), "--");
        snprintf(rhBuf, sizeof(rhBuf), "--");
        snprintf(dpBuf, sizeof(dpBuf), "--");
    }

    const float oilKm = (state.oilDistanceMeters > 0.0f) ? (state.oilDistanceMeters / 1000.0f) : 0.0f;
    const int written = snprintf(
        outBuf,
        outBufSize,
        "TLM|%s|%s|%s|%s|%s|%s|%.1f\n",
        engBuf,
        statusTok,
        maxBuf,
        cabBuf,
        rhBuf,
        dpBuf,
        oilKm
    );
    if (written < 0 || static_cast<size_t>(written) >= outBufSize) {
        outBuf[0] = '\0';
        return 0;
    }
    return static_cast<size_t>(written);
}

bool parseAlertToken(const char* token, BleAlertCode& outCode) {
    if (token == nullptr) {
        return false;
    }
    if (strcmp(token, "ENG_HOT") == 0)    { outCode = BleAlertCode::ENG_HOT;    return true; }
    if (strcmp(token, "OVERHEAT") == 0)   { outCode = BleAlertCode::OVERHEAT;   return true; }
    if (strcmp(token, "TEMP_RISE") == 0)  { outCode = BleAlertCode::TEMP_RISE;  return true; }
    if (strcmp(token, "SENSOR_ERR") == 0) { outCode = BleAlertCode::SENSOR_ERR; return true; }
    if (strcmp(token, "FATIGUE") == 0)    { outCode = BleAlertCode::FATIGUE;    return true; }
    if (strcmp(token, "OIL") == 0)        { outCode = BleAlertCode::OIL;        return true; }
    if (strcmp(token, "LOW_BATT") == 0)   { outCode = BleAlertCode::LOW_BATT;   return true; }
    return false;
}

uint8_t computeActiveAlertMask(const SystemState& state) {
    uint8_t mask = 0;
    if (!state.engineTempValid || state.engineStatus == EngineTempStatus::SENSOR_ERR) {
        mask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::SENSOR_ERR));
    } else {
        if (state.engineStatus == EngineTempStatus::OVERHEAT) {
            mask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::OVERHEAT));
        } else if (state.engineStatus == EngineTempStatus::WARNING) {
            mask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::ENG_HOT));
        }
        if (state.rapidTempRiseActive) {
            mask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::TEMP_RISE));
        }
    }

    if (state.fatigueAlertActive) {
        mask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::FATIGUE));
    }
    if (state.simOilActive ||
        (state.oilIntervalKm > 0.0f && state.oilDistanceMeters >= (state.oilIntervalKm * 1000.0f))) {
        mask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::OIL));
    }
    if (state.voltmeterEnabled && state.lowBatteryActive) {
        mask |= static_cast<uint8_t>(1U << static_cast<uint8_t>(BleAlertCode::LOW_BATT));
    }
    return mask;
}

}  // namespace ProtocolParser

void BleAlertDispatcher::reset() {
    for (size_t i = 0; i < kAlertCount; ++i) {
        lastSentMs_[i] = 0;
        everSent_[i]   = false;
    }
}

void BleAlertDispatcher::onClientSubscribed(SystemState& state) {
    // Buang bit lama yang sudah tidak aktif, dan antrekan kondisi yang memang sedang aktif saat ini
    state.pendingBleAlertMask = ProtocolParser::computeActiveAlertMask(state);
}

void BleAlertDispatcher::forceQueueAlert(SystemState& state, BleAlertCode code) {
    const uint8_t idx = static_cast<uint8_t>(code);
    if (idx < kAlertCount) {
        everSent_[idx] = false; // Izinkan kirim langsung tanpa tertahan cooldown
        state.pendingBleAlertMask |= static_cast<uint8_t>(1U << idx);
    }
}

bool BleAlertDispatcher::popNextAlertToSend(SystemState& state, BleAlertCode& outCode) {
    if (!state.bleConnected || !state.bleTxSubscribed || state.pendingBleAlertMask == 0) {
        return false;
    }

    // Urutan prioritas pengiriman: kondisi paling kritis dikirim lebih dulu
    constexpr BleAlertCode kPriorityOrder[kAlertCount] = {
        BleAlertCode::OVERHEAT,
        BleAlertCode::SENSOR_ERR,
        BleAlertCode::ENG_HOT,
        BleAlertCode::TEMP_RISE,
        BleAlertCode::LOW_BATT,
        BleAlertCode::FATIGUE,
        BleAlertCode::OIL
    };

    for (size_t i = 0; i < kAlertCount; ++i) {
        const BleAlertCode code = kPriorityOrder[i];
        const uint8_t idx       = static_cast<uint8_t>(code);
        const uint8_t bit       = static_cast<uint8_t>(1U << idx);

        if ((state.pendingBleAlertMask & bit) == 0) {
            continue;
        }

        // Bersihkan bit pending; bila masih dalam masa cooldown 10 detik untuk kode yang SAMA,
        // jangan membanjiri paket duplikat (anti-spam sesuai docs/PROTOCOL.md)
        state.pendingBleAlertMask = static_cast<uint8_t>(state.pendingBleAlertMask & static_cast<uint8_t>(~bit));

        if (everSent_[idx] &&
            (uint32_t)(state.nowMs - lastSentMs_[idx]) < Config::BLE_ALERT_COOLDOWN_MS) {
            continue;
        }

        everSent_[idx]   = true;
        lastSentMs_[idx] = state.nowMs;
        outCode          = code;
        return true;
    }

    return false;
}
