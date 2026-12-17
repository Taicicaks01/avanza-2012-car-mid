#include "BLEManager.h"
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <stdio.h>
#include <string.h>

namespace {

enum class BleInternalEventType : uint8_t {
    CONNECTED = 0,
    DISCONNECTED,
    AUTH_COMPLETE,
    MTU_CHANGED,
    TX_SUBSCRIBED
};

struct BleInternalEvent {
    BleInternalEventType type           = BleInternalEventType::CONNECTED;
    uint16_t             connHandle     = 0;
    uint16_t             mtu            = 23;
    uint8_t              connectedCount = 0;
    bool                 encrypted      = false;
    bool                 bonded         = false;
    bool                 subscribed     = false;
    int                  reason         = 0;
};

struct BleRxChunk {
    uint8_t len = 0;
    char    bytes[Config::BLE_RX_CHUNK_BYTES]{};
};

// ============================================================================
// Callback NimBLE Host Task — DILARANG menyentuh SystemState secara langsung!
// ============================================================================
class CarMidServerCallbacks : public NimBLEServerCallbacks {
public:
    explicit CarMidServerCallbacks(QueueHandle_t queue) : queue_(queue) {}

    void onConnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo) override {
        pServer->updateConnParams(connInfo.getConnHandle(), 12, 24, 0, 200);

        if (!connInfo.isEncrypted()) {
            NimBLEDevice::startSecurity(connInfo.getConnHandle());
        }

        if (queue_ != nullptr) {
            BleInternalEvent ev{};
            ev.type           = BleInternalEventType::CONNECTED;
            ev.connHandle     = connInfo.getConnHandle();
            ev.mtu            = connInfo.getMTU();
            ev.connectedCount = pServer->getConnectedCount();
            ev.encrypted      = connInfo.isEncrypted();
            ev.bonded         = connInfo.isBonded();
            xQueueSend(queue_, &ev, 0);
        }
    }

    void onDisconnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo, int reason) override {
        if (queue_ != nullptr) {
            BleInternalEvent ev{};
            ev.type           = BleInternalEventType::DISCONNECTED;
            ev.connHandle     = connInfo.getConnHandle();
            ev.connectedCount = pServer->getConnectedCount();
            ev.reason         = reason;
            xQueueSend(queue_, &ev, 0);
        }
    }

    void onAuthenticationComplete(NimBLEConnInfo& connInfo) override {
        if (queue_ != nullptr) {
            BleInternalEvent ev{};
            ev.type       = BleInternalEventType::AUTH_COMPLETE;
            ev.connHandle = connInfo.getConnHandle();
            ev.mtu        = connInfo.getMTU();
            ev.encrypted  = connInfo.isEncrypted();
            ev.bonded     = connInfo.isBonded();
            xQueueSend(queue_, &ev, 0);
        }
    }

    void onMTUChange(uint16_t MTU, NimBLEConnInfo& connInfo) override {
        if (queue_ != nullptr) {
            BleInternalEvent ev{};
            ev.type       = BleInternalEventType::MTU_CHANGED;
            ev.connHandle = connInfo.getConnHandle();
            ev.mtu        = MTU;
            xQueueSend(queue_, &ev, 0);
        }
    }

private:
    QueueHandle_t queue_ = nullptr;
};

class CarMidRxCallbacks : public NimBLECharacteristicCallbacks {
public:
    explicit CarMidRxCallbacks(QueueHandle_t rxQueue) : rxQueue_(rxQueue) {}

    void onWrite(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) override {
        (void)connInfo;
        if (rxQueue_ == nullptr || pCharacteristic == nullptr) {
            return;
        }

        // Salin atribut secara lokal di task NimBLE lalu potong ke dalam chunk FreeRTOS queue
        const NimBLEAttValue val = pCharacteristic->getValue();
        const uint8_t* ptr       = val.data();
        const size_t   totalLen  = val.size();

        size_t offset = 0;
        while (offset < totalLen) {
            BleRxChunk chunk{};
            const size_t rem = totalLen - offset;
            chunk.len = static_cast<uint8_t>(
                (rem < Config::BLE_RX_CHUNK_BYTES) ? rem : Config::BLE_RX_CHUNK_BYTES
            );
            memcpy(chunk.bytes, ptr + offset, chunk.len);
            xQueueSend(rxQueue_, &chunk, 0);
            offset += chunk.len;
        }
    }

private:
    QueueHandle_t rxQueue_ = nullptr;
};

