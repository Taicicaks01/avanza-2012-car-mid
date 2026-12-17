package id.avanzamid.companion.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.DashPathEffect
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.util.AttributeSet
import android.view.MotionEvent
import android.view.View
import id.avanzamid.companion.telemetry.BlackBoxPoint
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min

/**
 * Grafik kurva suhu mesin minimalis bergaya instrumen otomotif modern:
 * - Garis referensi tipis di 75°C (suhu kerja normal) dan 98°C (ambang WARNING)
 * - Warna kurva adaptif (Emerald/Putih saat normal, Amber >= 98°C, Merah >= 105°C)
 * - Mendukung sentuh-geser (scrubbing) horizontal untuk memeriksa suhu & kecepatan di menit tertentu.
 */
class EngineTempChartView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : View(context, attrs) {

    var onScrubPointChanged: ((BlackBoxPoint?) -> Unit)? = null

    private var points: List<BlackBoxPoint> = emptyList()
    private var scrubIndex: Int = -1

    private val dp = resources.displayMetrics.density
    private val boxRect = RectF()
    private val linePath = Path()
    private val fillPath = Path()

    private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#16161A")
        style = Paint.Style.FILL
    }

    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#232329")
        style = Paint.Style.STROKE
        strokeWidth = 1f * dp
    }

    private val gridPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#26262E")
        style = Paint.Style.STROKE
        strokeWidth = 1f * dp
        pathEffect = DashPathEffect(floatArrayOf(4f * dp, 4f * dp), 0f)
    }

    private val warnGridPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#4C1D24")
        style = Paint.Style.STROKE
        strokeWidth = 1f * dp
        pathEffect = DashPathEffect(floatArrayOf(4f * dp, 4f * dp), 0f)
    }

    private val axisTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#52525B")
        textSize = 10f * dp
        typeface = Typeface.create("sans-serif", Typeface.NORMAL)
    }

    private val emptyTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#52525B")
        textSize = 12f * dp
        textAlign = Paint.Align.CENTER
    }

    private val curvePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 2.1f * dp
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }

    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
    }

    private val cursorPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#71717A")
        style = Paint.Style.STROKE
        strokeWidth = 1f * dp
    }

    private val dotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
    }

    private val dotHaloPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#16161A")
        style = Paint.Style.STROKE
        strokeWidth = 2.5f * dp
    }

    private var cachedHeight = 0
    private var cachedAccent = 0

    fun setPoints(newPoints: List<BlackBoxPoint>) {
        points = newPoints
        if (scrubIndex >= newPoints.size) {
            scrubIndex = -1
            onScrubPointChanged?.invoke(null)
        }
        invalidate()
    }

    fun clearScrub() {
        if (scrubIndex != -1) {
            scrubIndex = -1
            onScrubPointChanged?.invoke(null)
            invalidate()
        }
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (points.isEmpty()) return false
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_MOVE -> {
                parent?.requestDisallowInterceptTouchEvent(true)
                updateScrubFromX(event.x)
                return true
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                parent?.requestDisallowInterceptTouchEvent(false)
                clearScrub()
                return true
            }
        }
        return super.onTouchEvent(event)
    }

    private fun updateScrubFromX(touchX: Float) {
        val left = plotLeft()
        val right = plotRight()
        if (right <= left || points.isEmpty()) return

        val idx = if (points.size == 1) {
            0
        } else {
            val minSec = points.first().elapsedSec
            val spanSec = max(1, points.last().elapsedSec - minSec)
            val frac = ((touchX - left) / (right - left)).coerceIn(0f, 1f)
            val targetSec = minSec + (frac * spanSec)
            var bestIdx = 0
            var bestDist = Float.MAX_VALUE
            for (i in points.indices) {
                val d = abs(points[i].elapsedSec - targetSec)
                if (d < bestDist) {
                    bestDist = d
                    bestIdx = i
                }
            }
            bestIdx
        }

        if (idx != scrubIndex) {
            scrubIndex = idx
            onScrubPointChanged?.invoke(points[idx])
            invalidate()
        }
    }

    private fun plotLeft(): Float = 14f * dp
    private fun plotRight(): Float = width - (34f * dp)
    private fun plotTop(): Float = 14f * dp
    private fun plotBottom(): Float = height - (14f * dp)

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 0f || h <= 0f) return

        val inset = 0.5f * dp
        boxRect.set(inset, inset, w - inset, h - inset)
        val radius = 12f * dp
        canvas.drawRoundRect(boxRect, radius, radius, bgPaint)
        canvas.drawRoundRect(boxRect, radius, radius, borderPaint)

        if (points.isEmpty()) {
            canvas.drawText(
                "Grafik suhu mesin akan terekam saat terhubung",
                w * 0.5f,
                (h * 0.5f) + (4f * dp),
                emptyTextPaint
            )
            return
        }

        val left = plotLeft()
        val right = plotRight()
        val top = plotTop()
        val bottom = plotBottom()
        if (right <= left || bottom <= top) return

        var dataMin = 1000f
        var dataMax = -1000f
        for (p in points) {
            if (p.engineTempC < dataMin) dataMin = p.engineTempC
            if (p.engineTempC > dataMax) dataMax = p.engineTempC
        }

        val yMin = min(40f, dataMin - 5f)
        val yMax = max(110f, dataMax + 5f)
        val ySpan = max(10f, yMax - yMin)

        fun tempToY(tempC: Float): Float {
            val norm = ((tempC - yMin) / ySpan).coerceIn(0f, 1f)
            return bottom - (norm * (bottom - top))
        }

        // Garis bantu 75°C (normal) & 98°C (warning)
        val y75 = tempToY(75f)
        val y98 = tempToY(98f)
        canvas.drawLine(left, y75, right, y75, gridPaint)
        canvas.drawLine(left, y98, right, y98, warnGridPaint)

        axisTextPaint.color = Color.parseColor("#52525B")
        canvas.drawText("75°", right + (5f * dp), y75 + (3.5f * dp), axisTextPaint)
        axisTextPaint.color = Color.parseColor("#991B1B")
        canvas.drawText("98°", right + (5f * dp), y98 + (3.5f * dp), axisTextPaint)

        val accentColor = when {
            dataMax >= 105f -> Color.parseColor("#EF4444")
            dataMax >= 98f -> Color.parseColor("#F59E0B")
            else -> Color.parseColor("#10B981")
        }
        curvePaint.color = accentColor
        dotPaint.color = accentColor

        if (height != cachedHeight || accentColor != cachedAccent) {
            cachedHeight = height
            cachedAccent = accentColor
            val topAlpha = Color.argb(46, Color.red(accentColor), Color.green(accentColor), Color.blue(accentColor))
            val botAlpha = Color.argb(0, Color.red(accentColor), Color.green(accentColor), Color.blue(accentColor))
            fillPaint.shader = LinearGradient(0f, top, 0f, bottom, topAlpha, botAlpha, Shader.TileMode.CLAMP)
        }

        val minSec = points.first().elapsedSec
        val spanSec = max(1, points.last().elapsedSec - minSec)

        fun indexToX(idx: Int): Float {
            if (points.size == 1) return (left + right) * 0.5f
            val frac = ((points[idx].elapsedSec - minSec).toFloat() / spanSec.toFloat()).coerceIn(0f, 1f)
            return left + (frac * (right - left))
        }

        linePath.reset()
        fillPath.reset()

        val firstX = indexToX(0)
        val firstY = tempToY(points[0].engineTempC)
        linePath.moveTo(firstX, firstY)
        fillPath.moveTo(firstX, bottom)
        fillPath.lineTo(firstX, firstY)

        var lastX = firstX
        var lastY = firstY
        for (i in 1 until points.size) {
            val px = indexToX(i)
            val py = tempToY(points[i].engineTempC)
            linePath.lineTo(px, py)
            fillPath.lineTo(px, py)
            lastX = px
            lastY = py
        }

        if (points.size >= 2) {
            fillPath.lineTo(lastX, bottom)
            fillPath.close()
            canvas.drawPath(fillPath, fillPaint)
            canvas.drawPath(linePath, curvePaint)
        }

        val activeIdx = if (scrubIndex in points.indices) scrubIndex else points.lastIndex
        val dotX = indexToX(activeIdx)
        val dotY = tempToY(points[activeIdx].engineTempC)

        if (scrubIndex in points.indices) {
            canvas.drawLine(dotX, top, dotX, bottom, cursorPaint)
        }

        canvas.drawCircle(dotX, dotY, 4.2f * dp, dotPaint)
        canvas.drawCircle(dotX, dotY, 4.2f * dp, dotHaloPaint)
    }
}
