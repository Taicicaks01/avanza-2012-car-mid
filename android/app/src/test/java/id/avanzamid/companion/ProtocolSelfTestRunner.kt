package id.avanzamid.companion

import id.avanzamid.companion.protocol.AlertSpeechPolicy
import id.avanzamid.companion.protocol.BleLineReassembler
import id.avanzamid.companion.protocol.MidAlertType
import id.avanzamid.companion.protocol.MidEngineStatus
import id.avanzamid.companion.protocol.MidNavDirection
import id.avanzamid.companion.protocol.MidProtocol
import id.avanzamid.companion.telemetry.BlackBoxCodec
import id.avanzamid.companion.telemetry.BlackBoxSessionEngine
import id.avanzamid.companion.telemetry.GpsFix
import id.avanzamid.companion.telemetry.GpsSpeedFilter
import id.avanzamid.companion.telemetry.MusicDedupe
import id.avanzamid.companion.telemetry.NavigationNotificationParser
import id.avanzamid.companion.telemetry.PendingDistance
import java.nio.charset.StandardCharsets

fun main() {
    testAlertParsingAndIndonesianTts()
    testFragmentedBleStreamAndOverflowRecovery()
    testAlertCooldownAndOverheatEscalation()
    testOutgoingFrameFormattingAndUtf8Truncation()
    testGpsAccuracyAndJitterFilter()
    testGpsImplausibleJumpRejected()
    testPendingDistanceAndMusicDedupe()
    testNavFrameFormattingAndTruncation()
    testGoogleMapsNotificationParser()
    testTelemetryLineParsing()
    testBlackBoxEnginePeakPreservingAndCodec()
    println("=== ALL ANDROID PROTOCOL, TTS, TELEMETRY, NAV & BLACK BOX UNIT TESTS PASSED (11/11) ===")
}

private fun assertTrue(cond: Boolean, msg: String) {
    if (!cond) throw AssertionError("TEST FAILED: $msg")
}

private fun <T> assertEquals(expected: T, actual: T, msg: String) {
    if (expected != actual) {
        throw AssertionError("TEST FAILED ($msg): expected=<$expected> actual=<$actual>")
    }
}

private fun testAlertParsingAndIndonesianTts() {
    assertEquals(MidAlertType.ENG_HOT, MidProtocol.parseAlertLine("ALT|ENG_HOT"), "ENG_HOT")
    assertEquals(MidAlertType.OVERHEAT, MidProtocol.parseAlertLine("ALT|OVERHEAT"), "OVERHEAT")
    assertEquals(MidAlertType.TEMP_RISE, MidProtocol.parseAlertLine("ALT|TEMP_RISE"), "TEMP_RISE")
    assertEquals(MidAlertType.SENSOR_ERR, MidProtocol.parseAlertLine("ALT|SENSOR_ERR"), "SENSOR_ERR")
    assertEquals(MidAlertType.FATIGUE, MidProtocol.parseAlertLine("ALT|FATIGUE"), "FATIGUE")
    assertEquals(MidAlertType.OIL, MidProtocol.parseAlertLine("ALT|OIL"), "OIL")
    assertEquals(MidAlertType.LOW_BATT, MidProtocol.parseAlertLine("ALT|LOW_BATT"), "LOW_BATT")

    assertEquals(null, MidProtocol.parseAlertLine("ALT|UNKNOWN"), "Unknown code rejected")
    assertEquals(null, MidProtocol.parseAlertLine("SPD|50|10"), "Non-ALT rejected")
    assertEquals(null, MidProtocol.parseAlertLine("ALT|OVERHEAT|EXTRA"), "Extra pipe rejected")

    for (type in MidAlertType.entries) {
        assertTrue(type.speechIndonesian.isNotBlank(), "Indonesian speech present for ${type.code}")
    }
}