class CarMidTxCallbacks : public NimBLECharacteristicCallbacks {
public:
    explicit CarMidTxCallbacks(QueueHandle_t eventQueue) : eventQueue_(eventQueue) {}

    void onSubscribe(
        NimBLECharacteristic* pCharacteristic,
        NimBLEConnInfo& connInfo,
        uint16_t subValue
    ) override {
        (void)pCharacteristic;
        if (eventQueue_ != nullptr) {
            BleInternalEvent ev{};
            ev.type       = BleInternalEventType::TX_SUBSCRIBED;
            ev.connHandle = connInfo.getConnHandle();
            ev.subscribed = ((subValue & 0x0001U) != 0U);
            xQueueSend(eventQueue_, &ev, 0);
        }
    }

private:
    QueueHandle_t eventQueue_ = nullptr;
};

}  // namespace

void BLEManager::begin(SystemState& state) {
    if (state.webConfigActive || state.bleInitialized) {
        return;
    }

    if (eventQueue_ == nullptr) {
        eventQueue_ = xQueueCreate(Config::BLE_EVENT_QUEUE_LEN, sizeof(BleInternalEvent));
    } else {
        xQueueReset(eventQueue_);
    }

    if (rxChunkQueue_ == nullptr) {
        rxChunkQueue_ = xQueueCreate(Config::BLE_RX_CHUNK_QUEUE_LEN, sizeof(BleRxChunk));
    } else {
        xQueueReset(rxChunkQueue_);
    }

    rxLineBuffer_.reset();
    alertDispatcher_.reset();
    partialRxStartMs_   = 0;
    partialHintPrinted_ = false;

    NimBLEDevice::init(Config::BLE_DEVICE_NAME);
    NimBLEDevice::setMTU(Config::BLE_TARGET_MTU);

    NimBLEDevice::setSecurityAuth(true, false, true);
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
    NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
    NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);

    server_ = NimBLEDevice::createServer();
    if (serverCallbacks_ == nullptr) {
        serverCallbacks_ = new CarMidServerCallbacks(eventQueue_);
    }
    server_->setCallbacks(serverCallbacks_, false);
    server_->advertiseOnDisconnect(true);

    // 1. Layanan BLE HID Consumer Control (0x1812) untuk Media Keys
    hidDevice_ = new NimBLEHIDDevice(server_);
    hidDevice_->setManufacturer("ToyotaAvanzaMID");
    hidDevice_->setPnp(0x02, 0xe502, 0xa111, 0x0210);
    hidDevice_->setHidInfo(0x00, 0x01);
    hidDevice_->setReportMap(
        const_cast<uint8_t*>(BleHidSpec::kConsumerReportMap),
        sizeof(BleHidSpec::kConsumerReportMap)
    );
    hidDevice_->setBatteryLevel(100);
    inputMediaChr_ = hidDevice_->getInputReport(BleHidSpec::kConsumerReportId);

    // 2. Layanan GATT Kustom Car MID Avanza (pada instance NimBLEServer yang SAMA)
    carMidService_ = server_->createService(Config::BLE_CARMID_SERVICE_UUID);

    rxCommandChr_ = carMidService_->createCharacteristic(
        Config::BLE_CARMID_RX_CHAR_UUID,
        NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR
    );
    if (rxCallbacks_ == nullptr) {
        rxCallbacks_ = new CarMidRxCallbacks(rxChunkQueue_);
    }
    rxCommandChr_->setCallbacks(rxCallbacks_);

    txAlertChr_ = carMidService_->createCharacteristic(
        Config::BLE_CARMID_TX_CHAR_UUID,
        NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::READ
    );
    if (txCallbacks_ == nullptr) {
        txCallbacks_ = new CarMidTxCallbacks(eventQueue_);
    }
    txAlertChr_->setCallbacks(txCallbacks_);

    // Mulai seluruh service (HID + Custom GATT) sekaligus
    server_->start();

    // Paket Advertising Utama (<= 31 byte): Flags + HID Appearance + UUID 0x1812 + Nama 'AvanzaMID'
    NimBLEAdvertisementData advData;
    advData.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
    advData.setAppearance(GENERIC_HID);
    advData.addServiceUUID(hidDevice_->getHidService()->getUUID());
    advData.setName(Config::BLE_DEVICE_NAME);

    // Paket Scan Response (<= 31 byte): 128-bit UUID Service GATT Car MID agar bisa difilter app Android
    NimBLEAdvertisementData scanData;
    scanData.addServiceUUID(Config::BLE_CARMID_SERVICE_UUID);

    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->setAdvertisementData(advData);
    adv->setScanResponseData(scanData);
    adv->enableScanResponse(true);
    adv->start();

    keyReleasePending_      = false;
    keyPressSentMs_         = 0;
    state.bleInitialized    = true;
    state.bleConnected      = false;
    state.bleEncrypted      = false;
    state.bleTxSubscribed   = false;
    state.bleConnectedCount = 0;
    state.blePeerMtu        = 23;
    ProtocolParser::clearNavigationState(state);
}

