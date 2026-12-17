package id.avanzamid.companion.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.util.AttributeSet
import android.view.View
import kotlin.math.min

/**
 * Menggambar emblem Toyota secara geometris menggunakan operasi boolean Path (UNION + DIFFERENCE)
 * dengan ketebalan cincin variabel (lebih tebal pada kutub horizontal, meruncing halus di vertikal)
 * sehingga tampak solid dan proporsional layaknya emblem pabrikan asli — bukan garis kawat tipis.
 */
object ToyotaEmblemPath {

    fun build(cx: Float, cy: Float, halfWidth: Float, outPath: Path) {
        outPath.reset()
        if (halfWidth <= 2f) return

        val u = halfWidth / 100f
        val rect = RectF()

        fun ovalPath(centerX: Float, centerY: Float, rx: Float, ry: Float): Path {
            rect.set(centerX - rx, centerY - ry, centerX + rx, centerY + ry)
            return Path().apply { addOval(rect, Path.Direction.CW) }
        }

        // 1. Cincin Oval Luar (tebal kutub kiri-kanan 16.5u, atas-bawah 10.5u)
        val outerClip = ovalPath(cx, cy, 100f * u, 63.5f * u)
        val outerHole = ovalPath(cx, cy, 83.5f * u, 53.0f * u)
        val outerRing = Path().apply {
            op(outerClip, outerHole, Path.Op.DIFFERENCE)
        }

        // 2. Cincin Vertikal Tengah (menyatu mulus ke bibir atas & bawah cincin luar)
        val vertOuter = ovalPath(cx, cy, 30.5f * u, 59.5f * u)
        val vertHole = ovalPath(cx, cy, 16.2f * u, 47.0f * u)
        val vertRing = Path().apply {
            op(vertOuter, vertHole, Path.Op.DIFFERENCE)
        }

        // 3. Cincin Horizontal Atas pembentuk 'T' (menyatu ke lengkung atas cincin luar)
        val topCy = cy - (24.5f * u)
        val topOuter = ovalPath(cx, topCy, 71.5f * u, 28.0f * u)
        val topHole = ovalPath(cx, cy - (23.0f * u), 54.0f * u, 17.5f * u)
        val topRing = Path().apply {
            op(topOuter, topHole, Path.Op.DIFFERENCE)
        }

        // Gabungkan ketiga cincin menjadi satu bidang solid utuh & pangkas rapi di batas luar
        outPath.op(outerRing, vertRing, Path.Op.UNION)
        outPath.op(topRing, Path.Op.UNION)
        outPath.op(outerClip, Path.Op.INTERSECT)
    }
}

/**
 * Widget kecil untuk menampilkan emblem Toyota solid di header toolbar aplikasi.
 */
class ToyotaMarkView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : View(context, attrs) {

    private val path = Path()
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#F4F4F5")
        style = Paint.Style.FILL
    }

    private var lastW = 0
    private var lastH = 0

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width
        val h = height
        if (w <= 0 || h <= 0) return

        if (w != lastW || h != lastH) {
            lastW = w
            lastH = h
            val maxRx = min(w * 0.48f, (h * 0.48f) / 0.635f)
            ToyotaEmblemPath.build(w * 0.5f, h * 0.5f, maxRx, path)
        }
        canvas.drawPath(path, paint)
    }
}
