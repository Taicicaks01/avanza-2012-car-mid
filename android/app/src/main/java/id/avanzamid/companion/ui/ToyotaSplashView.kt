package id.avanzamid.companion.ui

import android.animation.Animator
import android.animation.AnimatorListenerAdapter
import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Typeface
import android.util.AttributeSet
import android.view.View
import android.view.animation.PathInterpolator
import kotlin.math.min

/**
 * Splash screen minimalis bergaya OEM (MyToyota / Lexus):
 * Latar hitam matte (#09090B), emblem solid Toyota dengan skala mikro & fade presisi,
 * tanpa efek neon atau bar loading berlebihan.
 */
class ToyotaSplashView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : View(context, attrs) {

    private val emphasizedInterpolator = PathInterpolator(0.2f, 0f, 0f, 1f)

    private val emblemPath = Path()
    private val emblemPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#F4F4F5")
        style = Paint.Style.FILL
    }

    private val wordmarkPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#F4F4F5")
        textAlign = Paint.Align.CENTER
        typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
    }

    private val accentLinePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#EB0A1E") // Toyota Official Red micro-accent
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
    }

    private var enterFraction = 0f
    private var animator: ValueAnimator? = null
    private var builtForWidth = 0
    private var builtForHeight = 0

    init {
        setBackgroundColor(Color.parseColor("#09090B"))
        isClickable = true
        isFocusable = true
        setOnClickListener {
            dismissQuickly()
        }
    }

    fun playEntrance(onFinished: (() -> Unit)? = null) {
        animator?.cancel()
        animate().cancel()
        visibility = VISIBLE
        alpha = 1f
        enterFraction = 0f

        animator = ValueAnimator.ofFloat(0f, 1f).apply {
            duration = 1450L
            addUpdateListener { anim ->
                val raw = anim.animatedValue as Float
                // 0.00..0.52: Fade & micro-scale masuk dengan kurva Emphasized Decelerate
                val enterRaw = (raw / 0.52f).coerceIn(0f, 1f)
                enterFraction = emphasizedInterpolator.getInterpolation(enterRaw)

                // 0.52..0.78: Tahan bersih | 0.78..1.00: Dissolve halus ke layar utama
                alpha = if (raw > 0.78f) {
                    1f - ((raw - 0.78f) / 0.22f).coerceIn(0f, 1f)
                } else {
                    1f
                }
                invalidate()
            }
            addListener(object : AnimatorListenerAdapter() {
                override fun onAnimationEnd(animation: Animator) {
                    visibility = GONE
                    alpha = 1f
                    onFinished?.invoke()
                }
            })
            start()
        }
    }

    private fun dismissQuickly() {
        animator?.cancel()
        animate()
            .alpha(0f)
            .setDuration(180L)
            .withEndAction {
                visibility = GONE
                alpha = 1f
            }
            .start()
    }

    override fun onDetachedFromWindow() {
        animator?.cancel()
        super.onDetachedFromWindow()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width
        val h = height
        if (w <= 0 || h <= 0) return

        val dp = resources.displayMetrics.density
        val cx = w * 0.5f
        val cy = h * 0.45f
        val emblemHalfW = min(w, h) * 0.145f

        if (w != builtForWidth || h != builtForHeight) {
            builtForWidth = w
            builtForHeight = h
            ToyotaEmblemPath.build(cx, cy, emblemHalfW, emblemPath)
        }

        // Micro-scale halus 0.94 -> 1.00 (standar transisi OEM modern, tidak berlebihan)
        val scale = 0.94f + (0.06f * enterFraction)
        val emblemAlpha = (255 * enterFraction).toInt().coerceIn(0, 255)
        emblemPaint.alpha = emblemAlpha

        canvas.save()
        canvas.scale(scale, scale, cx, cy)
        canvas.drawPath(emblemPath, emblemPaint)
        canvas.restore()

        // Wordmark "TOYOTA" proporsional & garis aksen tipis merah Toyota (20dp)
        val textProgress = ((enterFraction - 0.18f) / 0.82f).coerceIn(0f, 1f)
        if (textProgress > 0f) {
            val offsetY = (1f - textProgress) * 6f * dp
            wordmarkPaint.textSize = 17f * dp
            wordmarkPaint.letterSpacing = 0.34f
            wordmarkPaint.alpha = (255 * textProgress).toInt()

            val textY = cy + (emblemHalfW * 0.635f) + (32f * dp) + offsetY
            canvas.drawText("TOYOTA", cx, textY, wordmarkPaint)

            accentLinePaint.strokeWidth = 2f * dp
            accentLinePaint.alpha = (220 * textProgress).toInt()
            val halfLine = 12f * dp * textProgress
            val lineY = textY + (14f * dp)
            canvas.drawLine(cx - halfLine, lineY, cx + halfLine, lineY, accentLinePaint)
        }
    }
}