void BLEManager::stop(SystemState& state) {
    if (!state.bleInitialized) {
        return;
    }

    NimBLEDevice::deinit(true);
    delete hidDevice_;
    server_        = nullptr;
    hidDevice_     = nullptr;
    inputMediaChr_ = nullptr;
    carMidService_ = nullptr;
    rxCommandChr_  = nullptr;
    txAlertChr_    = nullptr;

    if (eventQueue_ != nullptr) {
        xQueueReset(eventQueue_);
    }
    if (rxChunkQueue_ != nullptr) {
        xQueueReset(rxChunkQueue_);
    }
    rxLineBuffer_.reset();
    partialHintPrinted_ = false;

    keyReleasePending_      = false;
    state.bleInitialized    = false;
    state.bleConnected      = false;
    state.bleEncrypted      = false;
    state.bleTxSubscribed   = false;
    state.bleConnectedCount = 0;
    state.blePeerMtu        = 23;
    ProtocolParser::clearNavigationState(state);
}

void BLEManager::update(SystemState& state) {
    if (!state.bleInitialized) {
        if (state.pendingHidAction != HidMediaAction::NONE) {
            state.pendingHidAction = HidMediaAction::NONE;
            Serial.println(F("[BLE-HID] BLE sedang nonaktif, perintah media diabaikan."));
        }
        return;
    }

    drainConnectionEvents(state);
    drainGattRxChunks(state);
    dispatchPendingAlerts(state);
    dispatchPeriodicTelemetry(state);

    // Key-release HID non-blocking (40 ms setelah key-down)
    if (keyReleasePending_) {
        if ((uint32_t)(state.nowMs - keyPressSentMs_) >= Config::BLE_HID_KEY_HOLD_MS) {
            if (state.bleConnected && inputMediaChr_ != nullptr) {
                sendConsumerReport(BleHidSpec::kMaskRelease);
            }
            keyReleasePending_ = false;
        }
        return;
    }

    // Key-down HID Media (2x = Play/Pause, 3x = Next Track)
    if (state.pendingHidAction != HidMediaAction::NONE) {
        const HidMediaAction action = state.pendingHidAction;
        state.pendingHidAction      = HidMediaAction::NONE;

        if (!state.bleConnected || inputMediaChr_ == nullptr) {
            Serial.println(F("[BLE-HID] Belum ada HP terhubung ke 'AvanzaMID', perintah media diabaikan."));
            return;
        }

        const uint8_t mask = BleHidSpec::actionToConsumerMask(action);
        if (mask != BleHidSpec::kMaskRelease) {
            sendConsumerReport(mask);
            keyReleasePending_ = true;
            keyPressSentMs_    = state.nowMs;
            Serial.printf("[BLE-HID] Media key dikirim -> %s (mask=0x%02X)\n",
                          (action == HidMediaAction::PLAY_PAUSE) ? "PLAY/PAUSE" : "NEXT TRACK",
                          static_cast<unsigned>(mask));
        }
    }
}

