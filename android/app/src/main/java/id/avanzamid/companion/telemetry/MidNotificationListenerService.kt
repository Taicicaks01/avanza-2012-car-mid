package id.avanzamid.companion.telemetry

import android.app.Notification
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.drawable.Icon
import android.os.Handler
import android.os.Looper
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import id.avanzamid.companion.protocol.MidNavDirection
import kotlin.math.abs

/**
 * Layanan pendengar notifikasi untuk dua fungsi pendamping Car MID:
 * 1. Mengizinkan MediaSessionManager membaca judul & artis lagu aktif (MUS|)
 * 2. Mengekstrak arah belokan, jarak, nama jalan, & ETA dari notifikasi navigasi Google Maps / Waze (NAV|)
 */
class MidNotificationListenerService : NotificationListenerService() {

    override fun onListenerConnected() {
        super.onListenerConnected()
        MediaAccessSignal.notifyChanged()
        scanActiveNavigationNotifications()
    }

    override fun onListenerDisconnected() {
        NavigationSignal.publish(null)
        MediaAccessSignal.notifyChanged()
        super.onListenerDisconnected()
    }

    override fun onNotificationPosted(sbn: StatusBarNotification?) {
        if (sbn == null || !NavigationNotificationParser.isSupportedPackage(sbn.packageName)) {
            return
        }
        val parsed = extractFromSbn(sbn)
        if (parsed != null) {
            NavigationSignal.publish(parsed)
        } else {
            scanActiveNavigationNotifications()
        }
    }

    override fun onNotificationRemoved(sbn: StatusBarNotification?) {
        if (sbn == null || !NavigationNotificationParser.isSupportedPackage(sbn.packageName)) {
            return
        }
        scanActiveNavigationNotifications()
    }

    private fun scanActiveNavigationNotifications() {
        val list = try {
            activeNotifications
        } catch (_: Exception) {
            null
        }
        if (list.isNullOrEmpty()) {
            NavigationSignal.publish(null)
            return
        }
        for (sbn in list) {
            if (!NavigationNotificationParser.isSupportedPackage(sbn.packageName)) continue
            val parsed = extractFromSbn(sbn)
            if (parsed != null) {
                NavigationSignal.publish(parsed)
                return
            }
        }
        NavigationSignal.publish(null)
    }

    private fun extractFromSbn(sbn: StatusBarNotification): NavRouteSnapshot? {
        val notif = sbn.notification ?: return null
        val extras = notif.extras
        val title = extras?.getCharSequence(Notification.EXTRA_TITLE)?.toString()
        val text = extras?.getCharSequence(Notification.EXTRA_TEXT)?.toString()
        val bigText = extras?.getCharSequence(Notification.EXTRA_BIG_TEXT)?.toString()
        val subText = extras?.getCharSequence(Notification.EXTRA_SUB_TEXT)?.toString()
        val ticker = notif.tickerText?.toString()
        val ongoing = sbn.isOngoing || ((notif.flags and Notification.FLAG_ONGOING_EVENT) != 0)

        val iconHint = inferDirectionFromLargeIcon(notif.getLargeIcon())

        return NavigationNotificationParser.parse(
            packageName = sbn.packageName,
            isOngoing = ongoing,
            category = notif.category,
            title = title,
            text = text,
            bigText = bigText,
            subText = subText,
            tickerText = ticker,
            iconHint = iconHint
        )
    }

    /**
     * Fallback ringan bila Google Maps hanya menaruh angka jarak + nama jalan tanpa kata "Belok kiri/kanan"
     * di teks singkat: hitung kecondongan horizontal piksel kepala panah pada bagian atas ikon manuver.
     */
    private fun inferDirectionFromLargeIcon(icon: Icon?): MidNavDirection? {
        if (icon == null) return null
        return try {
            val drawable = icon.loadDrawable(this) ?: return null
            val size = 32
            val bmp = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(bmp)
            drawable.setBounds(0, 0, size, size)
            drawable.draw(canvas)

            // Warna latar acuan diambil dari 4 sudut ikon
            val bgColors = intArrayOf(
                bmp.getPixel(1, 1),
                bmp.getPixel(size - 2, 1),
                bmp.getPixel(1, size - 2),
                bmp.getPixel(size - 2, size - 2)
            )

            var sumUpperX = 0f
            var upperCount = 0
            for (y in 3..17) {
                for (x in 3..(size - 4)) {
                    val px = bmp.getPixel(x, y)
                    if (isForegroundArrowPixel(px, bgColors)) {
                        sumUpperX += x.toFloat()
                        upperCount++
                    }
                }
            }
            bmp.recycle()

            if (upperCount < 14) return null
            val meanX = sumUpperX / upperCount
            val center = (size - 1) * 0.5f
            val skew = meanX - center
            when {
                skew <= -2.1f -> MidNavDirection.LEFT
                skew >= 2.1f -> MidNavDirection.RIGHT
                else -> null
            }
        } catch (_: Exception) {
            null
        }
    }

    private fun isForegroundArrowPixel(px: Int, bgSamples: IntArray): Boolean {
        val a = Color.alpha(px)
        if (a < 110) return false
        val r = Color.red(px)
        val g = Color.green(px)
        val b = Color.blue(px)
        // Ikon manuver Maps/Waze umumnya putih terang di atas latar transparan atau warna solid gelap/hijau/biru
        for (bg in bgSamples) {
            if (Color.alpha(bg) >= 180) {
                val dist = abs(r - Color.red(bg)) + abs(g - Color.green(bg)) + abs(b - Color.blue(bg))
                if (dist < 90) return false
            }
        }
        return (r + g + b) >= 480
    }
}

/** Sinyal dalam-proses: memberi tahu monitor media bahwa akses notifikasi berubah. */
object MediaAccessSignal {
    private val main = Handler(Looper.getMainLooper())

    @Volatile
    var listener: (() -> Unit)? = null

    fun notifyChanged() {
        main.post { listener?.invoke() }
    }
}

/** Sinyal dalam-proses: meneruskan langkah navigasi aktif dari NotificationListener ke TelemetryCoordinator. */
object NavigationSignal {
    private val main = Handler(Looper.getMainLooper())

    @Volatile
    var latest: NavRouteSnapshot? = null
        private set

    @Volatile
    var listener: ((NavRouteSnapshot?) -> Unit)? = null

    fun publish(snapshot: NavRouteSnapshot?) {
        latest = snapshot
        main.post { listener?.invoke(snapshot) }
    }
}
