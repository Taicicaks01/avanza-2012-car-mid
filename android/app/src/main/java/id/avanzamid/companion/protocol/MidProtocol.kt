package id.avanzamid.companion.protocol

import java.nio.charset.StandardCharsets
import java.util.Locale
import java.util.UUID

enum class MidAlertType(
    val code: String,
    val severity: Int,
    val cooldownMs: Long,
    val titleId: String,
    val speechIndonesian: String
) {
    ENG_HOT(
        code = "ENG_HOT",
        severity = 3,
        cooldownMs = 45_000L,
        titleId = "Suhu Mesin Panas (WARNING)",
        speechIndonesian = "Peringatan, suhu mesin panas."
    ),
    OVERHEAT(
        code = "OVERHEAT",
        severity = 4,
        cooldownMs = 25_000L,
        titleId = "BAHAYA OVERHEAT!",
        speechIndonesian = "Bahaya! Mesin overheat, segera menepi."
    ),
    TEMP_RISE(
        code = "TEMP_RISE",
        severity = 2,
        cooldownMs = 45_000L,
        titleId = "Suhu Mesin Naik Cepat",
        speechIndonesian = "Peringatan, suhu mesin naik terlalu cepat."
    ),
    SENSOR_ERR(
        code = "SENSOR_ERR",
        severity = 3,
        cooldownMs = 60_000L,
        titleId = "Sensor NTC Bermasalah",
        speechIndonesian = "Perhatian, sensor suhu mesin bermasalah."
    ),
    FATIGUE(
        code = "FATIGUE",
        severity = 1,
        cooldownMs = 120_000L,
        titleId = "Pengingat Istirahat 2 Jam",
        speechIndonesian = "Anda sudah berkendara dua jam, silakan beristirahat."
    ),
    OIL(
        code = "OIL",
        severity = 1,
        cooldownMs = 180_000L,
        titleId = "Waktunya Ganti Oli",
        speechIndonesian = "Pengingat, sudah waktunya ganti oli mesin."
    ),
    LOW_BATT(
        code = "LOW_BATT",
        severity = 2,
        cooldownMs = 90_000L,
        titleId = "Tegangan Aki Rendah",
        speechIndonesian = "Peringatan, tegangan aki rendah."
    );

    companion object {
        fun fromToken(token: String): MidAlertType? {
            val clean = token.trim().uppercase(Locale.ROOT)
            return entries.firstOrNull { it.code == clean }
        }
    }
}

enum class MidNavDirection(val token: String, val labelId: String) {
    OFF("OFF", "Tidak ada rute"),
    STRAIGHT("STR", "Lurus"),
    LEFT("L", "Belok kiri"),
    RIGHT("R", "Belok kanan"),
    SLIGHT_LEFT("SL", "Serong kiri"),
    SLIGHT_RIGHT("SR", "Serong kanan"),
    SHARP_LEFT("HL", "Tajam kiri"),
    SHARP_RIGHT("HR", "Tajam kanan"),
    UTURN("UT", "Putar balik"),
    ROUNDABOUT("RND", "Bundaran"),
    MERGE("MRG", "Gabung jalur"),
    ARRIVE("END", "Tiba di tujuan")
}

enum class MidEngineStatus(val token: String, val labelId: String) {
    UNKNOWN("--", "Menunggu data"),
    COLD("COLD", "Dingin"),
    WARMUP("WARMUP", "Pemanasan"),
    NORMAL("NORMAL", "Normal"),
    WARN("WARN", "Suhu panas"),
    OVERHEAT("OVERHEAT", "Overheat"),
    ERR("ERR", "Sensor error");

    companion object {
        fun fromToken(raw: String): MidEngineStatus {
            return when (raw.trim().uppercase(Locale.ROOT)) {
                "COLD" -> COLD
                "WARMUP" -> WARMUP
                "NORMAL" -> NORMAL
                "WARN", "WARNING" -> WARN
                "OVERHEAT" -> OVERHEAT
                "ERR", "SENSOR_ERR" -> ERR
                else -> UNKNOWN
            }
        }
    }
}

data class LiveTelemetrySnapshot(
    val engineTempC: Float?,
    val status: MidEngineStatus,
    val maxEngineTempC: Float?,
    val cabinTempC: Float?,
    val cabinHumidityRh: Float?,
    val cabinDewPointC: Float?,
    val oilDistanceKm: Float?
)