void BLEManager::drainConnectionEvents(SystemState& state) {
    if (eventQueue_ == nullptr) {
        return;
    }

    BleInternalEvent ev{};
    while (xQueueReceive(eventQueue_, &ev, 0) == pdTRUE) {
        switch (ev.type) {
            case BleInternalEventType::CONNECTED:
                state.bleConnectedCount = ev.connectedCount;
                state.bleConnected      = (ev.connectedCount > 0);
                state.bleEncrypted      = ev.encrypted;
                state.blePeerMtu        = ev.mtu;
                rxLineBuffer_.reset();
                partialHintPrinted_     = false;
                Serial.printf("[BLE] Perangkat terhubung (handle=%u, MTU=%u, encrypted=%s, bonded=%s)\n",
                              static_cast<unsigned>(ev.connHandle),
                              static_cast<unsigned>(ev.mtu),
                              ev.encrypted ? "YA" : "BELUM",
                              ev.bonded ? "YA" : "BELUM");
                break;

            case BleInternalEventType::DISCONNECTED:
                state.bleConnectedCount = ev.connectedCount;
                state.bleConnected      = (ev.connectedCount > 0);
                if (!state.bleConnected) {
                    state.bleEncrypted    = false;
                    state.bleTxSubscribed = false;
                    state.blePeerMtu      = 23;
                    keyReleasePending_    = false;
                    rxLineBuffer_.reset();
                    partialHintPrinted_   = false;
                    ProtocolParser::clearNavigationState(state);
                }
                Serial.printf("[BLE] Perangkat terputus (reason=%d) -> kembali advertising '%s'\n",
                              ev.reason,
                              Config::BLE_DEVICE_NAME);
                break;

            case BleInternalEventType::AUTH_COMPLETE:
                state.bleEncrypted = ev.encrypted;
                if (ev.mtu > state.blePeerMtu) {
                    state.blePeerMtu = ev.mtu;
                }
                Serial.printf("[BLE] Otentikasi selesai -> Encrypted=%s | Bonded=%s\n",
                              ev.encrypted ? "YA" : "TIDAK",
                              ev.bonded ? "YA" : "TIDAK");
                break;

            case BleInternalEventType::MTU_CHANGED:
                state.blePeerMtu = ev.mtu;
                Serial.printf("[BLE] Negosiasi MTU selesai -> %u bytes\n",
                              static_cast<unsigned>(ev.mtu));
                break;

            case BleInternalEventType::TX_SUBSCRIBED: {
                const bool wasSub     = state.bleTxSubscribed;
                state.bleTxSubscribed = ev.subscribed;
                Serial.printf("[BLE-GATT] Subscribe Notify TX (3202) -> %s\n",
                              ev.subscribed ? "AKTIF" : "NONAKTIF");
                if (!wasSub && ev.subscribed) {
                    alertDispatcher_.onClientSubscribed(state);
                    forceTelemetryNow_ = true;
                }
                break;
            }
        }
    }
}

void BLEManager::drainGattRxChunks(SystemState& state) {
    if (rxChunkQueue_ == nullptr) {
        return;
    }

    BleRxChunk chunk{};
    while (xQueueReceive(rxChunkQueue_, &chunk, 0) == pdTRUE) {
        for (uint8_t i = 0; i < chunk.len; ++i) {
            const char ch = chunk.bytes[i];
            const size_t beforeLen = rxLineBuffer_.pendingLength();
            const char* completedLine = nullptr;

            if (rxLineBuffer_.feedByte(ch, &completedLine)) {
                partialHintPrinted_ = false;
                ParsedBleCommand cmd{};
                if (ProtocolParser::parseIncomingLine(completedLine, cmd)) {
                    ProtocolParser::applyCommandToState(cmd, state);
                    ++state.bleRxFrameCount;
                    Serial.printf("[BLE-RX] Frame #%lu OK: '%s'\n",
                                  static_cast<unsigned long>(state.bleRxFrameCount),
                                  completedLine);
                } else {
                    ++state.bleRxErrorCount;
                    Serial.printf("[BLE-RX] Frame ditolak (format salah): '%s'\n", completedLine);
                }
            } else if (ch == '\n' && rxLineBuffer_.hadOverflowOnLastLine()) {
                partialHintPrinted_ = false;
                ++state.bleRxErrorCount;
                Serial.println(F("[BLE-RX] Frame ditolak: panjang baris > 128 byte (overflow dibersihkan)."));
            } else if (beforeLen == 0 && rxLineBuffer_.pendingLength() > 0) {
                partialRxStartMs_   = state.nowMs;
                partialHintPrinted_ = false;
            }
        }
    }

    // Petunjuk diagnostik saat menguji manual di nRF Connect bila lupa menyertakan 0x0A ('\n')
    if (rxLineBuffer_.pendingLength() > 0 && !partialHintPrinted_) {
        if ((uint32_t)(state.nowMs - partialRxStartMs_) >= 1500UL) {
            partialHintPrinted_ = true;
            Serial.printf("[BLE-RX] Info: %u byte diterima di buffer, menunggu akhiran newline 0x0A ('\\n').\n",
                          static_cast<unsigned>(rxLineBuffer_.pendingLength()));
        }
    }
}

