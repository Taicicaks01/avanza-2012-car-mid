package id.avanzamid.companion.telemetry

import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.math.max
import kotlin.math.sin

/** Satu titik sampel kurva suhu mesin pada rekaman Black Box. */
data class BlackBoxPoint(
    val elapsedSec: Int,
    val engineTempC: Float,
    val cabinTempC: Float?,
    val speedKmh: Float
)

/** Satu rekaman perjalanan utuh (sesi aktif maupun riwayat tersimpan). */
data class BlackBoxTripRecord(
    val id: Long,
    val startLabel: String,
    val durationSec: Int,
    val distanceKm: Float,
    val avgEngineC: Float,
    val minEngineC: Float,
    val maxEngineC: Float,
    val maxSpeedKmh: Float,
    val hotEvents: Int,
    val points: List<BlackBoxPoint>
)

/**
 * Mesin perekam sesi perjalanan murni (tanpa ketergantungan Android Context)
 * agar dapat diuji unit secara deterministik di JVM.
 * - Menyimpan sampel tiap [sampleIntervalMs] (default 4 detik)
 * - Bila jumlah titik melampaui [maxPoints], otomatis memadatkan pasangan titik (peak-preserving decimation)
 *   sehingga puncak suhu tertinggi tidak pernah hilang walaupun perjalanan berjam-jam.
 */
class BlackBoxSessionEngine(
    private val sampleIntervalMs: Long = 4_000L,
    private val maxPoints: Int = 720
) {
    private var sessionId: Long = 0L
    private var startLabel: String = ""
    private var startElapsedMs: Long = -1L
    private var lastSampleElapsedMs: Long = -1L
    private var effectiveIntervalMs: Long = sampleIntervalMs

    private var startTripMeters: Float? = null
    private var latestTripMeters: Float = 0f

    private var sumEngineC: Double = 0.0
    private var countEngine: Int = 0
    private var minEngineC: Float = Float.POSITIVE_INFINITY
    private var maxEngineC: Float = Float.NEGATIVE_INFINITY
    private var maxSpeedKmh: Float = 0f
    private var hotEvents: Int = 0

    private val points = ArrayList<BlackBoxPoint>(128)

    val isActive: Boolean
        get() = startElapsedMs >= 0L

    fun reset() {
        sessionId = 0L
        startLabel = ""
        startElapsedMs = -1L
        lastSampleElapsedMs = -1L
        effectiveIntervalMs = sampleIntervalMs
        startTripMeters = null
        latestTripMeters = 0f
        sumEngineC = 0.0
        countEngine = 0
        minEngineC = Float.POSITIVE_INFINITY
        maxEngineC = Float.NEGATIVE_INFINITY
        maxSpeedKmh = 0f
        hotEvents = 0
        points.clear()
    }

    fun onTelemetrySample(
        nowEpochMs: Long,
        nowElapsedMs: Long,
        labelFormatter: (Long) -> String,
        engineTempC: Float?,
        cabinTempC: Float?,
        speedKmh: Float,
        cumulativeTripMeters: Float
    ): BlackBoxTripRecord? {
        if (engineTempC == null || !engineTempC.isFinite()) {
            return snapshot(nowElapsedMs)
        }

        if (!isActive) {
            sessionId = nowEpochMs
            startLabel = labelFormatter(nowEpochMs)
            startElapsedMs = nowElapsedMs
            lastSampleElapsedMs = -effectiveIntervalMs
            startTripMeters = cumulativeTripMeters
        }

        latestTripMeters = cumulativeTripMeters
        if (startTripMeters == null || cumulativeTripMeters < (startTripMeters ?: 0f)) {
            startTripMeters = cumulativeTripMeters
        }

        // Statistik akurat dihitung dari setiap paket valid
        sumEngineC += engineTempC.toDouble()
        countEngine++
        if (engineTempC < minEngineC) minEngineC = engineTempC
        if (engineTempC > maxEngineC) maxEngineC = engineTempC
        if (speedKmh > maxSpeedKmh) maxSpeedKmh = speedKmh
        if (engineTempC >= 98.0f) hotEvents++

        val sinceLast = nowElapsedMs - lastSampleElapsedMs
        val isNewPeak = points.isNotEmpty() && engineTempC > (points.maxOf { it.engineTempC } + 0.4f)
        if (sinceLast >= effectiveIntervalMs || isNewPeak) {
            if (points.size >= maxPoints) {
                decimatePreservePeaks()
                effectiveIntervalMs *= 2L
            }
            val elapsedSec = ((nowElapsedMs - startElapsedMs) / 1000L).toInt().coerceAtLeast(0)
            points.add(
                BlackBoxPoint(
                    elapsedSec = elapsedSec,
                    engineTempC = engineTempC,
                    cabinTempC = cabinTempC,
                    speedKmh = speedKmh.coerceAtLeast(0f)
                )
            )
            lastSampleElapsedMs = nowElapsedMs
        }

        return snapshot(nowElapsedMs)
    }

    fun snapshot(nowElapsedMs: Long): BlackBoxTripRecord? {
        if (!isActive || countEngine == 0 || points.isEmpty()) return null
        val durSec = max(
            points.last().elapsedSec,
            ((nowElapsedMs - startElapsedMs) / 1000L).toInt().coerceAtLeast(0)
        )
        val deltaM = (latestTripMeters - (startTripMeters ?: latestTripMeters)).coerceAtLeast(0f)
        return BlackBoxTripRecord(
            id = sessionId,
            startLabel = startLabel,
            durationSec = durSec,
            distanceKm = deltaM / 1000f,
            avgEngineC = (sumEngineC / countEngine).toFloat(),
            minEngineC = minEngineC,
            maxEngineC = maxEngineC,
            maxSpeedKmh = maxSpeedKmh,
            hotEvents = hotEvents,
            points = points.toList()
        )
    }

    /** Akhiri sesi & kembalikan rekaman bila cukup bermakna (>= 2 titik sampel). */
    fun finalizeTrip(nowElapsedMs: Long): BlackBoxTripRecord? {
        val snap = snapshot(nowElapsedMs)
        reset()
        return if (snap != null && snap.points.size >= 2) snap else null
    }

    private fun decimatePreservePeaks() {
        val compacted = ArrayList<BlackBoxPoint>((points.size / 2) + 2)
        var i = 0
        while (i < points.size) {
            if (i + 1 < points.size) {
                val a = points[i]
                val b = points[i + 1]
                // Pertahankan titik dengan suhu mesin lebih tinggi agar puncak panas tidak hilang
                compacted.add(if (b.engineTempC >= a.engineTempC) b else a)
                i += 2
            } else {
                compacted.add(points[i])
                i++
            }
        }
        points.clear()
        points.addAll(compacted)
    }
}

