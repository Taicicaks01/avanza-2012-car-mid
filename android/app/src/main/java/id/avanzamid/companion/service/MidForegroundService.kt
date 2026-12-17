package id.avanzamid.companion.service

import android.Manifest
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.os.SystemClock
import androidx.core.app.NotificationCompat
import androidx.core.content.ContextCompat
import id.avanzamid.companion.R
import id.avanzamid.companion.ble.MidBleClient
import id.avanzamid.companion.protocol.LiveTelemetrySnapshot
import id.avanzamid.companion.protocol.MidAlertType
import id.avanzamid.companion.state.BleConnectionStatus
import id.avanzamid.companion.state.MidStateStore
import id.avanzamid.companion.telemetry.BlackBoxCodec
import id.avanzamid.companion.telemetry.BlackBoxSessionEngine
import id.avanzamid.companion.telemetry.TelemetryCoordinator
import java.io.File
import id.avanzamid.companion.tts.TtsAlertSpeaker
import id.avanzamid.companion.ui.MainActivity

/**
 * Foreground Service pendamping Car MID Avanza 2012 agar koneksi BLE, auto-reconnect,
 * dan peringatan suara TTS tetap berjalan walaupun layar HP dimatikan.
 */
class MidForegroundService : Service() {

    private lateinit var ttsSpeaker: TtsAlertSpeaker
    private lateinit var bleClient: MidBleClient
    private lateinit var notificationManager: NotificationManager
    private lateinit var telemetry: TelemetryCoordinator

    private val blackBoxEngine = BlackBoxSessionEngine()
    private lateinit var blackBoxFile: File
    private var lastBlackBoxCheckpointMs: Long = 0L

    override fun onCreate() {
        super.onCreate()
        notificationManager = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
        ensureNotificationChannel()

        blackBoxFile = File(filesDir, BLACK_BOX_FILENAME)
        val initialSaved = BlackBoxCodec.loadFromFile(blackBoxFile)
        MidStateStore.update { it.copy(savedBlackBoxTrips = initialSaved) }

        ttsSpeaker = TtsAlertSpeaker(this)
        bleClient = MidBleClient(
            context = this,
            onAlertReceived = { alertType ->
                ttsSpeaker.speakAlert(alertType)
                updateForegroundNotification("Alert: ${alertType.titleId}")
            },
            onTelemetryReceived = { tlm ->
                handleLiveTelemetry(tlm)
            },
            onConnectionStatusChanged = { status ->
                updateForegroundNotification(status.labelId)
                if (::telemetry.isInitialized) {
                    telemetry.onConnectionStatus(status)
                }
                if (status != BleConnectionStatus.CONNECTED) {
                    commitActiveBlackBoxSession()
                }
            }
        )
        telemetry = TelemetryCoordinator(this) { frame -> bleClient.sendProtocolFrame(frame) }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val action = intent?.action ?: ACTION_START_AUTO

        if (action == ACTION_STOP_SERVICE) {
            commitActiveBlackBoxSession()
            stopForegroundCompat()
            MidStateStore.update { it.copy(serviceRunning = false) }
            stopSelf()
            return START_NOT_STICKY
        }

        // Jalankan sebagai Foreground Service agar tidak dihentikan OS saat layar HP mati
        promoteToForeground(MidStateStore.state.value.connectionStatus.labelId)
        MidStateStore.update { it.copy(serviceRunning = true) }

        telemetry.start()

        when (action) {
            ACTION_START_AUTO -> {
                bleClient.start()
            }

            ACTION_REFRESH_PERMISSIONS -> {
                telemetry.refreshPermissions()
            }

            ACTION_SIM_NAV_STEP -> {
                telemetry.stepNavSimulation()
            }

            ACTION_CONNECT_ADDRESS -> {
                val addr = intent?.getStringExtra(EXTRA_ADDRESS)
                val bond = intent?.getBooleanExtra(EXTRA_INITIATE_BOND, false) ?: false
                if (!addr.isNullOrBlank()) {
                    bleClient.connectToAddress(addr, bond)
                }
            }

            ACTION_TEST_VOICE -> {
                val alertCode = intent?.getStringExtra(EXTRA_ALERT_CODE)
                val alertType = alertCode?.let { MidAlertType.fromToken(it) }
                if (alertType != null) {
                    ttsSpeaker.speakAlert(alertType, bypassCooldown = true)
                } else {
                    val phrase = intent?.getStringExtra(EXTRA_PHRASE)
                        ?: "Tes suara dashboard Avanza siap digunakan."
                    ttsSpeaker.speakTestVoice(phrase)
                }
            }

            ACTION_SEND_FRAME -> {
                val frame = intent?.getStringExtra(EXTRA_FRAME)
                if (!frame.isNullOrEmpty()) {
                    bleClient.sendProtocolFrame(frame)
                }
            }
        }

        return START_STICKY
    }