void BLEManager::dispatchPendingAlerts(SystemState& state) {
    if (!state.bleConnected || !state.bleTxSubscribed || txAlertChr_ == nullptr) {
        return;
    }

    BleAlertCode code{};
    while (alertDispatcher_.popNextAlertToSend(state, code)) {
        char frame[32];
        const size_t len = ProtocolParser::formatAlertFrame(code, frame, sizeof(frame));
        if (len > 0) {
            const bool ok = notifyTxChunked(state, frame, len);
            ++state.bleTxAlertCount;
            Serial.printf("[BLE-TX] Notify #%lu (%s): ALT|%s\n",
                          static_cast<unsigned long>(state.bleTxAlertCount),
                          ok ? "OK" : "ERR",
                          ProtocolParser::alertCodeToToken(code));
        }
    }
}

void BLEManager::dispatchPeriodicTelemetry(SystemState& state) {
    if (!state.bleConnected || !state.bleTxSubscribed || txAlertChr_ == nullptr) {
        return;
    }

    const bool due = forceTelemetryNow_ ||
                     ((uint32_t)(state.nowMs - lastTelemetryTxMs_) >= Config::BLE_TELEMETRY_PERIOD_MS);
    if (!due) {
        return;
    }

    forceTelemetryNow_ = false;
    lastTelemetryTxMs_ = state.nowMs;

    char frame[Config::PROTO_MAX_LINE_LEN + 2];
    const size_t len = ProtocolParser::formatTelemetryFrame(state, frame, sizeof(frame));
    if (len > 0) {
        notifyTxChunked(state, frame, len);
    }
}

bool BLEManager::notifyTxChunked(const SystemState& state, const char* frame, size_t len) {
    if (txAlertChr_ == nullptr || frame == nullptr || len == 0) {
        return false;
    }
    const size_t maxChunk = (state.blePeerMtu > 23U)
                              ? static_cast<size_t>(state.blePeerMtu - 3U)
                              : 20U;
    bool allOk = true;
    size_t offset = 0;
    while (offset < len) {
        const size_t chunkLen = ((len - offset) > maxChunk) ? maxChunk : (len - offset);
        txAlertChr_->setValue(
            reinterpret_cast<const uint8_t*>(frame + offset),
            static_cast<uint16_t>(chunkLen)
        );
        if (!txAlertChr_->notify()) {
            allOk = false;
        }
        offset += chunkLen;
    }
    return allOk;
}

void BLEManager::triggerManualAlert(SystemState& state, BleAlertCode code) {
    alertDispatcher_.forceQueueAlert(state, code);
    dispatchPendingAlerts(state);
}

void BLEManager::sendConsumerReport(uint8_t mask) {
    if (inputMediaChr_ == nullptr) {
        return;
    }
    inputMediaChr_->setValue(&mask, 1);
    inputMediaChr_->notify();
}

bool BLEManager::clearAllBonds() {
    if (!NimBLEDevice::isInitialized()) {
        return false;
    }
    return NimBLEDevice::deleteAllBonds();
}

int BLEManager::getBondedCount() const {
    if (!NimBLEDevice::isInitialized()) {
        return 0;
    }
    return NimBLEDevice::getNumBonds();
}

void BLEManager::getAddressString(char* outBuf, size_t outSize) const {
    if (outBuf == nullptr || outSize == 0) {
        return;
    }
    if (!NimBLEDevice::isInitialized()) {
        snprintf(outBuf, outSize, "OFF");
        return;
    }
    const std::string addr = NimBLEDevice::getAddress().toString();
    snprintf(outBuf, outSize, "%s", addr.c_str());
}