private fun testFragmentedBleStreamAndOverflowRecovery() {
    val reassembler = BleLineReassembler()

    // 1. Paket ALT terpotong menjadi 3 notifikasi BLE kecil + CRLF
    assertTrue(reassembler.feedChunk("ALT|".toByteArray()).isEmpty(), "chunk 1 partial")
    assertTrue(reassembler.feedChunk("OVER".toByteArray()).isEmpty(), "chunk 2 partial")
    val done = reassembler.feedChunk("HEAT\r\nALT|OIL\n".toByteArray())
    assertEquals(listOf("ALT|OVERHEAT", "ALT|OIL"), done, "Reassembled 2 frames")

    // 2. Baris rusak > 128 byte tanpa '\n' wajib dibuang bersih tanpa merusak frame berikutnya
    val garbage = "X".repeat(170).toByteArray(StandardCharsets.UTF_8)
    assertTrue(reassembler.feedChunk(garbage).isEmpty(), "overflow discarded")
    val afterOverflow = reassembler.feedChunk("\nALT|ENG_HOT\n".toByteArray(StandardCharsets.UTF_8))
    assertEquals(listOf("ALT|ENG_HOT"), afterOverflow, "Recovered cleanly after overflow")
}

private fun testAlertCooldownAndOverheatEscalation() {
    val policy = AlertSpeechPolicy()

    // Pertama kali ENG_HOT muncul -> ucapkan
    assertTrue(policy.shouldSpeak(MidAlertType.ENG_HOT, nowMs = 1_000L), "Initial ENG_HOT speaks")

    // Duplikat ENG_HOT 5 detik kemudian -> ditahan anti-spam cooldown
    assertTrue(!policy.shouldSpeak(MidAlertType.ENG_HOT, nowMs = 6_000L), "Duplicate ENG_HOT suppressed")

    // Eskalasi ke OVERHEAT 2 detik kemudian -> WAJIB langsung diucapkan & memotong antrean (flush)
    assertTrue(policy.shouldSpeak(MidAlertType.OVERHEAT, nowMs = 8_000L), "Escalation OVERHEAT speaks immediately")
    assertTrue(policy.shouldFlushQueue(MidAlertType.OVERHEAT), "OVERHEAT flushes TTS queue")

    // Setelah melewati cooldown ENG_HOT (45 detik), boleh diucapkan lagi
    assertTrue(policy.shouldSpeak(MidAlertType.ENG_HOT, nowMs = 50_000L), "ENG_HOT speaks after cooldown")
}

private fun testOutgoingFrameFormattingAndUtf8Truncation() {
    assertEquals("TIME|08:05:09\n", MidProtocol.formatTimeFrame(8, 5, 9), "TIME format")
    assertEquals("SPD|62.5|17.4\n", MidProtocol.formatSpeedFrame(62.5f, 17.4f), "SPD format")

    // Sanitasi pipa '|' dan newline di dalam judul lagu + pemotongan UTF-8 multi-byte aman <= 48/36 byte
    val dirtyTitle = "Separuh|Aku\nLive — " + "🔥".repeat(15)
    val dirtyArtist = "NOAH | Official\r\nBand Dengan Nama Sangat Panjang Sekali"
    val frame = MidProtocol.formatMusicFrame(dirtyTitle, dirtyArtist)

    assertTrue(frame.startsWith("MUS|") && frame.endsWith("\n"), "MUS framing")
    val body = frame.removePrefix("MUS|").removeSuffix("\n")
    val parts = body.split('|')
    assertEquals(2, parts.size, "Exactly one pipe delimiter between title & artist")
    assertTrue(parts[0].toByteArray(StandardCharsets.UTF_8).size <= MidProtocol.MAX_TITLE_BYTES, "Title <= 48 UTF-8 bytes")
    assertTrue(parts[1].toByteArray(StandardCharsets.UTF_8).size <= MidProtocol.MAX_ARTIST_BYTES, "Artist <= 36 UTF-8 bytes")
}


// ---------------------------------------------------------------- Tahap 8: telemetri

/** 1 derajat lintang ~ 111 195 m; helper untuk menggeser titik ke utara sejauh `meters`. */
private fun northOf(lat: Double, meters: Double): Double = lat + meters / 111_195.0

