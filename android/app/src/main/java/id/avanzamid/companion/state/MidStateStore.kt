package id.avanzamid.companion.state

import id.avanzamid.companion.protocol.LiveTelemetrySnapshot
import id.avanzamid.companion.protocol.MidEngineStatus
import id.avanzamid.companion.protocol.MidNavDirection
import id.avanzamid.companion.telemetry.BlackBoxTripRecord
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

enum class BleConnectionStatus(val labelId: String) {
    IDLE("Layanan Berhenti"),
    PERMISSION_MISSING("Menunggu Izin Runtime"),
    BLUETOOTH_OFF("Bluetooth HP Nonaktif"),
    SCANNING("Mencari AvanzaMID..."),
    CONNECTING("Menghubungkan ke AvanzaMID..."),
    CONNECTED("Terhubung & Siap"),
    RECONNECTING("Terputus — Auto-Reconnect...")
}

data class DiscoveredBleDevice(
    val name: String,
    val address: String,
    val rssi: Int,
    val bonded: Boolean
)

data class MidAppUiState(
    val serviceRunning: Boolean = false,
    val connectionStatus: BleConnectionStatus = BleConnectionStatus.IDLE,
    val deviceName: String = "-",
    val deviceAddress: String = "-",
    val savedAddress: String? = null,
    val bondStatus: String = "-",
    val negotiatedMtu: Int = 23,
    val txNotifyEnabled: Boolean = false,
    val ttsReady: Boolean = false,
    val ttsStatusLabel: String = "Menyiapkan TTS Bahasa Indonesia...",
    val lastAlertCode: String = "Belum ada alert",
    val lastAlertSpeech: String = "-",
    val lastAlertTimestamp: String = "-",
    val lastRawRxFrame: String = "-",
    val alertCount: Int = 0,
    val discoveredDevices: List<DiscoveredBleDevice> = emptyList(),
    val statusNote: String = "Ketuk Hubungkan untuk mencari dashboard.",

    // ---- Tahap 8: data yang dikirim ke dashboard ----
    val clockLastSent: String? = null,
    val gpsState: GpsState = GpsState.OFF,
    val gpsAccuracyM: Float = 0f,
    val speedKmh: Float = 0f,
    val tripMeters: Float = 0f,
    val musicAccessGranted: Boolean = false,
    val musicTitle: String = "",
    val musicArtist: String = "",
    val musicSource: String = "",

    // ---- Tahap 9 (Fase 2.1): Navigasi Turn-by-Turn Google Maps ----
    val navActive: Boolean = false,
    val navDirection: MidNavDirection = MidNavDirection.OFF,
    val navDistance: String = "",
    val navStreet: String = "",
    val navEta: String = "",
    val navSimulated: Boolean = false,

    // ---- Tahap 10 (Fase 2.2): Live Monitor & Black Box Grafik Suhu Mesin ----
    val liveTelemetry: LiveTelemetrySnapshot? = null,
    val activeBlackBoxTrip: BlackBoxTripRecord? = null,
    val savedBlackBoxTrips: List<BlackBoxTripRecord> = emptyList(),
    val demoBlackBoxTrip: BlackBoxTripRecord? = null,
    /** -1 = sesi Live saat ini, -2 = kurva simulasi, 0..N-1 = indeks riwayat perjalanan tersimpan */
    val selectedTripIndex: Int = -1
)

enum class GpsState {
    OFF,            // layanan belum berjalan
    NO_PERMISSION,  // izin lokasi belum diberikan
    DISABLED,       // GPS HP dimatikan
    SEARCHING,      // menunggu titik dengan akurasi baik
    ACTIVE
}

object MidStateStore {
    private val _state = MutableStateFlow(MidAppUiState())
    val state: StateFlow<MidAppUiState> = _state.asStateFlow()

    fun update(transform: (MidAppUiState) -> MidAppUiState) {
        _state.update(transform)
    }
}