/**
 * Codec teks baris tunggal murni Kotlin untuk menyimpan riwayat Black Box ke disk tanpa library eksternal.
 * Format: V1|<id>|<label>|<durSec>|<distKm>|<avgC>|<minC>|<maxC>|<maxSpd>|<hot>|<sec,eng,cab,spd;...>
 */
object BlackBoxCodec {

    fun encodeTrip(trip: BlackBoxTripRecord): String {
        val safeLabel = trip.startLabel.replace('|', ' ').replace('\n', ' ').replace('\r', ' ')
        val pts = trip.points.joinToString(";") { p ->
            val cab = p.cabinTempC?.let { String.format(Locale.US, "%.1f", it) } ?: ""
            String.format(Locale.US, "%d,%.1f,%s,%.0f", p.elapsedSec, p.engineTempC, cab, p.speedKmh)
        }
        return String.format(
            Locale.US,
            "V1|%d|%s|%d|%.2f|%.1f|%.1f|%.1f|%.1f|%d|%s",
            trip.id,
            safeLabel,
            trip.durationSec,
            trip.distanceKm,
            trip.avgEngineC,
            trip.minEngineC,
            trip.maxEngineC,
            trip.maxSpeedKmh,
            trip.hotEvents,
            pts
        )
    }

    fun decodeTrip(line: String): BlackBoxTripRecord? {
        val trimmed = line.trim()
        if (!trimmed.startsWith("V1|")) return null
        val parts = trimmed.split('|')
        if (parts.size != 11) return null

        val id = parts[1].toLongOrNull() ?: return null
        val label = parts[2]
        val durSec = parts[3].toIntOrNull() ?: return null
        val distKm = parts[4].toFloatOrNull() ?: return null
        val avgC = parts[5].toFloatOrNull() ?: return null
        val minC = parts[6].toFloatOrNull() ?: return null
        val maxC = parts[7].toFloatOrNull() ?: return null
        val maxSpd = parts[8].toFloatOrNull() ?: return null
        val hot = parts[9].toIntOrNull() ?: return null

        val pts = ArrayList<BlackBoxPoint>()
        if (parts[10].isNotBlank()) {
            for (token in parts[10].split(';')) {
                val f = token.split(',')
                if (f.size != 4) continue
                val sec = f[0].toIntOrNull() ?: continue
                val eng = f[1].toFloatOrNull() ?: continue
                val cab = f[2].takeIf { it.isNotEmpty() }?.toFloatOrNull()
                val spd = f[3].toFloatOrNull() ?: 0f
                pts.add(BlackBoxPoint(sec, eng, cab, spd))
            }
        }
        if (pts.isEmpty()) return null

        return BlackBoxTripRecord(
            id = id,
            startLabel = label,
            durationSec = durSec,
            distanceKm = distKm,
            avgEngineC = avgC,
            minEngineC = minC,
            maxEngineC = maxC,
            maxSpeedKmh = maxSpd,
            hotEvents = hot,
            points = pts
        )
    }

