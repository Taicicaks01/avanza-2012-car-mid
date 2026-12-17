package id.avanzamid.companion.ui

import android.content.Intent
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.provider.Settings
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView
import androidx.activity.ComponentActivity
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.app.NotificationManagerCompat
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import id.avanzamid.companion.R
import id.avanzamid.companion.protocol.MidAlertType
import id.avanzamid.companion.protocol.MidEngineStatus
import id.avanzamid.companion.service.MidForegroundService
import id.avanzamid.companion.state.BleConnectionStatus
import id.avanzamid.companion.state.DiscoveredBleDevice
import id.avanzamid.companion.state.GpsState
import id.avanzamid.companion.state.MidAppUiState
import id.avanzamid.companion.state.MidStateStore
import id.avanzamid.companion.telemetry.BlackBoxCodec
import id.avanzamid.companion.telemetry.BlackBoxPoint
import id.avanzamid.companion.telemetry.BlackBoxTripRecord
import id.avanzamid.companion.util.MidPermissions
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import java.io.File
import java.util.Locale
import kotlin.math.roundToInt

class MainActivity : ComponentActivity() {

    private lateinit var toyotaSplashView: ToyotaSplashView
    private lateinit var brandGroup: View

    private lateinit var vStatusDot: View
    private lateinit var tvConnectionBadge: TextView

    private lateinit var cardPermissions: View
    private lateinit var tvPermissionInfo: TextView
    private lateinit var btnGrantPermissions: Button

    private lateinit var tvDeviceName: TextView
    private lateinit var tvStatusNote: TextView
    private lateinit var tvMetricBond: TextView
    private lateinit var tvMetricMtu: TextView
    private lateinit var tvMetricChannel: TextView
    private lateinit var btnConnectionToggle: Button
    private lateinit var groupDevices: View
    private lateinit var containerDevices: LinearLayout

    private lateinit var tvEngineTempValue: TextView
    private lateinit var tvEngineTempUnit: TextView
    private lateinit var tvEngineStatusBadge: TextView
    private lateinit var tvEngineMaxValue: TextView
    private lateinit var tvCabinTemp: TextView
    private lateinit var tvCabinHumDew: TextView
    private lateinit var tvOilDistance: TextView
    private lateinit var tvChartTitle: TextView
    private lateinit var tvChartStats: TextView
    private lateinit var chartEngineTemp: EngineTempChartView
    private lateinit var tvChartInspect: TextView
    private lateinit var btnCycleTrips: Button
    private lateinit var btnDemoChart: Button

    private lateinit var tvLastAlertTitle: TextView

    private lateinit var tvSpeedValue: TextView
    private lateinit var tvTripValue: TextView
    private lateinit var tvGpsStatus: TextView
    private lateinit var tvClockStatus: TextView
    private lateinit var tvMusicTitle: TextView
    private lateinit var tvMusicArtist: TextView
    private lateinit var btnMusicAccess: Button

    private lateinit var tvNavDirection: TextView
    private lateinit var tvNavEta: TextView
    private lateinit var tvNavStreet: TextView
    private lateinit var btnSimNav: Button
    private lateinit var tvLastAlertTime: TextView
    private lateinit var tvLastAlertSpeech: TextView
    private lateinit var tvAlertCount: TextView

    private lateinit var tvTtsBadge: TextView
    private lateinit var tvTtsStatus: TextView
    private lateinit var btnTestVoiceGeneral: Button
    private lateinit var btnTestEngHot: Button
    private lateinit var btnTestOverheat: Button

    private var uiScope: CoroutineScope? = null
    private var lastRenderedDeviceKeys: String = ""
    private var connectionActive = false
    private var scrubbedPoint: BlackBoxPoint? = null