    override fun onDestroy() {
        commitActiveBlackBoxSession()
        telemetry.stop()
        bleClient.stop()
        ttsSpeaker.shutdown()
        MidStateStore.update { it.copy(serviceRunning = false) }
        super.onDestroy()
    }

    private fun handleLiveTelemetry(tlm: LiveTelemetrySnapshot) {
        val nowElapsed = SystemClock.elapsedRealtime()
        val nowEpoch = System.currentTimeMillis()
        val st = MidStateStore.state.value
        val wasEmpty = !blackBoxEngine.isActive

        val snap = blackBoxEngine.onTelemetrySample(
            nowEpochMs = nowEpoch,
            nowElapsedMs = nowElapsed,
            labelFormatter = { BlackBoxCodec.formatStartLabel(it) },
            engineTempC = tlm.engineTempC,
            cabinTempC = tlm.cabinTempC,
            speedKmh = st.speedKmh,
            cumulativeTripMeters = st.tripMeters
        )

        MidStateStore.update { cur ->
            cur.copy(
                activeBlackBoxTrip = snap,
                selectedTripIndex = if (wasEmpty && snap != null) -1 else cur.selectedTripIndex
            )
        }

        // Checkpoint berkala tiap 60 detik agar riwayat tetap tersimpan bila HP kehabisan baterai
        if (snap != null && snap.points.size >= 2 && (nowElapsed - lastBlackBoxCheckpointMs) >= 60_000L) {
            lastBlackBoxCheckpointMs = nowElapsed
            val saved = BlackBoxCodec.saveTripToFile(blackBoxFile, snap)
            MidStateStore.update { it.copy(savedBlackBoxTrips = saved) }
        }
    }

    private fun commitActiveBlackBoxSession() {
        val finished = blackBoxEngine.finalizeTrip(SystemClock.elapsedRealtime())
        lastBlackBoxCheckpointMs = 0L
        if (finished != null) {
            val saved = BlackBoxCodec.saveTripToFile(blackBoxFile, finished)
            MidStateStore.update { cur ->
                cur.copy(
                    activeBlackBoxTrip = null,
                    savedBlackBoxTrips = saved,
                    selectedTripIndex = if (cur.selectedTripIndex == -1) 0 else cur.selectedTripIndex
                )
            }
        } else {
            MidStateStore.update { it.copy(activeBlackBoxTrip = null) }
        }
    }

    override fun onBind(intent: Intent?): IBinder? = null