private fun testGpsAccuracyAndJitterFilter() {
    val f = GpsSpeedFilter()
    val lat0 = -6.2000
    val lon0 = 106.8000

    // Titik pertama akurasi buruk (40 m) -> ditolak, tidak jadi acuan
    assertEquals(null, f.accept(GpsFix(lat0, lon0, 40f, 0f, 0L)), "Poor accuracy rejected")
    // Tanpa data akurasi -> ditolak
    assertEquals(null, f.accept(GpsFix(lat0, lon0, null, 0f, 0L)), "Missing accuracy rejected")

    // Titik pertama bagus -> acuan, jarak 0
    val first = f.accept(GpsFix(lat0, lon0, 5f, 0f, 1_000L))!!
    assertEquals(0f, first.deltaMeters, "First fix has zero distance")

    // Diam dengan jitter 3 m -> kecepatan 0, jarak 0 (tidak menumpuk)
    for (i in 1..10) {
        val s = f.accept(GpsFix(northOf(lat0, if (i % 2 == 0) 3.0 else -3.0), lon0, 5f, 0.3f, 1_000L + i * 1_000L))!!
        assertEquals(0f, s.speedKmh, "Stationary speed is 0 (iter $i)")
        assertEquals(0f, s.deltaMeters, "Stationary jitter adds no distance (iter $i)")
    }

    // Mulai bergerak 15 m/s (54 km/h): 15 m per detik dari acuan terakhir
    var lat = lat0
    var t = 11_000L
    var total = 0f
    for (i in 1..5) {
        lat = northOf(lat, 15.0)
        t += 1_000L
        val s = f.accept(GpsFix(lat, lon0, 6f, 15f, t))!!
        assertTrue(kotlin.math.abs(s.speedKmh - 54f) < 0.01f, "Speed 54 km/h (iter $i): ${s.speedKmh}")
        total += s.deltaMeters
    }
    assertTrue(kotlin.math.abs(total - 75f) < 1.0f, "5 x 15 m = ~75 m, got $total")

    // Di tengah jalan ada titik akurasi buruk -> ditolak tanpa merusak akumulasi berikutnya
    assertEquals(null, f.accept(GpsFix(northOf(lat, 200.0), lon0, 60f, 15f, t + 1_000L)), "Bad mid-route fix rejected")
    val resumed = f.accept(GpsFix(northOf(lat, 30.0), lon0, 6f, 15f, t + 2_000L))!!
    assertTrue(kotlin.math.abs(resumed.deltaMeters - 30f) < 1.0f, "Distance resumes from last good fix")
}

private fun testGpsImplausibleJumpRejected() {
    val f = GpsSpeedFilter()
    val lat0 = -6.2000
    val lon0 = 106.8000
    f.accept(GpsFix(lat0, lon0, 5f, 10f, 0L))
    // Lompat 500 m dalam 1 detik (1800 km/h) -> ditolak & tidak menambah jarak
    assertEquals(null, f.accept(GpsFix(northOf(lat0, 500.0), lon0, 5f, null, 1_000L)), "Teleport rejected")
    // Titik berikutnya dihitung dari posisi baru (acuan direset)
    val next = f.accept(GpsFix(northOf(lat0, 510.0), lon0, 5f, 10f, 2_000L))!!
    assertTrue(kotlin.math.abs(next.deltaMeters - 10f) < 1.0f, "Resumes from new anchor: ${next.deltaMeters}")

    // Haversine sanity: 1 derajat lintang ~ 111.2 km
    val d = GpsSpeedFilter.haversineMeters(0.0, 0.0, 1.0, 0.0)
    assertTrue(kotlin.math.abs(d - 111_195.0) < 50.0, "Haversine 1 deg = ~111.2 km: $d")
}

private fun testPendingDistanceAndMusicDedupe() {
    val p = PendingDistance(capMeters = 1_000f)
    p.add(12.5f)
    p.add(-3f) // diabaikan
    p.add(7.5f)
    assertEquals(20f, p.take(), "Pending accumulates & take() drains")
    assertEquals(0f, p.pendingMeters, "Empty after take")
    p.restore(20f) // kirim gagal -> dikembalikan
    p.add(2_000f)
    assertEquals(1_000f, p.pendingMeters, "Pending capped")

    val m = MusicDedupe()
    assertTrue(m.shouldSend("Lagu A", "Artis"), "First track sent")
    assertTrue(!m.shouldSend("Lagu A", "Artis"), "Same track not resent")
    assertTrue(m.shouldSend("Lagu B", "Artis"), "New track sent")
    m.invalidate()
    assertTrue(m.shouldSend("Lagu B", "Artis"), "Resent after reconnect")
    assertEquals("MUS||\n", MidProtocol.formatMusicFrame("", ""), "Empty MUS when nothing playing")
}


// ---------------------------------------------------------------- Tahap 9 (Fase 2.1): navigasi