    private val permissionLauncher = registerForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) {
        refreshPermissionBanner()
        if (MidPermissions.hasBlePermissions(this)) {
            MidForegroundService.startAutoConnect(this)
        } else {
            MidForegroundService.refreshPermissionsIfRunning(this)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)
        bindViews()
        applySystemBarInsets()
        setupActions()
        loadSavedBlackBoxTripsIfEmpty()
        refreshPermissionBanner()

        if (savedInstanceState == null) {
            toyotaSplashView.playEntrance()
        }
    }

    override fun onStart() {
        super.onStart()
        refreshPermissionBanner()
        val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
        uiScope = scope
        scope.launch {
            MidStateStore.state.collect { renderState(it) }
        }
    }

    override fun onResume() {
        super.onResume()
        // Pengguna mungkin baru kembali dari Pengaturan (akses notifikasi / izin lokasi)
        val granted = NotificationManagerCompat.getEnabledListenerPackages(this).contains(packageName)
        MidStateStore.update { it.copy(musicAccessGranted = granted) }
        MidForegroundService.refreshPermissionsIfRunning(this)
    }

    override fun onStop() {
        uiScope?.cancel()
        uiScope = null
        super.onStop()
    }

    private fun bindViews() {
        toyotaSplashView = findViewById(R.id.toyotaSplashView)
        brandGroup = findViewById(R.id.brandGroup)

        vStatusDot = findViewById(R.id.vStatusDot)
        tvConnectionBadge = findViewById(R.id.tvConnectionBadge)

        cardPermissions = findViewById(R.id.cardPermissions)
        tvPermissionInfo = findViewById(R.id.tvPermissionInfo)
        btnGrantPermissions = findViewById(R.id.btnGrantPermissions)

        tvDeviceName = findViewById(R.id.tvDeviceName)
        tvStatusNote = findViewById(R.id.tvStatusNote)
        tvMetricBond = findViewById(R.id.tvMetricBond)
        tvMetricMtu = findViewById(R.id.tvMetricMtu)
        tvMetricChannel = findViewById(R.id.tvMetricChannel)
        btnConnectionToggle = findViewById(R.id.btnConnectionToggle)
        groupDevices = findViewById(R.id.groupDevices)
        containerDevices = findViewById(R.id.containerDevices)

        tvEngineTempValue = findViewById(R.id.tvEngineTempValue)
        tvEngineTempUnit = findViewById(R.id.tvEngineTempUnit)
        tvEngineStatusBadge = findViewById(R.id.tvEngineStatusBadge)
        tvEngineMaxValue = findViewById(R.id.tvEngineMaxValue)
        tvCabinTemp = findViewById(R.id.tvCabinTemp)
        tvCabinHumDew = findViewById(R.id.tvCabinHumDew)
        tvOilDistance = findViewById(R.id.tvOilDistance)
        tvChartTitle = findViewById(R.id.tvChartTitle)
        tvChartStats = findViewById(R.id.tvChartStats)
        chartEngineTemp = findViewById(R.id.chartEngineTemp)
        tvChartInspect = findViewById(R.id.tvChartInspect)
        btnCycleTrips = findViewById(R.id.btnCycleTrips)
        btnDemoChart = findViewById(R.id.btnDemoChart)

        tvLastAlertTitle = findViewById(R.id.tvLastAlertTitle)
        tvSpeedValue = findViewById(R.id.tvSpeedValue)
        tvTripValue = findViewById(R.id.tvTripValue)
        tvGpsStatus = findViewById(R.id.tvGpsStatus)
        tvClockStatus = findViewById(R.id.tvClockStatus)
        tvMusicTitle = findViewById(R.id.tvMusicTitle)
        tvMusicArtist = findViewById(R.id.tvMusicArtist)
        btnMusicAccess = findViewById(R.id.btnMusicAccess)

        tvNavDirection = findViewById(R.id.tvNavDirection)
        tvNavEta = findViewById(R.id.tvNavEta)
        tvNavStreet = findViewById(R.id.tvNavStreet)
        btnSimNav = findViewById(R.id.btnSimNav)
        tvLastAlertTime = findViewById(R.id.tvLastAlertTime)
        tvLastAlertSpeech = findViewById(R.id.tvLastAlertSpeech)
        tvAlertCount = findViewById(R.id.tvAlertCount)

        tvTtsBadge = findViewById(R.id.tvTtsBadge)
        tvTtsStatus = findViewById(R.id.tvTtsStatus)
        btnTestVoiceGeneral = findViewById(R.id.btnTestVoiceGeneral)
        btnTestEngHot = findViewById(R.id.btnTestEngHot)
        btnTestOverheat = findViewById(R.id.btnTestOverheat)
    }

    /** Android 15+ memaksa edge-to-edge: beri jarak konten dari status bar & navigation bar. */
    private fun applySystemBarInsets() {
        val content = findViewById<View>(R.id.contentRoot)
        val baseTop = content.paddingTop
        val baseBottom = content.paddingBottom
        ViewCompat.setOnApplyWindowInsetsListener(content) { v, insets ->
            val bars = insets.getInsets(
                WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout()
            )
            v.setPadding(v.paddingLeft, baseTop + bars.top, v.paddingRight, baseBottom + bars.bottom)
            insets
        }
    }

    private fun setupActions() {
        brandGroup.setOnClickListener { toyotaSplashView.playEntrance() }

        btnGrantPermissions.setOnClickListener { requestNeededPermissions() }

        btnMusicAccess.setOnClickListener {
            openNotificationAccessSettings()
        }

        btnSimNav.setOnClickListener {
            MidForegroundService.triggerNavSimulationStep(this)
        }

        chartEngineTemp.onScrubPointChanged = { pt ->
            scrubbedPoint = pt
            updateChartInspectCaption(MidStateStore.state.value)
        }

        btnCycleTrips.setOnClickListener {
            cycleBlackBoxTripSelection()
        }

        btnDemoChart.setOnClickListener {
            toggleDemoChart()
        }

        btnConnectionToggle.setOnClickListener {
            if (connectionActive) {
                MidForegroundService.stopService(this)
            } else if (!MidPermissions.hasBlePermissions(this)) {
                requestNeededPermissions()
            } else {
                MidForegroundService.startAutoConnect(this)
            }
        }

        btnTestVoiceGeneral.setOnClickListener {
            MidForegroundService.triggerVoiceTest(this, alertCode = null)
        }
        btnTestEngHot.setOnClickListener {
            MidForegroundService.triggerVoiceTest(this, alertCode = MidAlertType.ENG_HOT.code)
        }
        btnTestOverheat.setOnClickListener {
            MidForegroundService.triggerVoiceTest(this, alertCode = MidAlertType.OVERHEAT.code)
        }
    }

    private fun requestNeededPermissions() {
        permissionLauncher.launch(MidPermissions.requiredRuntimePermissions())
    }

    private fun loadSavedBlackBoxTripsIfEmpty() {
        if (MidStateStore.state.value.savedBlackBoxTrips.isNotEmpty()) return
        val file = File(filesDir, MidForegroundService.BLACK_BOX_FILENAME)
        val saved = BlackBoxCodec.loadFromFile(file)
        if (saved.isNotEmpty()) {
            MidStateStore.update { cur ->
                cur.copy(
                    savedBlackBoxTrips = saved,
                    selectedTripIndex = if (cur.activeBlackBoxTrip == null) 0 else cur.selectedTripIndex
                )
            }
        }
    }

    private fun cycleBlackBoxTripSelection() {
        chartEngineTemp.clearScrub()
        MidStateStore.update { st ->
            val count = st.savedBlackBoxTrips.size
            if (count == 0) {
                st.copy(selectedTripIndex = -1)
            } else {
                val next = when {
                    st.selectedTripIndex < 0 -> 0
                    st.selectedTripIndex + 1 < count -> st.selectedTripIndex + 1
                    else -> -1
                }
                st.copy(selectedTripIndex = next)
            }
        }
    }

    private fun toggleDemoChart() {
        chartEngineTemp.clearScrub()
        MidStateStore.update { st ->
            if (st.selectedTripIndex == -2) {
                val fallback = if (st.activeBlackBoxTrip != null || st.savedBlackBoxTrips.isEmpty()) -1 else 0
                st.copy(selectedTripIndex = fallback)
            } else {
                val demo = st.demoBlackBoxTrip ?: BlackBoxCodec.generateDemoTrip()
                st.copy(demoBlackBoxTrip = demo, selectedTripIndex = -2)
            }
        }
    }

    private fun openNotificationAccessSettings() {
        try {
            startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))
        } catch (_: Exception) {
            startActivity(Intent(Settings.ACTION_SETTINGS))
        }
    }

    private fun refreshPermissionBanner() {
        val missing = MidPermissions.missingPermissions(this)
        if (missing.isEmpty()) {
            cardPermissions.visibility = View.GONE
            return
        }
        cardPermissions.visibility = View.VISIBLE
        val groups = LinkedHashSet<String>()
        for (p in missing) {
            groups += when {
                p.contains("BLUETOOTH") -> "Perangkat sekitar"
                p.contains("LOCATION") -> "Lokasi"
                p.contains("NOTIFICATIONS") -> "Notifikasi"
                else -> p.substringAfterLast('.')
            }
        }
        tvPermissionInfo.text =
            "Izinkan akses ${groups.joinToString(", ")} agar aplikasi dapat terhubung ke dashboard dan menampilkan peringatan."
    }

    // ---------------------------------------------------------------- render

    private fun renderState(state: MidAppUiState) {
        renderConnection(state)
        renderEngineAndBlackBox(state)
        renderTrip(state)
        renderNavigation(state)
        renderMusic(state)
        renderAlerts(state)
        renderTts(state)
        renderDiscoveredDevices(state)
    }

    private fun renderConnection(state: MidAppUiState) {
        val status = state.connectionStatus
        val (dotColor, badge) = when (status) {
            BleConnectionStatus.CONNECTED -> COLOR_OK to "Terhubung"
            BleConnectionStatus.SCANNING -> COLOR_BUSY to "Mencari"
            BleConnectionStatus.CONNECTING -> COLOR_BUSY to "Menghubungkan"
            BleConnectionStatus.RECONNECTING -> COLOR_BUSY to "Menyambung ulang"
            BleConnectionStatus.BLUETOOTH_OFF -> COLOR_ERR to "Bluetooth mati"
            BleConnectionStatus.PERMISSION_MISSING -> COLOR_ERR to "Butuh izin"
            BleConnectionStatus.IDLE -> COLOR_IDLE to "Nonaktif"
        }
        (vStatusDot.background.mutate() as? GradientDrawable)?.setColor(dotColor)
        tvConnectionBadge.text = badge

        val connected = status == BleConnectionStatus.CONNECTED
        tvDeviceName.text = when {
            connected -> state.deviceName.takeIf { it.isNotBlank() && it != "-" } ?: "AvanzaMID"
            status == BleConnectionStatus.IDLE -> "Belum terhubung"
            else -> badge + "…"
        }
        tvStatusNote.text = state.statusNote

        tvMetricBond.text = when {
            state.bondStatus.contains("Bonded") -> "Tersanding"
            state.bondStatus.contains("Pairing...") -> "Proses"
            state.bondStatus.contains("Belum") -> "Belum"
            else -> "—"
        }
        tvMetricMtu.text = if (connected) "${state.negotiatedMtu} B" else "—"
        tvMetricChannel.text = when {
            !connected -> "—"
            state.txNotifyEnabled -> "Aktif"
            else -> "Mati"
        }

        connectionActive = state.serviceRunning && status != BleConnectionStatus.IDLE &&
            status != BleConnectionStatus.PERMISSION_MISSING &&
            status != BleConnectionStatus.BLUETOOTH_OFF
        if (connectionActive) {
            btnConnectionToggle.text = "Putuskan"
            btnConnectionToggle.setBackgroundResource(R.drawable.bg_btn_secondary)
            btnConnectionToggle.setTextColor(COLOR_TEXT)
        } else {
            btnConnectionToggle.text = "Hubungkan"
            btnConnectionToggle.setBackgroundResource(R.drawable.bg_btn_primary)
            btnConnectionToggle.setTextColor(COLOR_BG)
        }
    }

    private fun renderEngineAndBlackBox(state: MidAppUiState) {
        val localeId = Locale.forLanguageTag("id-ID")
        val tlm = state.liveTelemetry

        if (tlm == null) {
            tvEngineTempValue.text = "—"
            tvEngineTempValue.setTextColor(COLOR_TEXT)
            tvEngineTempUnit.visibility = View.VISIBLE
            tvEngineStatusBadge.text = if (state.connectionStatus == BleConnectionStatus.CONNECTED) {
                "Membaca sensor"
            } else {
                "Menunggu koneksi"
            }
            tvEngineStatusBadge.setTextColor(COLOR_MUTED)
            tvEngineMaxValue.text = "Maks —"
            tvCabinTemp.text = "—"
            tvCabinHumDew.text = "—"
            tvOilDistance.text = "—"
        } else {
            if (tlm.status == MidEngineStatus.ERR || tlm.engineTempC == null) {
                tvEngineTempValue.text = "ERR"
                tvEngineTempValue.setTextColor(COLOR_ERR)
                tvEngineTempUnit.visibility = View.GONE
            } else {
                tvEngineTempValue.text = String.format(localeId, "%.1f", tlm.engineTempC)
                tvEngineTempValue.setTextColor(COLOR_TEXT)
                tvEngineTempUnit.visibility = View.VISIBLE
            }

            val statusColor = when (tlm.status) {
                MidEngineStatus.NORMAL -> COLOR_OK
                MidEngineStatus.COLD, MidEngineStatus.WARMUP -> COLOR_TEXT
                MidEngineStatus.WARN -> COLOR_BUSY
                MidEngineStatus.OVERHEAT, MidEngineStatus.ERR -> COLOR_ERR
                MidEngineStatus.UNKNOWN -> COLOR_MUTED
            }
            tvEngineStatusBadge.text = tlm.status.labelId
            tvEngineStatusBadge.setTextColor(statusColor)

            tvEngineMaxValue.text = tlm.maxEngineTempC?.let {
                String.format(localeId, "Maks %.1f °C", it)
            } ?: "Maks —"

            tvCabinTemp.text = tlm.cabinTempC?.let {
                String.format(localeId, "%.1f °C", it)
            } ?: "—"

            tvCabinHumDew.text = if (tlm.cabinHumidityRh != null && tlm.cabinDewPointC != null) {
                String.format(localeId, "%.0f%% · %.1f°", tlm.cabinHumidityRh, tlm.cabinDewPointC)
            } else {
                "—"
            }

            tvOilDistance.text = tlm.oilDistanceKm?.let {
                if (it >= 100f) String.format(localeId, "%.0f km", it)
                else String.format(localeId, "%.1f km", it)
            } ?: "—"
        }

        // Pilih rekaman grafik yang sedang ditampilkan: Live (-1), Simulasi (-2), atau Riwayat (0..N-1)
        val savedCount = state.savedBlackBoxTrips.size
        val displayedTrip: BlackBoxTripRecord? = when {
            state.selectedTripIndex == -2 -> state.demoBlackBoxTrip
            state.selectedTripIndex in 0 until savedCount -> state.savedBlackBoxTrips[state.selectedTripIndex]
            else -> state.activeBlackBoxTrip
        }

        when {
            state.selectedTripIndex == -2 && displayedTrip != null -> {
                tvChartTitle.text = "Kurva suhu · Simulasi"
                btnDemoChart.text = "Tutup simulasi"
            }
            state.selectedTripIndex in 0 until savedCount && displayedTrip != null -> {
                val idxHuman = state.selectedTripIndex + 1
                tvChartTitle.text = "Riwayat ($idxHuman/$savedCount) · ${displayedTrip.startLabel}"
                btnDemoChart.text = "Simulasi kurva"
            }
            else -> {
                tvChartTitle.text = "Kurva suhu · Live"
                btnDemoChart.text = "Simulasi kurva"
            }
        }

        btnCycleTrips.text = when {
            savedCount == 0 -> "Riwayat (0)"
            state.selectedTripIndex in 0 until savedCount -> {
                if (state.selectedTripIndex + 1 < savedCount) {
                    "Riwayat berikutnya (${state.selectedTripIndex + 2}/$savedCount)"
                } else {
                    "Kembali ke Live"
                }
            }
            else -> "Lihat riwayat ($savedCount)"
        }

        if (displayedTrip == null || displayedTrip.points.isEmpty()) {
            tvChartStats.text = "Belum ada sampel"
            chartEngineTemp.setPoints(emptyList())
        } else {
            tvChartStats.text = String.format(
                localeId,
                "Rata %.1f° · Maks %.1f°",
                displayedTrip.avgEngineC,
                displayedTrip.maxEngineC
            )
            chartEngineTemp.setPoints(displayedTrip.points)
        }

        updateChartInspectCaption(state, displayedTrip)
    }

    private fun updateChartInspectCaption(
        state: MidAppUiState,
        resolvedTrip: BlackBoxTripRecord? = null
    ) {
        val localeId = Locale.forLanguageTag("id-ID")
        val pt = scrubbedPoint
        if (pt != null) {
            val mins = pt.elapsedSec / 60
            val secs = pt.elapsedSec % 60
            val cabPart = pt.cabinTempC?.let { String.format(localeId, " · Kabin %.1f°", it) } ?: ""
            tvChartInspect.text = String.format(
                localeId,
                "Menit %02d:%02d · Mesin %.1f °C%s · %.0f km/j",
                mins,
                secs,
                pt.engineTempC,
                cabPart,
                pt.speedKmh
            )
            tvChartInspect.setTextColor(COLOR_TEXT)
            return
        }

        tvChartInspect.setTextColor(COLOR_MUTED)
        val savedCount = state.savedBlackBoxTrips.size
        val trip = resolvedTrip ?: when {
            state.selectedTripIndex == -2 -> state.demoBlackBoxTrip
            state.selectedTripIndex in 0 until savedCount -> state.savedBlackBoxTrips[state.selectedTripIndex]
            else -> state.activeBlackBoxTrip
        }

        if (trip == null || trip.points.isEmpty()) {
            tvChartInspect.text = "Rekaman Black Box tersimpan otomatis setiap selesai berkendara."
        } else {
            val durMin = (trip.durationSec / 60).coerceAtLeast(0)
            val durSec = trip.durationSec % 60
            tvChartInspect.text = String.format(
                localeId,
                "Durasi %02d:%02d · %.1f km · Puncak %.0f km/j · Geser grafik untuk detail",
                durMin,
                durSec,
                trip.distanceKm,
                trip.maxSpeedKmh
            )
        }
    }

    private fun renderTrip(state: MidAppUiState) {
        val kmh = if (state.gpsState == GpsState.ACTIVE) state.speedKmh else 0f
        tvSpeedValue.text = kmh.roundToInt().toString()
        tvTripValue.text = String.format(Locale.forLanguageTag("id-ID"), "%.1f km", state.tripMeters / 1000f)

        val (gpsText, gpsColor) = when (state.gpsState) {
            GpsState.OFF -> "Nonaktif" to COLOR_MUTED
            GpsState.NO_PERMISSION -> "Izin lokasi diperlukan" to COLOR_BUSY
            GpsState.DISABLED -> "Lokasi HP mati" to COLOR_ERR
            GpsState.SEARCHING -> "Mencari sinyal" to COLOR_BUSY
            GpsState.ACTIVE -> "Akurasi ${state.gpsAccuracyM.roundToInt()} m" to COLOR_TEXT
        }
        tvGpsStatus.text = gpsText
        tvGpsStatus.setTextColor(gpsColor)

        val connected = state.connectionStatus == BleConnectionStatus.CONNECTED
        val clock = state.clockLastSent
        when {
            connected && clock != null -> {
                tvClockStatus.text = "Sinkron · ${clock.substring(0, 5)}"
                tvClockStatus.setTextColor(COLOR_TEXT)
            }
            connected -> {
                tvClockStatus.text = "Menyinkronkan"
                tvClockStatus.setTextColor(COLOR_BUSY)
            }
            else -> {
                tvClockStatus.text = "Menunggu koneksi"
                tvClockStatus.setTextColor(COLOR_MUTED)
            }
        }
    }

    private fun renderNavigation(state: MidAppUiState) {
        if (!state.musicAccessGranted && !state.navSimulated) {
            tvNavDirection.text = "Akses navigasi belum aktif"
            tvNavEta.text = "Perlu izin"
            tvNavEta.setTextColor(COLOR_BUSY)
            tvNavStreet.text = "Aktifkan akses notifikasi pada kartu Musik di bawah untuk membaca arah Google Maps."
            btnSimNav.text = "Uji arah di OLED"
            return
        }

        if (!state.navActive) {
            tvNavDirection.text = "Tidak ada rute aktif"
            tvNavEta.text = "Siaga"
            tvNavEta.setTextColor(COLOR_MUTED)
            tvNavStreet.text = "Mulai navigasi di Google Maps untuk menampilkan arah belokan di OLED."
            btnSimNav.text = "Uji arah di OLED"
            return
        }

        val dirLabel = state.navDirection.labelId
        tvNavDirection.text = if (state.navDistance.isNotBlank()) {
            "$dirLabel · ${state.navDistance}"
        } else {
            dirLabel
        }
        tvNavStreet.text = state.navStreet.ifBlank { "Ikuti rute" }

        if (state.navSimulated) {
            tvNavEta.text = if (state.navEta.isNotBlank()) "Simulasi · ${state.navEta}" else "Simulasi"
            tvNavEta.setTextColor(COLOR_BUSY)
            btnSimNav.text = "Belokan uji berikutnya"
        } else {
            tvNavEta.text = state.navEta.ifBlank { "Aktif" }
            tvNavEta.setTextColor(COLOR_OK)
            btnSimNav.text = "Uji arah di OLED"
        }
    }

    private fun renderMusic(state: MidAppUiState) {
        if (!state.musicAccessGranted) {
            tvMusicTitle.text = "Info lagu belum aktif"
            tvMusicArtist.text = "Izinkan akses notifikasi agar judul lagu tampil di dashboard."
            tvMusicArtist.maxLines = 2
            btnMusicAccess.visibility = View.VISIBLE
            return
        }
        btnMusicAccess.visibility = View.GONE
        tvMusicArtist.maxLines = 1
        if (state.musicTitle.isBlank() && state.musicArtist.isBlank()) {
            tvMusicTitle.text = "Tidak ada yang diputar"
            tvMusicArtist.text = "Judul dan artis tampil di dashboard"
        } else {
            tvMusicTitle.text = state.musicTitle.ifBlank { "Tanpa judul" }
            tvMusicArtist.text = listOf(state.musicArtist, state.musicSource)
                .filter { it.isNotBlank() }
                .joinToString(" · ")
        }
    }

    private fun renderAlerts(state: MidAppUiState) {
        if (state.alertCount == 0) {
            tvLastAlertTitle.text = "Tidak ada peringatan"
            tvLastAlertTitle.setTextColor(COLOR_TEXT)
            tvLastAlertTime.text = ""
            tvLastAlertSpeech.text = "Kondisi mesin akan dipantau selama terhubung."
        } else {
            // Format sumber: "KODE — Judul"; tampilkan judulnya saja agar bersih
            val title = state.lastAlertCode.substringAfter(" — ", state.lastAlertCode)
            tvLastAlertTitle.text = title
            tvLastAlertTitle.setTextColor(COLOR_TEXT)
            tvLastAlertTime.text = state.lastAlertTimestamp.takeIf { it != "-" } ?: ""
            tvLastAlertSpeech.text = state.lastAlertSpeech
        }
        tvAlertCount.text = state.alertCount.toString()
    }

    private fun renderTts(state: MidAppUiState) {
        val label = state.ttsStatusLabel
        when {
            !state.serviceRunning && !state.ttsReady -> {
                tvTtsBadge.text = "Siaga"
                tvTtsBadge.setTextColor(COLOR_MUTED)
                tvTtsStatus.text = "Bahasa Indonesia · Musik diredam otomatis"
            }
            state.ttsReady && label.contains("belum diunduh") -> {
                tvTtsBadge.text = "Perlu paket suara"
                tvTtsBadge.setTextColor(COLOR_BUSY)
                tvTtsStatus.text = "Unduh suara Bahasa Indonesia di Pengaturan > Text-to-speech."
            }
            state.ttsReady -> {
                tvTtsBadge.text = "Aktif"
                tvTtsBadge.setTextColor(COLOR_OK)
                tvTtsStatus.text = "Bahasa Indonesia · Musik diredam otomatis"
            }
            label.startsWith("Gagal") -> {
                tvTtsBadge.text = "Gagal"
                tvTtsBadge.setTextColor(COLOR_ERR)
                tvTtsStatus.text = label
            }
            else -> {
                tvTtsBadge.text = "Menyiapkan"
                tvTtsBadge.setTextColor(COLOR_MUTED)
                tvTtsStatus.text = "Bahasa Indonesia · Musik diredam otomatis"
            }
        }
    }

    private fun renderDiscoveredDevices(state: MidAppUiState) {
        val devices = state.discoveredDevices
        val show = state.connectionStatus != BleConnectionStatus.CONNECTED && devices.isNotEmpty()
        groupDevices.visibility = if (show) View.VISIBLE else View.GONE
        if (!show) {
            lastRenderedDeviceKeys = ""
            return
        }

        val key = devices.joinToString("|") { "${it.address}:${it.bonded}:${it.rssi / 5}" }
        if (key == lastRenderedDeviceKeys) return
        lastRenderedDeviceKeys = key

        containerDevices.removeAllViews()
        val d = resources.displayMetrics.density
        devices.forEachIndexed { index, dev ->
            if (index > 0) {
                containerDevices.addView(View(this).apply {
                    setBackgroundColor(COLOR_DIVIDER)
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT, (1 * d).toInt().coerceAtLeast(1)
                    )
                })
            }
            containerDevices.addView(buildDeviceRow(dev, d))
        }
    }

    private fun buildDeviceRow(dev: DiscoveredBleDevice, d: Float): View {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = (60 * d).toInt()
            setPadding(0, (8 * d).toInt(), 0, (8 * d).toInt())
        }

        val texts = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        texts.addView(TextView(this).apply {
            text = dev.name
            setTextColor(COLOR_TEXT)
            textSize = 15f
            maxLines = 1
        })
        texts.addView(TextView(this).apply {
            val parts = mutableListOf(if (dev.bonded) "Tersimpan" else "Baru")
            if (dev.rssi != 0) parts += "${dev.rssi} dBm"
            text = parts.joinToString(" · ")
            setTextColor(COLOR_MUTED)
            textSize = 12f
        })

        val btn = Button(this, null, 0, android.R.style.Widget_DeviceDefault_Button_Borderless).apply {
            text = if (dev.bonded) "Sambung" else "Pasangkan"
            isAllCaps = false
            textSize = 13f
            setTextColor(COLOR_TEXT)
            setBackgroundResource(R.drawable.bg_btn_secondary)
            stateListAnimator = null
            minWidth = 0
            minHeight = 0
            minimumWidth = 0
            minimumHeight = 0
            setPadding((16 * d).toInt(), 0, (16 * d).toInt(), 0)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, (36 * d).toInt()
            )
            setOnClickListener {
                MidForegroundService.connectDevice(
                    this@MainActivity, address = dev.address, initiateBond = !dev.bonded
                )
            }
        }

        row.addView(texts)
        row.addView(btn)
        return row
    }

    private companion object {
        val COLOR_BG = Color.parseColor("#09090B")
        val COLOR_TEXT = Color.parseColor("#F4F4F5")
        val COLOR_MUTED = Color.parseColor("#71717A")
        val COLOR_DIVIDER = Color.parseColor("#1E1E23")
        val COLOR_OK = Color.parseColor("#10B981")
        val COLOR_BUSY = Color.parseColor("#F59E0B")
        val COLOR_ERR = Color.parseColor("#EF4444")
        val COLOR_IDLE = Color.parseColor("#52525B")
    }
}
