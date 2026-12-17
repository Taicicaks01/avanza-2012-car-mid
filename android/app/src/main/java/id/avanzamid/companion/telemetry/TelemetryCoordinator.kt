package id.avanzamid.companion.telemetry

import android.Manifest
import android.annotation.SuppressLint
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import androidx.core.content.ContextCompat
import id.avanzamid.companion.protocol.MidNavDirection
import id.avanzamid.companion.protocol.MidProtocol
import id.avanzamid.companion.state.BleConnectionStatus
import id.avanzamid.companion.state.GpsState
import id.avanzamid.companion.state.MidStateStore
import java.util.Calendar

/**
 * Tahap 8: mengirim data HP -> ESP32
 * - TIME|HH:MM:SS  saat tersambung, tiap pergantian menit, dan saat jam/zona waktu HP berubah
 * - SPD|kmh|delta  dari GPS (LocationManager, tanpa Google Play Services)
 * - MUS|judul|artis dari sesi media aktif
 */
class TelemetryCoordinator(
    context: Context,
    private val sendFrame: (String) -> Boolean
) {
    private val appContext = context.applicationContext
    private val handler = Handler(Looper.getMainLooper())
    private val locationManager =
        appContext.getSystemService(Context.LOCATION_SERVICE) as LocationManager

    private val gpsFilter = GpsSpeedFilter()
    private val pendingDistance = PendingDistance()
    private val musicDedupe = MusicDedupe()
    private val navDedupe = MusicDedupe()

    private var connected = false
    private var running = false
    private var gpsRegistered = false
    private var receiverRegistered = false
    private var lastAcceptedFixAt = 0L
    private var lastSentKmh = 0f
    private var currentTitle = ""
    private var currentArtist = ""
    private var currentNav: NavRouteSnapshot? = null
    private var simStepIndex = -1

    private val mediaMonitor = MediaSessionMonitor(
        appContext,
        onTrackChanged = { title, artist, source -> onTrackChanged(title, artist, source) },
        onAccessChanged = { granted -> MidStateStore.update { it.copy(musicAccessGranted = granted) } }
    )

    private val clockTick = object : Runnable {
        override fun run() {
            sendClock()
            scheduleNextClockTick()
        }
    }

    /** Bila tidak ada titik GPS bagus selama beberapa detik, laporkan kecepatan 0 agar OLED tidak membeku. */
    private val gpsWatchdog = object : Runnable {
        override fun run() {
            val idle = SystemClock.elapsedRealtime() - lastAcceptedFixAt
            if (idle > GPS_STALE_MS) {
                if (gpsRegistered) {
                    MidStateStore.update {
                        if (it.gpsState == GpsState.ACTIVE) it.copy(gpsState = GpsState.SEARCHING, speedKmh = 0f) else it
                    }
                }
                if (lastSentKmh > 0f) sendSpeed(0f, 0f)
            }
            handler.postDelayed(this, GPS_WATCHDOG_MS)
        }
    }

    private val timeChangeReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context?, intent: Intent?) {
            sendClock()
            scheduleNextClockTick()
        }
    }

    private val locationListener = object : LocationListener {
        override fun onLocationChanged(location: Location) = onLocation(location)
        override fun onProviderEnabled(provider: String) {
            MidStateStore.update { it.copy(gpsState = GpsState.SEARCHING) }
        }
        override fun onProviderDisabled(provider: String) {
            gpsFilter.reset()
            MidStateStore.update { it.copy(gpsState = GpsState.DISABLED, speedKmh = 0f) }
        }
        @Deprecated("Deprecated in Java")
        override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) = Unit
    }

    // ------------------------------------------------------------------ lifecycle

    fun start() {
        if (!running) {
            running = true
            registerTimeReceiver()
            mediaMonitor.start()
            NavigationSignal.listener = { snap -> onRealNavigationChanged(snap) }
            onRealNavigationChanged(NavigationSignal.latest)
            handler.post(gpsWatchdog)
        }
        refreshPermissions()
    }

    fun stop() {
        running = false
        handler.removeCallbacksAndMessages(null)
        NavigationSignal.listener = null
        mediaMonitor.stop()
        stopGps()
        unregisterTimeReceiver()
        connected = false
        MidStateStore.update { it.copy(gpsState = GpsState.OFF, speedKmh = 0f) }
    }

    /** Dipanggil saat izin lokasi/akses notifikasi mungkin baru diberikan. */
    fun refreshPermissions() {
        if (!running) return
        if (hasLocationPermission()) startGps() else {
            stopGps()
            MidStateStore.update { it.copy(gpsState = GpsState.NO_PERMISSION) }
        }
        mediaMonitor.refreshAccess()
    }

    fun onConnectionStatus(status: BleConnectionStatus) {
        val nowConnected = status == BleConnectionStatus.CONNECTED
        if (nowConnected == connected) return
        connected = nowConnected
        if (nowConnected) {
            // Beri jeda kecil agar CCCD & antrean tulis BLE stabil, lalu kirim data awal
            handler.postDelayed({
                if (!connected) return@postDelayed
                sendClock()
                scheduleNextClockTick()
                musicDedupe.invalidate()
                sendMusic(currentTitle, currentArtist)
                navDedupe.invalidate()
                if (currentNav != null) {
                    sendNav(currentNav)
                }
                flushPendingDistance()
            }, INITIAL_SYNC_DELAY_MS)
        } else {
            handler.removeCallbacks(clockTick)
            lastSentKmh = 0f
        }
    }

    // ------------------------------------------------------------------ clock

    private fun sendClock() {
        if (!connected) return
        val c = Calendar.getInstance()
        val frame = MidProtocol.formatTimeFrame(
            c.get(Calendar.HOUR_OF_DAY), c.get(Calendar.MINUTE), c.get(Calendar.SECOND)
        )
        if (sendFrame(frame)) {
            MidStateStore.update { it.copy(clockLastSent = frame.substring(5, 13)) }
        }
    }

    private fun scheduleNextClockTick() {
        handler.removeCallbacks(clockTick)
        if (!connected) return
        // Selaraskan ke awal menit berikutnya (+300 ms) supaya menit di OLED berganti tepat waktu
        val now = System.currentTimeMillis()
        val delay = CLOCK_PERIOD_MS - (now % CLOCK_PERIOD_MS) + 300L
        handler.postDelayed(clockTick, delay)
    }

    private fun registerTimeReceiver() {
        if (receiverRegistered) return
        val filter = IntentFilter().apply {
            addAction(Intent.ACTION_TIME_CHANGED)
            addAction(Intent.ACTION_TIMEZONE_CHANGED)
        }
        ContextCompat.registerReceiver(
            appContext, timeChangeReceiver, filter, ContextCompat.RECEIVER_NOT_EXPORTED
        )
        receiverRegistered = true
    }

    private fun unregisterTimeReceiver() {
        if (!receiverRegistered) return
        receiverRegistered = false
        try { appContext.unregisterReceiver(timeChangeReceiver) } catch (_: Exception) {}
    }

    // ------------------------------------------------------------------ GPS

    private fun hasLocationPermission(): Boolean =
        ContextCompat.checkSelfPermission(appContext, Manifest.permission.ACCESS_FINE_LOCATION) ==
            PackageManager.PERMISSION_GRANTED

    @SuppressLint("MissingPermission")
    private fun startGps() {
        if (gpsRegistered) return
        if (!locationManager.allProviders.contains(LocationManager.GPS_PROVIDER)) {
            MidStateStore.update { it.copy(gpsState = GpsState.DISABLED) }
            return
        }
        try {
            locationManager.requestLocationUpdates(
                LocationManager.GPS_PROVIDER, GPS_INTERVAL_MS, 0f, locationListener, Looper.getMainLooper()
            )
            gpsRegistered = true
            val enabled = locationManager.isProviderEnabled(LocationManager.GPS_PROVIDER)
            MidStateStore.update { it.copy(gpsState = if (enabled) GpsState.SEARCHING else GpsState.DISABLED) }
        } catch (_: SecurityException) {
            MidStateStore.update { it.copy(gpsState = GpsState.NO_PERMISSION) }
        }
    }

    private fun stopGps() {
        if (!gpsRegistered) return
        gpsRegistered = false
        try { locationManager.removeUpdates(locationListener) } catch (_: Exception) {}
        gpsFilter.reset()
    }

    private fun onLocation(location: Location) {
        val fix = GpsFix(
            latitude = location.latitude,
            longitude = location.longitude,
            accuracyM = if (location.hasAccuracy()) location.accuracy else null,
            speedMps = if (location.hasSpeed()) location.speed else null,
            timeMs = location.elapsedRealtimeNanos / 1_000_000L
        )
        val sample = gpsFilter.accept(fix)
        if (sample == null) {
            MidStateStore.update {
                it.copy(
                    gpsState = if (it.gpsState == GpsState.ACTIVE) GpsState.ACTIVE else GpsState.SEARCHING,
                    gpsAccuracyM = fix.accuracyM ?: 0f
                )
            }
            return
        }

        lastAcceptedFixAt = SystemClock.elapsedRealtime()
        MidStateStore.update {
            it.copy(
                gpsState = GpsState.ACTIVE,
                gpsAccuracyM = fix.accuracyM ?: 0f,
                speedKmh = sample.speedKmh,
                tripMeters = it.tripMeters + sample.deltaMeters
            )
        }
        pendingDistance.add(sample.deltaMeters)
        if (connected) sendSpeed(sample.speedKmh, pendingDistance.take())
    }

    private fun sendSpeed(kmh: Float, deltaMeters: Float) {
        val ok = connected && sendFrame(MidProtocol.formatSpeedFrame(kmh, deltaMeters))
        if (ok) lastSentKmh = kmh else pendingDistance.restore(deltaMeters)
    }

    private fun flushPendingDistance() {
        val kmh = MidStateStore.state.value.speedKmh
        sendSpeed(kmh, pendingDistance.take())
    }

    // ------------------------------------------------------------------ music

    private fun onTrackChanged(title: String, artist: String, source: String) {
        currentTitle = title
        currentArtist = artist
        MidStateStore.update { it.copy(musicTitle = title, musicArtist = artist, musicSource = source) }
        sendMusic(title, artist)
    }

    private fun sendMusic(title: String, artist: String) {
        if (!connected) return
        val frame = MidProtocol.formatMusicFrame(title, artist)
        // Dedupe berdasarkan isi frame setelah sanitasi/pemotongan (yang benar-benar terlihat di OLED)
        if (!musicDedupe.shouldSend(frame, "")) return
        if (!sendFrame(frame)) musicDedupe.invalidate()
    }

    // ------------------------------------------------------------------ navigation (Tahap 9)

    private fun onRealNavigationChanged(snapshot: NavRouteSnapshot?) {
        if (snapshot != null) {
            // Rute Google Maps asli selalu mengambil alih simulasi
            simStepIndex = -1
            applyAndSendNav(snapshot, simulated = false)
        } else if (simStepIndex < 0) {
            applyAndSendNav(null, simulated = false)
        }
    }

    /** Memutar contoh langkah belokan untuk menguji panah & auto-switch halaman di OLED saat parkir. */
    fun stepNavSimulation() {
        simStepIndex++
        if (simStepIndex >= SIM_STEPS.size) {
            simStepIndex = -1
            val real = NavigationSignal.latest
            applyAndSendNav(real, simulated = false)
            return
        }
        applyAndSendNav(SIM_STEPS[simStepIndex], simulated = true)
    }

    private fun applyAndSendNav(snapshot: NavRouteSnapshot?, simulated: Boolean) {
        val wasActive = currentNav != null
        currentNav = snapshot
        if (snapshot == null) {
            MidStateStore.update {
                it.copy(
                    navActive = false,
                    navDirection = MidNavDirection.OFF,
                    navDistance = "",
                    navStreet = "",
                    navEta = "",
                    navSimulated = false
                )
            }
            if (wasActive) {
                sendNav(null)
            }
        } else {
            MidStateStore.update {
                it.copy(
                    navActive = true,
                    navDirection = snapshot.direction,
                    navDistance = snapshot.distance,
                    navStreet = snapshot.street,
                    navEta = snapshot.eta,
                    navSimulated = simulated
                )
            }
            sendNav(snapshot)
        }
    }

    private fun sendNav(snapshot: NavRouteSnapshot?) {
        if (!connected) return
        val frame = if (snapshot == null) {
            MidProtocol.formatNavFrame(MidNavDirection.OFF)
        } else {
            MidProtocol.formatNavFrame(
                direction = snapshot.direction,
                rawDistance = snapshot.distance,
                rawStreet = snapshot.street,
                rawEta = snapshot.eta
            )
        }
        if (!navDedupe.shouldSend(frame, "")) return
        if (!sendFrame(frame)) navDedupe.invalidate()
    }

    companion object {
        private const val CLOCK_PERIOD_MS = 60_000L
        private const val INITIAL_SYNC_DELAY_MS = 600L
        private const val GPS_INTERVAL_MS = 1_000L
        private const val GPS_STALE_MS = 8_000L
        private const val GPS_WATCHDOG_MS = 2_000L

        private val SIM_STEPS = listOf(
            NavRouteSnapshot(MidNavDirection.LEFT, "150 m", "Jl. Gatot Subroto", "12 mnt"),
            NavRouteSnapshot(MidNavDirection.ROUNDABOUT, "80 m", "Bundaran Renon", "9 mnt"),
            NavRouteSnapshot(MidNavDirection.UTURN, "50 m", "Putar balik di depan", "6 mnt"),
            NavRouteSnapshot(MidNavDirection.RIGHT, "200 m", "Jl. Bypass Ngurah Rai", "3 mnt"),
            NavRouteSnapshot(MidNavDirection.ARRIVE, "0 m", "Tiba di tujuan", "")
        )

    }
}
