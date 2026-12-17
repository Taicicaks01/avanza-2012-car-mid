#pragma once

#include <stddef.h>
#include <stdint.h>
#include "SystemState.h"

namespace BleHidSpec {

constexpr uint8_t kConsumerReportId      = 1U;
constexpr uint8_t kMaskRelease           = 0x00U;
constexpr uint8_t kMaskPlayPause         = 0x01U; // Usage 0x00CD (Play/Pause)
constexpr uint8_t kMaskScanNextTrack     = 0x02U; // Usage 0x00B5 (Scan Next Track)
constexpr uint8_t kMaskScanPrevTrack     = 0x04U; // Usage 0x00B6 (Scan Previous Track)
constexpr uint8_t kMaskMute              = 0x08U; // Usage 0x00E2 (Mute)

// USB/BLE HID Report Descriptor khusus Consumer Control (Usage Page 0x0C).
// Tidak menyertakan Usage Page Keyboard (0x07) agar keyboard layar HP Android
// tetap muncul normal saat terhubung ke AvanzaMID.
constexpr uint8_t kConsumerReportMap[] = {
    0x05, 0x0C, // Usage Page (Consumer)
    0x09, 0x01, // Usage (Consumer Control)
    0xA1, 0x01, // Collection (Application)
    0x85, kConsumerReportId, // Report ID (1)
    0x15, 0x00, // Logical Minimum (0)
    0x25, 0x01, // Logical Maximum (1)
    0x75, 0x01, // Report Size (1 bit)
    0x95, 0x04, // Report Count (4 bits)
    0x09, 0xCD, //   Usage (Play/Pause)          -> bit 0
    0x09, 0xB5, //   Usage (Scan Next Track)     -> bit 1
    0x09, 0xB6, //   Usage (Scan Previous Track) -> bit 2
    0x09, 0xE2, //   Usage (Mute)                -> bit 3
    0x81, 0x02, // Input (Data, Variable, Absolute)
    0x75, 0x01, // Report Size (1 bit)
    0x95, 0x04, // Report Count (4 bits padding -> genap 1 byte)
    0x81, 0x03, // Input (Constant, Variable, Absolute)
    0xC0        // End Collection
};

inline uint8_t actionToConsumerMask(HidMediaAction action) {
    switch (action) {
        case HidMediaAction::PLAY_PAUSE: return kMaskPlayPause;
        case HidMediaAction::NEXT_TRACK: return kMaskScanNextTrack;
        case HidMediaAction::NONE:
        default:                         return kMaskRelease;
    }
}

}  // namespace BleHidSpec