private fun testNavFrameFormattingAndTruncation() {
    assertEquals("NAV|OFF\n", MidProtocol.formatNavFrame(MidNavDirection.OFF, "150 m", "Jl. X"), "NAV OFF")

    val frame = MidProtocol.formatNavFrame(
        direction = MidNavDirection.LEFT,
        rawDistance = "150 m",
        rawStreet = "Jl. Gatot|Subroto\nBarat — Nama Jalan Sangat Panjang Sekali Melebihi Batas",
        rawEta = "12 mnt"
    )
    assertTrue(frame.startsWith("NAV|L|150 m|") && frame.endsWith("|12 mnt\n"), "NAV frame structure: $frame")
    val parts = frame.removePrefix("NAV|").removeSuffix("\n").split('|')
    assertEquals(4, parts.size, "Exactly 4 pipe-separated fields after NAV|")
    assertTrue(
        parts[2].toByteArray(StandardCharsets.UTF_8).size <= MidProtocol.MAX_NAV_STREET_BYTES,
        "Street UTF-8 truncated <= 44 bytes"
    )
    assertTrue(
        frame.removeSuffix("\n").toByteArray(StandardCharsets.UTF_8).size <= MidProtocol.MAX_LINE_BYTES,
        "Total NAV frame <= 128 bytes"
    )
}

private fun testGoogleMapsNotificationParser() {
    val mapsPkg = "com.google.android.apps.maps"

    // 1. Format Bahasa Indonesia: Title = jarak, Text = manuver + jalan, SubText = ETA
    val s1 = NavigationNotificationParser.parse(
        packageName = mapsPkg,
        isOngoing = true,
        category = "navigation",
        title = "150 m",
        text = "Belok kiri ke Jl. Bypass Ngurah Rai",
        subText = "12 mnt · 5,4 km · Tiba 18.45"
    )!!
    assertEquals(MidNavDirection.LEFT, s1.direction, "Belok kiri detected")
    assertEquals("150 m", s1.distance, "Distance 150 m")
    assertEquals("Jl. Bypass Ngurah Rai", s1.street, "Prefix stripped cleanly")
    assertEquals("12 mnt", s1.eta, "ETA 12 mnt")

    // 2. Format ketika teks singkat hanya berisi nama jalan (arah diambil dari iconHint / bigText)
    val s2 = NavigationNotificationParser.parse(
        packageName = mapsPkg,
        isOngoing = true,
        category = "navigation",
        title = "200 m",
        text = "Jl. Sunset Road",
        subText = "Tiba 19.10",
        iconHint = MidNavDirection.RIGHT
    )!!
    assertEquals(MidNavDirection.RIGHT, s2.direction, "Icon hint fallback RIGHT")
    assertEquals("200 m", s2.distance, "Distance 200 m")
    assertEquals("Jl. Sunset Road", s2.street, "Street preserved")
    assertEquals("19:10", s2.eta, "Clock ETA normalized")

    // 3. Putar balik, bundaran, belok tajam, & tiba (Bahasa Indonesia & Inggris)
    val sUturn = NavigationNotificationParser.parse(
        packageName = mapsPkg,
        isOngoing = true,
        category = "navigation",
        title = "Putar balik di Jl. Imam Bonjol",
        text = "60 meter"
    )!!
    assertEquals(MidNavDirection.UTURN, sUturn.direction, "U-turn ID")
    assertEquals("60 m", sUturn.distance, "60 meter compacted to 60 m")

    val sSharpEn = NavigationNotificationParser.parse(
        packageName = mapsPkg,
        isOngoing = true,
        category = "navigation",
        title = "80 m · Turn sharp left onto Main St",
        text = "",
        subText = "5 min"
    )!!
    assertEquals(MidNavDirection.SHARP_LEFT, sSharpEn.direction, "Sharp left EN priority over plain left")
    assertEquals("Main St", sSharpEn.street, "English prefix stripped")

    // 4. Notifikasi non-rute (promo / berbagi lokasi / tidak ongoing) WAJIB ditolak
    assertEquals(
        null,
        NavigationNotificationParser.parse(
            packageName = mapsPkg,
            isOngoing = false,
            category = "recommendation",
            title = "Kemacetan di sekitar Anda",
            text = "Jl. Sudirman padat"
        ),
        "Non-ongoing promo rejected"
    )
    assertEquals(
        null,
        NavigationNotificationParser.parse(
            packageName = mapsPkg,
            isOngoing = true,
            category = "status",
            title = "Berbagi lokasi aktif",
            text = "1 kontak dapat melihat lokasi Anda"
        ),
        "Location sharing ongoing notification rejected"
    )
}