    private fun promoteToForeground(statusText: String) {
        val notification = buildNotification(statusText)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            val baseType = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
            val hasLocation = ContextCompat.checkSelfPermission(
                this, Manifest.permission.ACCESS_FINE_LOCATION
            ) == PackageManager.PERMISSION_GRANTED
            try {
                // Tipe 'location' agar GPS tetap jalan saat layar mati (hanya bila izin sudah ada)
                val type = if (hasLocation) baseType or ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION else baseType
                startForeground(NOTIFICATION_ID, notification, type)
            } catch (_: Exception) {
                // Mis. dimulai ulang OS dari latar belakang: Android 14+ menolak tipe location
                startForeground(NOTIFICATION_ID, notification, baseType)
            }
        } else {
            startForeground(NOTIFICATION_ID, notification)
        }
    }

    private fun updateForegroundNotification(statusText: String) {
        if (!MidStateStore.state.value.serviceRunning) return
        notificationManager.notify(NOTIFICATION_ID, buildNotification(statusText))
    }

    private fun buildNotification(statusText: String): Notification {
        val openIntent = Intent(this, MainActivity::class.java).apply {
            flags = Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
        }
        val contentPending = PendingIntent.getActivity(
            this,
            0,
            openIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )

        val stopIntent = Intent(this, MidForegroundService::class.java).apply {
            action = ACTION_STOP_SERVICE
        }
        val stopPending = PendingIntent.getService(
            this,
            1,
            stopIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )

        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_car_notif)
            .setContentTitle("Car MID Avanza 2012")
            .setContentText(statusText)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setContentIntent(contentPending)
            .addAction(0, "Matikan", stopPending)
            .build()
    }

    private fun stopForegroundCompat() {
        stopForeground(STOP_FOREGROUND_REMOVE)
    }

    private fun ensureNotificationChannel() {
        val channel = NotificationChannel(
            CHANNEL_ID,
            "Koneksi BLE Car MID Avanza",
            NotificationManager.IMPORTANCE_LOW
        ).apply {
            description = "Menjaga koneksi BLE dan peringatan suara TTS dashboard saat layar mati"
            setShowBadge(false)
        }
        notificationManager.createNotificationChannel(channel)
    }

    companion object {
        private const val CHANNEL_ID = "avanza_mid_ble_channel"
        private const val NOTIFICATION_ID = 2012
        const val BLACK_BOX_FILENAME = "blackbox_trips_v1.txt"

        const val ACTION_START_AUTO = "id.avanzamid.companion.START_AUTO"
        const val ACTION_CONNECT_ADDRESS = "id.avanzamid.companion.CONNECT_ADDRESS"
        const val ACTION_TEST_VOICE = "id.avanzamid.companion.TEST_VOICE"
        const val ACTION_SEND_FRAME = "id.avanzamid.companion.SEND_FRAME"
        const val ACTION_STOP_SERVICE = "id.avanzamid.companion.STOP_SERVICE"
        const val ACTION_REFRESH_PERMISSIONS = "id.avanzamid.companion.REFRESH_PERMISSIONS"
        const val ACTION_SIM_NAV_STEP = "id.avanzamid.companion.SIM_NAV_STEP"

        const val EXTRA_ADDRESS = "extra_address"
        const val EXTRA_INITIATE_BOND = "extra_initiate_bond"
        const val EXTRA_ALERT_CODE = "extra_alert_code"
        const val EXTRA_PHRASE = "extra_phrase"
        const val EXTRA_FRAME = "extra_frame"

        fun startAutoConnect(context: Context) {
            val intent = Intent(context, MidForegroundService::class.java).apply {
                action = ACTION_START_AUTO
            }
            ContextCompat.startForegroundService(context, intent)
        }

        fun connectDevice(context: Context, address: String, initiateBond: Boolean = true) {
            val intent = Intent(context, MidForegroundService::class.java).apply {
                action = ACTION_CONNECT_ADDRESS
                putExtra(EXTRA_ADDRESS, address)
                putExtra(EXTRA_INITIATE_BOND, initiateBond)
            }
            ContextCompat.startForegroundService(context, intent)
        }

        fun triggerVoiceTest(context: Context, alertCode: String? = null) {
            val intent = Intent(context, MidForegroundService::class.java).apply {
                action = ACTION_TEST_VOICE
                if (alertCode != null) {
                    putExtra(EXTRA_ALERT_CODE, alertCode)
                }
            }
            ContextCompat.startForegroundService(context, intent)
        }

        /** Minta layanan yang sedang berjalan memeriksa ulang izin lokasi & akses notifikasi. */
        fun refreshPermissionsIfRunning(context: Context) {
            if (!MidStateStore.state.value.serviceRunning) return
            val intent = Intent(context, MidForegroundService::class.java).apply {
                action = ACTION_REFRESH_PERMISSIONS
            }
            ContextCompat.startForegroundService(context, intent)
        }

        /** Putar contoh langkah navigasi untuk menguji tampilan panah & auto-switch di OLED. */
        fun triggerNavSimulationStep(context: Context) {
            val intent = Intent(context, MidForegroundService::class.java).apply {
                action = ACTION_SIM_NAV_STEP
            }
            ContextCompat.startForegroundService(context, intent)
        }

        fun stopService(context: Context) {
            val intent = Intent(context, MidForegroundService::class.java).apply {
                action = ACTION_STOP_SERVICE
            }
            context.startService(intent)
        }
    }
}