object MidProtocol {
    const val DEVICE_NAME: String = "AvanzaMID"

    val SERVICE_UUID: UUID = UUID.fromString("41565A32-3031-3200-8000-00805F9B34FB")
    val RX_CHAR_UUID: UUID = UUID.fromString("41565A32-3031-3201-8000-00805F9B34FB")
    val TX_CHAR_UUID: UUID = UUID.fromString("41565A32-3031-3202-8000-00805F9B34FB")
    val CCCD_UUID: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")

    const val TARGET_MTU: Int = 247
    const val MAX_LINE_BYTES: Int = 128
    const val MAX_TITLE_BYTES: Int = 48
    const val MAX_ARTIST_BYTES: Int = 36
    const val MAX_NAV_DIST_BYTES: Int = 12
    const val MAX_NAV_STREET_BYTES: Int = 44
    const val MAX_NAV_ETA_BYTES: Int = 16

    /**
     * Mem-parse satu baris teks dari karakteristik TX ESP32 (tanpa '\r'/'\n'), mis. "ALT|OVERHEAT".
     */
    fun parseAlertLine(line: String): MidAlertType? {
        val trimmed = line.trim()
        if (!trimmed.startsWith("ALT|")) return null
        val codePart = trimmed.substring(4)
        if (codePart.isEmpty() || codePart.contains('|')) return null
        return MidAlertType.fromToken(codePart)
    }

    /**
     * Mem-parse frame telemetri berkala ESP32 -> HP:
     * TLM|engC|status|maxC|cabC|rh|dp|oilKm
     */
    fun parseTelemetryLine(line: String): LiveTelemetrySnapshot? {
        val trimmed = line.trim()
        if (!trimmed.startsWith("TLM|")) return null
        val parts = trimmed.substring(4).split('|')
        if (parts.size != 7) return null

        fun parseOptionalFloat(token: String): Float? {
            val t = token.trim()
            if (t.isEmpty() || t == "--" || t.equals("ERR", ignoreCase = true)) return null
            return t.toFloatOrNull()?.takeIf { it.isFinite() }
        }

        val engTemp = parseOptionalFloat(parts[0])
        val status = MidEngineStatus.fromToken(parts[1])
        if (status == MidEngineStatus.UNKNOWN) return null

        return LiveTelemetrySnapshot(
            engineTempC = if (status == MidEngineStatus.ERR) null else engTemp,
            status = status,
            maxEngineTempC = parseOptionalFloat(parts[2]),
            cabinTempC = parseOptionalFloat(parts[3]),
            cabinHumidityRh = parseOptionalFloat(parts[4]),
            cabinDewPointC = parseOptionalFloat(parts[5]),
            oilDistanceKm = parseOptionalFloat(parts[6])
        )
    }

    /**
     * Format frame TIME|HH:MM:SS\n (disiapkan untuk sinkronisasi jam Tahap 8).
     */
    fun formatTimeFrame(hour: Int, minute: Int, second: Int): String {
        require(hour in 0..23 && minute in 0..59 && second in 0..59) {
            "Waktu tidak valid: $hour:$minute:$second"
        }
        return String.format(Locale.US, "TIME|%02d:%02d:%02d\n", hour, minute, second)
    }

    /**
     * Format frame SPD|kmh|delta_meter\n (disiapkan untuk kecepatan & jarak GPS Tahap 8).
     */
    fun formatSpeedFrame(speedKmh: Float, deltaMeters: Float): String {
        val safeKmh = speedKmh.coerceIn(0f, 400f)
        val safeDelta = deltaMeters.coerceIn(0f, 50_000f)
        return String.format(Locale.US, "SPD|%.1f|%.1f\n", safeKmh, safeDelta)
    }

    /**
     * Format frame MUS|judul|artis\n dengan sanitasi '|' / karakter kontrol
     * dan pemotongan byte UTF-8 aman sesuai batas protokol (48 / 36 byte).
     */
    fun formatMusicFrame(rawTitle: String?, rawArtist: String?): String {
        val cleanTitle = truncateUtf8Safe(sanitizeTextField(rawTitle.orEmpty()), MAX_TITLE_BYTES)
        val cleanArtist = truncateUtf8Safe(sanitizeTextField(rawArtist.orEmpty()), MAX_ARTIST_BYTES)
        return "MUS|$cleanTitle|$cleanArtist\n"
    }

