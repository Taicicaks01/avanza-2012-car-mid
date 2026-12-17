#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include "BleHidTypes.h"
#include "Config.h"
#include "ProtocolParser.h"
#include "SystemState.h"

class NimBLEServer;
class NimBLEService;
class NimBLEHIDDevice;
class NimBLECharacteristic;
class NimBLEServerCallbacks;
class NimBLECharacteristicCallbacks;

// ============================================================================
// BLEManager — Satu Server NimBLE:
//   1) BLE HID Service (0x1812) Consumer Control Media Keys (Tahap 4)
//   2) Custom Car MID GATT Service (RX Write + TX Notify) (Tahap 6)
// Aturan Thread-Safety: Seluruh callback NimBLE berjalan di task host NimBLE,
// HANYA mengirim event/chunk ke FreeRTOS queue untuk diproses di loop utama.
// ============================================================================
class BLEManager {
public:
    void begin(SystemState& state);
    void update(SystemState& state);
    void stop(SystemState& state);

    // Paksa kirim / antrekan 1 kode alert spesifik (untuk uji nRF Connect dari CLI Serial)
    void triggerManualAlert(SystemState& state, BleAlertCode code);

    bool clearAllBonds();
    int  getBondedCount() const;
    void getAddressString(char* outBuf, size_t outSize) const;

private:
    void drainConnectionEvents(SystemState& state);
    void drainGattRxChunks(SystemState& state);
    void dispatchPendingAlerts(SystemState& state);
    void dispatchPeriodicTelemetry(SystemState& state);
    bool notifyTxChunked(const SystemState& state, const char* frame, size_t len);
    void sendConsumerReport(uint8_t mask);

    QueueHandle_t                  eventQueue_          = nullptr;
    QueueHandle_t                  rxChunkQueue_        = nullptr;

    NimBLEServer*                  server_              = nullptr;
    NimBLEHIDDevice*               hidDevice_           = nullptr;
    NimBLECharacteristic*          inputMediaChr_       = nullptr;

    NimBLEService*                 carMidService_       = nullptr;
    NimBLECharacteristic*          rxCommandChr_        = nullptr;
    NimBLECharacteristic*          txAlertChr_          = nullptr;

    NimBLEServerCallbacks*         serverCallbacks_     = nullptr;
    NimBLECharacteristicCallbacks* rxCallbacks_         = nullptr;
    NimBLECharacteristicCallbacks* txCallbacks_         = nullptr;

    ProtocolLineBuffer             rxLineBuffer_;
    BleAlertDispatcher             alertDispatcher_;

    uint32_t                       partialRxStartMs_    = 0;
    bool                           partialHintPrinted_  = false;

    bool                           keyReleasePending_   = false;
    uint32_t                       keyPressSentMs_      = 0;
    uint32_t                       lastTelemetryTxMs_   = 0;
    bool                           forceTelemetryNow_   = false;
};