// ---------------------------------------------------------------- Tahap 10 (Fase 2.2): TLM & Black Box

private fun testTelemetryLineParsing() {
    val ok = MidProtocol.parseTelemetryLine("TLM|84.2|NORMAL|91.5|27.8|68|21.3|1240.5")!!
    assertEquals(MidEngineStatus.NORMAL, ok.status, "NORMAL status")
    assertTrue(kotlin.math.abs((ok.engineTempC ?: 0f) - 84.2f) < 0.01f, "Engine temp 84.2")
    assertTrue(kotlin.math.abs((ok.maxEngineTempC ?: 0f) - 91.5f) < 0.01f, "Max temp 91.5")
    assertTrue(kotlin.math.abs((ok.cabinTempC ?: 0f) - 27.8f) < 0.01f, "Cabin temp 27.8")
    assertTrue(kotlin.math.abs((ok.cabinHumidityRh ?: 0f) - 68f) < 0.01f, "Cabin RH 68")
    assertTrue(kotlin.math.abs((ok.cabinDewPointC ?: 0f) - 21.3f) < 0.01f, "Dew point 21.3")
    assertTrue(kotlin.math.abs((ok.oilDistanceKm ?: 0f) - 1240.5f) < 0.01f, "Oil km 1240.5")

    val err = MidProtocol.parseTelemetryLine("TLM|ERR|ERR|91.5|--|--|--|1240.5")!!
    assertEquals(MidEngineStatus.ERR, err.status, "ERR status")
    assertEquals(null, err.engineTempC, "Engine temp null on ERR")
    assertEquals(null, err.cabinTempC, "Cabin temp null on --")
    assertEquals(null, err.cabinDewPointC, "Dew point null on --")

    assertEquals(null, MidProtocol.parseTelemetryLine("TLM|84.2|BROKEN"), "Malformed TLM rejected")
}

private fun testBlackBoxEnginePeakPreservingAndCodec() {
    // Kapasitas kecil (12 titik) untuk menguji pemadatan otomatis (decimation) tetap menjaga puncak panas!
    val engine = BlackBoxSessionEngine(sampleIntervalMs = 2_000L, maxPoints = 12)
    val epoch0 = 1_700_000_000_000L

    for (i in 0..30) {
        val temp = if (i == 17) 101.4f else (80f + (i % 5))
        val spd = 45f + (i % 20)
        engine.onTelemetrySample(
            nowEpochMs = epoch0,
            nowElapsedMs = i * 2_000L,
            labelFormatter = { "17 Des 18:30" },
            engineTempC = temp,
            cabinTempC = 27.5f,
            speedKmh = spd,
            cumulativeTripMeters = i * 25f
        )
    }

    val finished = engine.finalizeTrip(nowElapsedMs = 62_000L)!!
    assertTrue(finished.points.size <= 12, "Compacted within maxPoints: ${finished.points.size}")
    assertTrue(kotlin.math.abs(finished.maxEngineC - 101.4f) < 0.01f, "Max engine temp 101.4 preserved")
    assertTrue(
        finished.points.any { kotlin.math.abs(it.engineTempC - 101.4f) < 0.01f },
        "Peak 101.4 point retained in chart curve after decimation"
    )
    assertEquals(1, finished.hotEvents, "Hot event (>=98C) counted")
    assertTrue(kotlin.math.abs(finished.distanceKm - 0.75f) < 0.01f, "Trip distance 750m = 0.75 km")

    // Uji serialisasi & deserialisasi disk (BlackBoxCodec)
    val encoded = BlackBoxCodec.encodeTrip(finished)
    val decoded = BlackBoxCodec.decodeTrip(encoded)!!
    assertEquals(finished.id, decoded.id, "Round-trip ID")
    assertEquals(finished.startLabel, decoded.startLabel, "Round-trip label")
    assertEquals(finished.points.size, decoded.points.size, "Round-trip points size")
    assertTrue(kotlin.math.abs(decoded.maxEngineC - 101.4f) < 0.01f, "Round-trip maxEngineC")
}