    /**
     * Format frame NAV|arah|jarak|jalan|eta\n (atau NAV|OFF\n saat navigasi berhenti).
     */
    fun formatNavFrame(
        direction: MidNavDirection,
        rawDistance: String? = null,
        rawStreet: String? = null,
        rawEta: String? = null
    ): String {
        if (direction == MidNavDirection.OFF) {
            return "NAV|OFF\n"
        }
        val cleanDist = truncateUtf8Safe(sanitizeTextField(rawDistance.orEmpty()), MAX_NAV_DIST_BYTES)
        val cleanStreet = truncateUtf8Safe(sanitizeTextField(rawStreet.orEmpty()), MAX_NAV_STREET_BYTES)
        val cleanEta = truncateUtf8Safe(sanitizeTextField(rawEta.orEmpty()), MAX_NAV_ETA_BYTES)
        return "NAV|${direction.token}|$cleanDist|$cleanStreet|$cleanEta\n"
    }

    fun sanitizeTextField(input: String): String {
        val sb = StringBuilder(input.length)
        for (ch in input) {
            if (ch == '|' || ch == '\r' || ch == '\n' || ch.code < 0x20) {
                sb.append(' ')
            } else {
                sb.append(ch)
            }
        }
        return sb.toString().trim().replace(Regex("\\s+"), " ")
    }

    fun truncateUtf8Safe(text: String, maxBytes: Int): String {
        val bytes = text.toByteArray(StandardCharsets.UTF_8)
        if (bytes.size <= maxBytes) return text

        var end = maxBytes
        // Jika byte berikutnya adalah UTF-8 continuation byte (10xxxxxx), mundur ke batas codepoint utuh
        if ((bytes[maxBytes].toInt() and 0xC0) == 0x80) {
            while (end > 0 && (bytes[end - 1].toInt() and 0xC0) == 0x80) {
                end--
            }
            if (end > 0 && (bytes[end - 1].toInt() and 0x80) != 0) {
                end--
            }
        }
        return String(bytes, 0, end, StandardCharsets.UTF_8)
    }
}

/**
 * Reassembler paket BLE bertahap hingga bertemu '\n' (0x0A), tahan fragmentasi MTU kecil & overflow > 128 byte.
 */
class BleLineReassembler(private val maxLineBytes: Int = MidProtocol.MAX_LINE_BYTES) {
    private val buffer = ByteArray(maxLineBytes)
    private var len = 0
    private var overflowing = false

    fun reset() {
        len = 0
        overflowing = false
    }

    fun feedChunk(bytes: ByteArray): List<String> {
        val completed = mutableListOf<String>()
        for (b in bytes) {
            val v = b.toInt() and 0xFF
            if (v == 0x0D) {
                // Abaikan '\r'
                continue
            }
            if (v == 0x0A) {
                if (overflowing) {
                    overflowing = false
                    len = 0
                    continue
                }
                if (len > 0) {
                    completed.add(String(buffer, 0, len, StandardCharsets.UTF_8))
                    len = 0
                }
                continue
            }
            if (overflowing) {
                continue
            }
            if (len >= maxLineBytes) {
                overflowing = true
                len = 0
                continue
            }
            buffer[len++] = b
        }
        return completed
    }
}

/**
 * Kebijakan anti-spam TTS per jenis alert, tanpa menahan eskalasi (mis. ENG_HOT -> OVERHEAT).
 */
class AlertSpeechPolicy {
    private val lastSpokenMs = HashMap<MidAlertType, Long>()

    @Synchronized
    fun reset() {
        lastSpokenMs.clear()
    }

    @Synchronized
    fun shouldSpeak(alert: MidAlertType, nowMs: Long): Boolean {
        val prev = lastSpokenMs[alert]
        if (prev != null && (nowMs - prev) < alert.cooldownMs) {
            return false
        }
        lastSpokenMs[alert] = nowMs
        return true
    }

    fun shouldFlushQueue(alert: MidAlertType): Boolean {
        return alert == MidAlertType.OVERHEAT
    }
}
