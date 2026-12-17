package id.avanzamid.companion.telemetry

import kotlin.math.asin
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Logika murni (tanpa API Android) untuk Tahap 8 agar bisa diuji unit di JVM:
 * - Penyaringan titik GPS (akurasi buruk, jitter saat diam, lompatan tidak masuk akal)
 * - Akumulasi delta jarak yang belum terkirim (saat BLE terputus sesaat)
 * - Deduplikasi info lagu
 */

/** Satu titik lokasi mentah dari LocationManager. */
data class GpsFix(
    val latitude: Double,
    val longitude: Double,
    val accuracyM: Float?,     // null = tidak ada data akurasi
    val speedMps: Float?,      // null = tidak ada kecepatan Doppler
    val timeMs: Long
)

/** Hasil penyaringan: kecepatan untuk ditampilkan & jarak yang boleh ditambahkan ke trip/odometer. */
data class SpeedSample(
    val speedKmh: Float,
    val deltaMeters: Float
)

class GpsSpeedFilter(
    private val maxAccuracyM: Float = 25f,
    private val stationarySpeedMps: Float = 1.0f,      // < 3.6 km/h dianggap diam
    private val maxPlausibleSpeedMps: Float = 70f      // > 252 km/h = lompatan GPS
) {
    private var anchor: GpsFix? = null

    fun reset() {
        anchor = null
    }

    /**
     * Mengembalikan null bila titik ditolak (akurasi buruk / tidak masuk akal).
     * Titik ditolak tidak menggeser titik acuan, sehingga jarak tidak hilang maupun bertambah palsu.
     */
    fun accept(fix: GpsFix): SpeedSample? {
        val acc = fix.accuracyM ?: return null
        if (acc > maxAccuracyM) return null

        val prev = anchor
        if (prev == null) {
            anchor = fix
            val kmh = fix.speedMps?.takeIf { it >= stationarySpeedMps }?.times(3.6f) ?: 0f
            return SpeedSample(kmh, 0f)
        }

        val dtMs = fix.timeMs - prev.timeMs
        if (dtMs <= 0L) return null

        val dist = haversineMeters(prev.latitude, prev.longitude, fix.latitude, fix.longitude).toFloat()
        val derivedMps = dist / (dtMs / 1000f)
        val speedMps = fix.speedMps ?: derivedMps

        if (derivedMps > maxPlausibleSpeedMps || speedMps > maxPlausibleSpeedMps) {
            // Lompatan posisi (multipath/cold-start): mulai acuan baru tanpa menambah jarak
            anchor = fix
            return null
        }

        if (speedMps < stationarySpeedMps) {
            // Diam / merayap: jangan geser acuan agar jitter tidak menumpuk menjadi jarak palsu.
            // Tapi bila sudah jelas berpindah melebihi radius ketidakpastian, hitung jaraknya.
            val radius = max(acc, prev.accuracyM ?: acc) * 2f
            if (dist > radius) {
                anchor = fix
                return SpeedSample(0f, dist)
            }
            return SpeedSample(0f, 0f)
        }

        anchor = fix
        return SpeedSample(speedMps * 3.6f, dist)
    }

    companion object {
        private const val EARTH_RADIUS_M = 6_371_008.8

        fun haversineMeters(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double {
            val dLat = Math.toRadians(lat2 - lat1)
            val dLon = Math.toRadians(lon2 - lon1)
            val a = sin(dLat / 2) * sin(dLat / 2) +
                cos(Math.toRadians(lat1)) * cos(Math.toRadians(lat2)) *
                sin(dLon / 2) * sin(dLon / 2)
            return 2 * EARTH_RADIUS_M * asin(sqrt(a.coerceIn(0.0, 1.0)))
        }
    }
}

/**
 * Menampung delta jarak yang belum berhasil dikirim (mis. BLE putus sesaat),
 * lalu dikirim sekaligus saat tersambung lagi. Dibatasi agar tidak membengkak.
 */
class PendingDistance(private val capMeters: Float = 5_000f) {
    var pendingMeters: Float = 0f
        private set

    fun add(meters: Float) {
        if (meters <= 0f) return
        pendingMeters = (pendingMeters + meters).coerceAtMost(capMeters)
    }

    /** Ambil seluruh jarak tertunda untuk dikirim. Panggil [restore] bila pengiriman gagal. */
    fun take(): Float {
        val v = pendingMeters
        pendingMeters = 0f
        return v
    }

    fun restore(meters: Float) = add(meters)
}

/** Menghindari pengiriman MUS berulang bila metadata tidak berubah. */
class MusicDedupe {
    private var lastKey: String? = null

    fun shouldSend(title: String, artist: String): Boolean {
        val key = "$title\u0000$artist"
        if (key == lastKey) return false
        lastKey = key
        return true
    }

    /** Paksa kirim ulang pada koneksi baru. */
    fun invalidate() {
        lastKey = null
    }
}