    fun loadFromFile(file: File, maxTrips: Int = 15): List<BlackBoxTripRecord> {
        if (!file.exists()) return emptyList()
        return try {
            file.readLines()
                .mapNotNull { decodeTrip(it) }
                .sortedByDescending { it.id }
                .take(maxTrips)
        } catch (_: Exception) {
            emptyList()
        }
    }

    fun saveTripToFile(file: File, trip: BlackBoxTripRecord, maxTrips: Int = 15): List<BlackBoxTripRecord> {
        val existing = loadFromFile(file, maxTrips + 5)
            .filterNot { it.id == trip.id }
        val updated = (listOf(trip) + existing)
            .sortedByDescending { it.id }
            .take(maxTrips)
        try {
            file.parentFile?.mkdirs()
            file.writeText(updated.joinToString("\n") { encodeTrip(it) } + "\n")
        } catch (_: Exception) {
        }
        return updated
    }

    fun formatStartLabel(epochMs: Long): String {
        val fmt = SimpleDateFormat("dd MMM HH:mm", Locale.forLanguageTag("id-ID"))
        return fmt.format(Date(epochMs))
    }

    /** Menghasilkan contoh kurva perjalanan realistis 20 menit untuk pratinjau grafik di HP. */
    fun generateDemoTrip(nowEpochMs: Long = System.currentTimeMillis()): BlackBoxTripRecord {
        val pts = ArrayList<BlackBoxPoint>(61)
        var sum = 0.0
        var minT = 999f
        var maxT = -999f
        var maxSpd = 0f
        for (i in 0..60) {
            val sec = i * 20 // 0 .. 1200 dtk (20 menit)
            val progress = i / 60f
            val engineC = when {
                // Fase pemanasan mesin dingin (32°C -> 83°C dalam 5 menit pertama)
                progress < 0.25f -> 32f + (51f * (progress / 0.25f))
                // Fase jalan menanjak / macet siang (naik ke puncak 94.6°C lalu kipas radiator bekerja)
                progress in 0.50f..0.72f -> {
                    val hill = sin(((progress - 0.50f) / 0.22f) * Math.PI).toFloat()
                    84.5f + (10.1f * hill)
                }
                // Fase jelajah stabil thermostat Avanza (~84-86°C)
                else -> 84.4f + (1.4f * sin(i * 0.45).toFloat())
            }
            val cabinC = 31.5f - (5.5f * progress.coerceAtMost(0.6f) / 0.6f)
            val speed = if (i == 0 || i == 60) 0f else (38f + 26f * sin(i * 0.3).toFloat()).coerceAtLeast(0f)

            pts.add(BlackBoxPoint(sec, engineC, cabinC, speed))
            sum += engineC
            if (engineC < minT) minT = engineC
            if (engineC > maxT) maxT = engineC
            if (speed > maxSpd) maxSpd = speed
        }
        return BlackBoxTripRecord(
            id = nowEpochMs,
            startLabel = "Simulasi Rute",
            durationSec = 1200,
            distanceKm = 14.2f,
            avgEngineC = (sum / pts.size).toFloat(),
            minEngineC = minT,
            maxEngineC = maxT,
            maxSpeedKmh = maxSpd,
            hotEvents = 0,
            points = pts
        )
    }
}
