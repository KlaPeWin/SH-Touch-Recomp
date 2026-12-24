package de.klaus.sharrier

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.DashPathEffect
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.view.View
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin
import kotlin.random.Random

/**
 * 100% copyright-free procedural arcade bezels rendered once into a cached offscreen ARGB_8888 Bitmap.
 * Styles:
 *   - DELUXE_COCKPIT (default): inspired by classic 1985 hydraulic sit-down motion cabinets
 *     (pearl-white fiberglass wings, matte-black CRT shroud, red/yellow/blue diagonal stripes,
 *      concentric turbine/target emblems, round analog gauges, bright backlit marquee).
 *   - ARCADE_CABINET: dark 1980s synthwave neon cabinet.
 *   - MINIMAL_CRT: matte AMOLED dark CRT bezel.
 *   - OFF: hidden.
 */
class BezelView(context: Context) : View(context) {

    private var cachedBitmap: Bitmap? = null
    private var lastKey: String = ""
    private var layout: ScreenLayout? = null
    private var bezelStyle: BezelStyle = BezelStyle.DELUXE_COCKPIT
    private var crtShader: CrtShaderMode = CrtShaderMode.CRT_LOTTES
    private var fireMode: FireMode = FireMode.TOUCH_AUTO

    init {
        isClickable = false
        isFocusable = false
    }

    fun update(layout: ScreenLayout, bezelStyle: BezelStyle, crtShader: CrtShaderMode, fireMode: FireMode) {
        this.layout = layout
        this.bezelStyle = bezelStyle
        this.crtShader = crtShader
        this.fireMode = fireMode
        visibility = if (bezelStyle == BezelStyle.OFF) GONE else VISIBLE
        if (bezelStyle == BezelStyle.OFF) {
            lastKey = ""
            return
        }
        val key = "${layout.screenW}x${layout.screenH}_${layout.isPortrait}_${bezelStyle.id}_${crtShader.id}_${fireMode.name}_" +
            "${layout.gameRect.toShortString()}_${layout.bezelOuterRect.toShortString()}"
        if (key != lastKey) {
            lastKey = key
            rebuildCache(layout)
            invalidate()
        }
    }

    override fun onDraw(canvas: Canvas) {
        if (bezelStyle == BezelStyle.OFF) return
        val bmp = cachedBitmap ?: return
        canvas.drawBitmap(bmp, 0f, 0f, null)
    }

    override fun onDetachedFromWindow() {
        super.onDetachedFromWindow()
        cachedBitmap?.recycle()
        cachedBitmap = null
        lastKey = ""
    }

    private fun rebuildCache(l: ScreenLayout) {
        val w = l.screenW.coerceAtLeast(1)
        val h = l.screenH.coerceAtLeast(1)
        val bmp = cachedBitmap?.takeIf { it.width == w && it.height == h }
            ?: Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888).also {
                cachedBitmap?.recycle()
                cachedBitmap = it
            }
        bmp.eraseColor(Color.TRANSPARENT)

        val c = Canvas(bmp)
        val dp = resources.displayMetrics.density
        val p = Paint(Paint.ANTI_ALIAS_FLAG)
        val cornerR = when (crtShader) {
            CrtShaderMode.CRT_GEOM -> min(l.gameRect.width(), l.gameRect.height()) * 0.042f
            CrtShaderMode.CRT_LOTTES -> min(l.gameRect.width(), l.gameRect.height()) * 0.032f
            else -> 6f * dp
        }

        when (bezelStyle) {
            BezelStyle.DELUXE_COCKPIT -> {
                drawDeluxeCockpit(c, p, l, dp, cornerR)
            }
            BezelStyle.ARCADE_CABINET -> {
                drawCosmicBackground(c, p, l, dp)
                if (l.isPortrait) {
                    drawSynthwaveMarquee(c, p, l.marqueeRect, dp)
                    drawSynthwaveControlDeck(c, p, l, dp)
                } else {
                    drawSynthwaveSideArt(c, p, l, dp)
                }
                drawCrtFrame(c, p, l, dp, cornerR, minimal = false)
            }
            BezelStyle.MINIMAL_CRT -> {
                c.drawColor(Color.rgb(5, 6, 10))
                drawCrtFrame(c, p, l, dp, cornerR, minimal = true)
            }
            BezelStyle.OFF -> return
        }
        punchScreenAndLip(c, p, l, dp, cornerR)
    }

    // =========================================================================
    // DELUXE COCKPIT (inspired by classic 1985 white hydraulic sit-down cab)
    // 100% original graphics — no logos, characters, or trademarks.
    // =========================================================================
    private fun drawDeluxeCockpit(c: Canvas, p: Paint, l: ScreenLayout, dp: Float, cornerR: Float) {
        val w = l.screenW.toFloat()
        val h = l.screenH.toFloat()

        // 1. Sculpted pearl-white / brushed-silver outer fiberglass shell
        p.style = Paint.Style.FILL
        p.shader = LinearGradient(
            0f, 0f, w * 0.2f, h,
            intArrayOf(
                Color.rgb(232, 236, 244),
                Color.rgb(244, 246, 250),
                Color.rgb(214, 222, 234),
                Color.rgb(184, 194, 212)
            ),
            floatArrayOf(0f, 0.28f, 0.72f, 1f),
            Shader.TileMode.CLAMP
        )
        c.drawRect(0f, 0f, w, h, p)
        p.shader = null

        // Soft top/side molded plastic contour shadows
        p.style = Paint.Style.FILL
        p.shader = LinearGradient(0f, 0f, 0f, 22f * dp, Color.argb(65, 25, 34, 52), Color.TRANSPARENT, Shader.TileMode.CLAMP)
        c.drawRect(0f, 0f, w, 22f * dp, p)
        p.shader = null

        if (l.isPortrait) {
            // Side diagonal racing stripes flanking the white shell margins
            drawMechaStripes(c, p, 0f, 0f, l.screenW.toFloat(), l.bezelOuterRect.bottom, 1f, dp, subtle = true)

            // Bright backlit 1985 marquee hood at top
            drawDeluxeMarquee(c, p, l.marqueeRect, dp)

            // Deep matte-black CRT shroud spanning full width around the monitor
            val hoodRect = RectF(
                0f, (l.marqueeRect.bottom - 2f * dp).coerceAtLeast(0f),
                w, l.bezelOuterRect.bottom + 2f * dp
            )
            p.style = Paint.Style.FILL
            p.shader = LinearGradient(
                0f, hoodRect.top, 0f, hoodRect.bottom,
                intArrayOf(Color.rgb(22, 25, 34), Color.rgb(10, 12, 18), Color.rgb(18, 21, 30)),
                floatArrayOf(0f, 0.5f, 1f),
                Shader.TileMode.CLAMP
            )
            c.drawRect(hoodRect, p)
            p.shader = null

            // White molded outer side-fins flanking the black monitor hood
            val finW = (l.bezelOuterRect.left + 2f * dp).coerceAtLeast(0f)
            if (finW > 4f * dp) {
                p.color = Color.rgb(238, 241, 246)
                c.drawRect(0f, hoodRect.top, finW * 0.65f, hoodRect.bottom, p)
                c.drawRect(w - finW * 0.65f, hoodRect.top, w, hoodRect.bottom, p)
            }

            // Crisp metallic CRT bezel rim & hex bolts
            drawDeluxeCrtShroud(c, p, l, dp, cornerR)

            // Black analog cockpit gauge strip + lower control deck
            drawDeluxePortraitDeck(c, p, l, dp)
        } else {
            // LANDSCAPE: Symmetrical white hydraulic cabinet wings flanking black CRT shroud
            val leftW = l.bezelOuterRect.left
            val rightStart = l.bezelOuterRect.right
            val rightW = w - rightStart

            // Left wing racing stripes + concentric turbine emblem + mini analog gauges
            c.save()
            c.clipRect(0f, 0f, leftW, h)
            drawMechaStripes(c, p, 0f, 0f, leftW, h, 1f, dp, subtle = false)
            if (leftW >= 90f * dp) {
                // Iconic concentric target/turbine emblem on lower left wing
                val embR = min(leftW * 0.34f, h * 0.16f)
                drawTurbineEmblem(c, p, leftW * 0.50f, h * 0.72f, embR, dp)
                // Mini analog gauge pod + warning LEDs on upper left wing
                val podW = (leftW * 0.76f).coerceAtMost(132f * dp)
                val podH = 54f * dp
                val podRect = RectF(leftW * 0.50f - podW * 0.5f, 18f * dp, leftW * 0.50f + podW * 0.5f, 18f * dp + podH)
                drawGaugePod(c, p, podRect, dp, count = 2)
            }
            // Panel seam line near CRT hood
            p.style = Paint.Style.STROKE
            p.strokeWidth = 2f * dp
            p.color = Color.rgb(42, 48, 62)
            c.drawLine(leftW - 2f * dp, 0f, leftW - 2f * dp, h, p)
            c.restore()

            // Right wing racing stripes + concentric turbine emblem (buttons sit cleanly at top-right!)
            c.save()
            c.clipRect(rightStart, 0f, w, h)
            drawMechaStripes(c, p, rightStart, 0f, rightW, h, -1f, dp, subtle = false)
            if (rightW >= 90f * dp) {
                val embR = min(rightW * 0.32f, h * 0.15f)
                val embY = (h * 0.74f).coerceAtLeast(172f * dp + embR)
                if (embY + embR < h - 8f * dp) {
                    drawTurbineEmblem(c, p, rightStart + rightW * 0.50f, embY, embR, dp)
                }
            }
            p.style = Paint.Style.STROKE
            p.strokeWidth = 2f * dp
            p.color = Color.rgb(42, 48, 62)
            c.drawLine(rightStart + 2f * dp, 0f, rightStart + 2f * dp, h, p)
            c.restore()

            // Matte-black center monitor hood
            val hoodRect = RectF(
                (l.bezelOuterRect.left - 3f * dp).coerceAtLeast(0f), 0f,
                (l.bezelOuterRect.right + 3f * dp).coerceAtMost(w), h
            )
            p.style = Paint.Style.FILL
            p.shader = LinearGradient(
                hoodRect.left, 0f, hoodRect.right, 0f,
                intArrayOf(Color.rgb(16, 19, 26), Color.rgb(26, 30, 42), Color.rgb(14, 16, 22)),
                floatArrayOf(0f, 0.5f, 1f),
                Shader.TileMode.CLAMP
            )
            c.drawRect(hoodRect, p)
            p.shader = null

            // Subtle red/yellow/blue horizontal trim caps top & bottom of hood
            val barH = 3.5f * dp
            p.color = Color.rgb(228, 38, 38); c.drawRect(hoodRect.left, 0f, hoodRect.right, barH, p)
            p.color = Color.rgb(255, 198, 32); c.drawRect(hoodRect.left, barH, hoodRect.right, barH * 2f, p)
            p.color = Color.rgb(24, 152, 232); c.drawRect(hoodRect.left, h - barH, hoodRect.right, h, p)

            drawDeluxeCrtShroud(c, p, l, dp, cornerR)
        }
    }

    private fun drawMechaStripes(
        c: Canvas, p: Paint, x0: Float, y0: Float, w: Float, h: Float,
        dir: Float, dp: Float, subtle: Boolean
    ) {
        val alpha = if (subtle) 125 else 245
        val band = if (subtle) 9f * dp else 14f * dp
        val shift = if (subtle) 18f * dp else 38f * dp

        // Helper for tilted stripe parallelogram
        fun stripe(offsetY: Float, thickness: Float, color: Int) {
            val path = Path()
            val yL = if (dir > 0f) offsetY else offsetY + shift
            val yR = if (dir > 0f) offsetY + shift else offsetY
            path.moveTo(x0 - 4f * dp, yL)
            path.lineTo(x0 + w + 4f * dp, yR)
            path.lineTo(x0 + w + 4f * dp, yR + thickness)
            path.lineTo(x0 - 4f * dp, yL + thickness)
            path.close()
            p.style = Paint.Style.FILL
            p.color = color
            c.drawPath(path, p)
        }

        val baseY = h * 0.34f
        stripe(baseY, band, Color.argb(alpha, 226, 38, 38))                     // Signal red
        stripe(baseY + band, 2.2f * dp, Color.argb(alpha, 24, 28, 38))          // Crisp dark seam
        stripe(baseY + band + 2.2f * dp, band * 1.15f, Color.argb(alpha, 255, 198, 28)) // Sunburst yellow
        stripe(baseY + band * 2.15f + 2.2f * dp, 2.2f * dp, Color.argb(alpha, 24, 28, 38))
        stripe(baseY + band * 2.15f + 4.4f * dp, band * 0.9f, Color.argb(alpha, 26, 152, 232)) // Sky blue
    }

    private fun drawTurbineEmblem(c: Canvas, p: Paint, cx: Float, cy: Float, r: Float, dp: Float) {
        // Drop shadow
        p.style = Paint.Style.FILL
        p.color = Color.argb(70, 12, 18, 30)
        c.drawCircle(cx, cy + 2f * dp, r * 1.04f, p)

        // Outer charcoal armor ring
        p.color = Color.rgb(30, 34, 46)
        c.drawCircle(cx, cy, r, p)
        // White contrast ring
        p.color = Color.rgb(245, 247, 250)
        c.drawCircle(cx, cy, r * 0.86f, p)
        // Amber/orange sunburst core
        p.shader = RadialGradient(
            cx, cy, r * 0.72f,
            intArrayOf(Color.rgb(255, 236, 98), Color.rgb(255, 148, 24), Color.rgb(218, 52, 28)),
            floatArrayOf(0f, 0.58f, 1f),
            Shader.TileMode.CLAMP
        )
        c.drawCircle(cx, cy, r * 0.72f, p)
        p.shader = null

        // Segmented radial cockpit ticks (classic 80s mecha decal detail)
        p.style = Paint.Style.STROKE
        p.strokeWidth = (r * 0.14f).coerceAtLeast(1.8f * dp)
        p.color = Color.rgb(248, 248, 252)
        p.pathEffect = DashPathEffect(floatArrayOf(r * 0.24f, r * 0.16f), 0f)
        c.drawCircle(cx, cy, r * 0.50f, p)
        p.pathEffect = null

        // Thin dark ring + bright red core
        p.strokeWidth = 1.6f * dp
        p.color = Color.rgb(32, 34, 44)
        c.drawCircle(cx, cy, r * 0.28f, p)
        p.style = Paint.Style.FILL
        p.color = Color.rgb(232, 42, 42)
        c.drawCircle(cx, cy, r * 0.18f, p)
        p.color = Color.argb(190, 255, 255, 255)
        c.drawCircle(cx - r * 0.05f, cy - r * 0.05f, r * 0.06f, p)
    }

    private fun drawCockpitGauge(
        c: Canvas, p: Paint, cx: Float, cy: Float, r: Float,
        needleDeg: Float, accentColor: Int, dp: Float
    ) {
        // Metallic chrome outer bezel
        p.style = Paint.Style.FILL
        p.shader = LinearGradient(cx - r, cy - r, cx + r, cy + r, Color.rgb(190, 200, 215), Color.rgb(65, 72, 88), Shader.TileMode.CLAMP)
        c.drawCircle(cx, cy, r, p)
        p.shader = null
        // Matte black dial face
        p.color = Color.rgb(10, 12, 18)
        c.drawCircle(cx, cy, r * 0.84f, p)

        // Radial tick marks
        p.style = Paint.Style.STROKE
        p.strokeWidth = 1.2f * dp
        for (i in 0..8) {
            val ang = Math.toRadians((135.0 + i * 33.75))
            val x1 = cx + (cos(ang) * r * 0.56f).toFloat()
            val y1 = cy + (sin(ang) * r * 0.56f).toFloat()
            val x2 = cx + (cos(ang) * r * 0.74f).toFloat()
            val y2 = cy + (sin(ang) * r * 0.74f).toFloat()
            p.color = when {
                i >= 7 -> Color.rgb(245, 58, 52)
                i >= 5 -> Color.rgb(255, 198, 42)
                else -> Color.argb(200, 215, 232, 248)
            }
            c.drawLine(x1, y1, x2, y2, p)
        }

        // Indicator needle
        val rad = Math.toRadians(needleDeg.toDouble())
        p.color = accentColor
        p.strokeWidth = 1.8f * dp
        p.strokeCap = Paint.Cap.ROUND
        c.drawLine(
            cx, cy,
            cx + (cos(rad) * r * 0.64f).toFloat(),
            cy + (sin(rad) * r * 0.64f).toFloat(),
            p
        )
        p.strokeCap = Paint.Cap.BUTT

        // Center hub + subtle glass dot
        p.style = Paint.Style.FILL
        p.color = Color.rgb(220, 226, 238)
        c.drawCircle(cx, cy, r * 0.16f, p)
        p.color = Color.argb(75, 255, 255, 255)
        c.drawCircle(cx - r * 0.25f, cy - r * 0.28f, r * 0.18f, p)
    }

    private fun drawGaugePod(c: Canvas, p: Paint, rect: RectF, dp: Float, count: Int) {
        p.style = Paint.Style.FILL
        p.color = Color.rgb(18, 22, 32)
        c.drawRoundRect(rect, 8f * dp, 8f * dp, p)
        p.style = Paint.Style.STROKE
        p.strokeWidth = 1.5f * dp
        p.color = Color.rgb(74, 82, 102)
        c.drawRoundRect(rect, 8f * dp, 8f * dp, p)

        val r = (rect.height() * 0.34f).coerceAtMost(rect.width() / (count * 2.5f))
        val cy = rect.centerY() - 3f * dp
        val needles = floatArrayOf(225f, 310f, 195f, 335f)
        val accents = intArrayOf(Color.rgb(255, 92, 48), Color.rgb(48, 238, 255), Color.rgb(255, 206, 54), Color.rgb(255, 72, 92))
        for (i in 0 until count) {
            val cx = rect.left + rect.width() * ((i + 0.5f) / count)
            drawCockpitGauge(c, p, cx, cy, r, needles[i % needles.size], accents[i % accents.size], dp)
        }
        // Tiny status LED row along bottom edge
        val ledY = rect.bottom - 7f * dp
        val leds = intArrayOf(Color.rgb(48, 255, 118), Color.rgb(255, 204, 42), Color.rgb(255, 58, 52))
        p.style = Paint.Style.FILL
        for (i in leds.indices) {
            val lx = rect.centerX() + (i - 1) * 11f * dp
            p.color = leds[i]
            c.drawCircle(lx, ledY, 2.2f * dp, p)
        }
    }

    private fun drawDeluxeMarquee(c: Canvas, p: Paint, rect: RectF, dp: Float) {
        if (rect.isEmpty) return
        val m = RectF(rect.left + 8f * dp, rect.top + 3f * dp, rect.right - 8f * dp, rect.bottom - 3f * dp)
        val rad = 10f * dp

        // Subtle warm backlit glow halo
        p.style = Paint.Style.FILL
        p.shader = RadialGradient(
            m.centerX(), m.centerY(), m.width() * 0.58f,
            Color.argb(95, 255, 224, 120), Color.TRANSPARENT, Shader.TileMode.CLAMP
        )
        c.drawRoundRect(RectF(m.left - 5f * dp, m.top - 4f * dp, m.right + 5f * dp, m.bottom + 6f * dp), rad + 4f * dp, rad + 4f * dp, p)
        p.shader = null

        c.save()
        val path = Path().apply { addRoundRect(m, rad, rad, Path.Direction.CW) }
        c.clipPath(path)

        // Bright sunlit 1985 backlit arcade sky gradient (matching the bright yellow/blue marquee in the photo!)
        p.shader = LinearGradient(
            m.left, m.top, m.left, m.bottom,
            intArrayOf(
                Color.rgb(18, 128, 218),
                Color.rgb(122, 216, 250),
                Color.rgb(255, 248, 198),
                Color.rgb(255, 214, 78)
            ),
            floatArrayOf(0f, 0.36f, 0.72f, 1f),
            Shader.TileMode.CLAMP
        )
        c.drawRect(m, p)
        p.shader = null

        // Light emerald horizon grid along bottom quarter
        val horizonY = m.top + m.height() * 0.74f
        p.style = Paint.Style.STROKE
        p.strokeWidth = 1f * dp
        p.color = Color.argb(120, 26, 152, 92)
        c.drawLine(m.left, horizonY, m.right, horizonY, p)
        for (i in 1..2) {
            val gy = horizonY + (m.bottom - horizonY) * (i / 2f)
            c.drawLine(m.left, gy, m.right, gy, p)
        }
        val vpX = m.centerX()
        for (k in -7..7) {
            c.drawLine(vpX + k * 7f * dp, horizonY, vpX + k * m.width() * 0.11f, m.bottom, p)
        }

        // Bold diagonal red/yellow/blue speed chevrons on left & right marquee edges
        p.style = Paint.Style.FILL
        val chevW = 14f * dp
        fun chevron(xBase: Float, dir: Float, col: Int) {
            val cp = Path().apply {
                moveTo(xBase, m.top)
                lineTo(xBase + dir * chevW, m.top)
                lineTo(xBase + dir * (chevW + 18f * dp), m.bottom)
                lineTo(xBase + dir * 18f * dp, m.bottom)
                close()
            }
            p.color = col
            c.drawPath(cp, p)
        }
        chevron(m.left - 2f * dp, 1f, Color.rgb(228, 38, 38))
        chevron(m.left + 13f * dp, 1f, Color.rgb(255, 198, 28))
        chevron(m.right + 2f * dp, -1f, Color.rgb(228, 38, 38))
        chevron(m.right - 13f * dp, -1f, Color.rgb(255, 198, 28))

        // Crisp metallic 80s title typography (100% copyright-free)
        val titleSize = (m.height() * 0.34f).coerceIn(17f * dp, 29f * dp)
        val tp = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            textAlign = Paint.Align.CENTER
            textSize = titleSize
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD_ITALIC)
            letterSpacing = 0.06f
        }
        val titleY = m.top + m.height() * 0.50f
        tp.style = Paint.Style.STROKE
        tp.strokeWidth = 4.6f * dp
        tp.color = Color.rgb(18, 28, 58)
        c.drawText("DELUXE MOTION · 1985", m.centerX(), titleY, tp)
        tp.style = Paint.Style.FILL
        tp.shader = LinearGradient(
            0f, titleY - titleSize, 0f, titleY,
            intArrayOf(Color.rgb(255, 255, 255), Color.rgb(180, 232, 255), Color.rgb(28, 128, 224)),
            floatArrayOf(0f, 0.52f, 1f),
            Shader.TileMode.CLAMP
        )
        c.drawText("DELUXE MOTION · 1985", m.centerX(), titleY, tp)

        val sp = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            textAlign = Paint.Align.CENTER
            textSize = (m.height() * 0.14f).coerceIn(8.5f * dp, 12f * dp)
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
            letterSpacing = 0.2f
            color = Color.rgb(20, 32, 62)
        }
        c.drawText("HYDRAULIC FLIGHT CABINET", m.centerX(), titleY + m.height() * 0.27f, sp)

        // Subtle glass reflection
        p.shader = LinearGradient(m.left, m.top, m.left, m.centerY(), Color.argb(55, 255, 255, 255), Color.TRANSPARENT, Shader.TileMode.CLAMP)
        c.drawRect(m.left, m.top, m.right, m.centerY(), p)
        p.shader = null
        c.restore()

        // Bold matte-black outer marquee frame
        p.style = Paint.Style.STROKE
        p.strokeWidth = 3f * dp
        p.color = Color.rgb(18, 22, 32)
        c.drawRoundRect(m, rad, rad, p)
    }

    private fun drawDeluxeCrtShroud(c: Canvas, p: Paint, l: ScreenLayout, dp: Float, cornerR: Float) {
        val outer = l.bezelOuterRect
        val outerR = cornerR + 9f * dp

        // Subtle metallic recess border
        p.style = Paint.Style.FILL
        p.shader = LinearGradient(
            outer.left, outer.top, outer.right, outer.bottom,
            Color.rgb(42, 47, 60), Color.rgb(12, 14, 20), Shader.TileMode.CLAMP
        )
        c.drawRoundRect(outer, outerR, outerR, p)
        p.shader = null

        p.style = Paint.Style.STROKE
        p.strokeWidth = 1.6f * dp
        p.color = Color.argb(145, 165, 178, 198)
        c.drawRoundRect(outer, outerR, outerR, p)

        // 4 recessed hex bolts
        val ins = 7.5f * dp
        val bolts = listOf(
            outer.left + ins to outer.top + ins,
            outer.right - ins to outer.top + ins,
            outer.left + ins to outer.bottom - ins,
            outer.right - ins to outer.bottom - ins
        )
        p.style = Paint.Style.FILL
        for ((bx, by) in bolts) {
            p.color = Color.rgb(8, 10, 14)
            c.drawCircle(bx, by, 2.8f * dp, p)
            p.color = Color.rgb(120, 130, 148)
            c.drawCircle(bx - 0.5f * dp, by - 0.5f * dp, 1.3f * dp, p)
        }

        // Green power LED bottom-right
        val ledX = outer.right - 24f * dp
        val ledY = outer.bottom - 6.5f * dp
        p.shader = RadialGradient(ledX, ledY, 5.5f * dp, Color.argb(170, 48, 255, 120), Color.TRANSPARENT, Shader.TileMode.CLAMP)
        c.drawCircle(ledX, ledY, 5.5f * dp, p)
        p.shader = null
        p.color = Color.rgb(128, 255, 168)
        c.drawCircle(ledX, ledY, 1.9f * dp, p)
    }

    private fun drawDeluxePortraitDeck(c: Canvas, p: Paint, l: ScreenLayout, dp: Float) {
        val deck = l.deckRect
        if (deck.isEmpty) return

        // Upper black cockpit instrument console (0..86dp below monitor)
        val consoleBottom = (deck.top + 86f * dp).coerceAtMost(deck.bottom)
        p.style = Paint.Style.FILL
        p.shader = LinearGradient(
            0f, deck.top, 0f, consoleBottom,
            intArrayOf(Color.rgb(28, 32, 42), Color.rgb(14, 16, 22), Color.rgb(22, 26, 36)),
            floatArrayOf(0f, 0.55f, 1f),
            Shader.TileMode.CLAMP
        )
        c.drawRect(deck.left, deck.top, deck.right, consoleBottom, p)
        p.shader = null

        // Round cockpit analog gauges + LED cluster in top 36dp of console
        val gCy = deck.top + 20f * dp
        val gR = 13.5f * dp
        drawCockpitGauge(c, p, deck.left + 38f * dp, gCy, gR, 215f, Color.rgb(255, 92, 48), dp)
        drawCockpitGauge(c, p, deck.left + 74f * dp, gCy, gR, 305f, Color.rgb(48, 238, 255), dp)
        drawCockpitGauge(c, p, deck.right - 74f * dp, gCy, gR, 240f, Color.rgb(255, 206, 54), dp)
        drawCockpitGauge(c, p, deck.right - 38f * dp, gCy, gR, 325f, Color.rgb(255, 68, 86), dp)

        // Center warning / power indicator LEDs between gauges
        val leds = intArrayOf(Color.rgb(48, 255, 118), Color.rgb(255, 204, 42), Color.rgb(255, 58, 52), Color.rgb(58, 210, 255))
        p.style = Paint.Style.FILL
        for (i in leds.indices) {
            val lx = deck.centerX() + (i - 1.5f) * 18f * dp
            p.color = Color.argb(90, Color.red(leds[i]), Color.green(leds[i]), Color.blue(leds[i]))
            c.drawCircle(lx, gCy, 5.5f * dp, p)
            p.color = leds[i]
            c.drawCircle(lx, gCy, 2.7f * dp, p)
        }

        // Crisp red/yellow/blue horizontal mecha trim bar separating console from lower thumb deck
        val trimY = consoleBottom
        p.color = Color.rgb(228, 38, 38); c.drawRect(deck.left, trimY, deck.right, trimY + 3f * dp, p)
        p.color = Color.rgb(255, 198, 28); c.drawRect(deck.left, trimY + 3f * dp, deck.right, trimY + 6f * dp, p)
        p.color = Color.rgb(24, 152, 232); c.drawRect(deck.left, trimY + 6f * dp, deck.right, trimY + 8.5f * dp, p)

        // Lower pearl-white flanks + recessed dark flight-drag pad
        val lowerTop = trimY + 8.5f * dp
        if (deck.bottom - lowerTop >= 70f * dp) {
            val padRect = RectF(deck.left + 16f * dp, lowerTop + 10f * dp, deck.right - 16f * dp, deck.bottom - 20f * dp)
            val rad = 16f * dp

            // Recessed dark flight deck surface
            c.save()
            val path = Path().apply { addRoundRect(padRect, rad, rad, Path.Direction.CW) }
            c.clipPath(path)

            p.style = Paint.Style.FILL
            p.shader = LinearGradient(
                0f, padRect.top, 0f, padRect.bottom,
                Color.rgb(12, 18, 28), Color.rgb(8, 12, 20), Shader.TileMode.CLAMP
            )
            c.drawRect(padRect, p)
            p.shader = null

            // Subtle emerald cockpit perspective grid
            p.style = Paint.Style.STROKE
            p.strokeWidth = 1f * dp
            p.color = Color.argb(54, 0, 235, 190)
            for (i in 1..5) {
                val t = i / 5f
                val gy = padRect.top + padRect.height() * (0.16f + 0.84f * t * t)
                c.drawLine(padRect.left, gy, padRect.right, gy, p)
            }
            val vpX = padRect.centerX()
            for (k in -4..4) {
                c.drawLine(vpX + k * padRect.width() * 0.045f, padRect.top, vpX + k * padRect.width() * 0.14f, padRect.bottom, p)
            }

            // Twin miniature concentric target emblems tucked into bottom corners of pad
            val tinyR = (padRect.height() * 0.15f).coerceIn(14f * dp, 24f * dp)
            drawTurbineEmblem(c, p, padRect.left + tinyR + 14f * dp, padRect.bottom - tinyR - 10f * dp, tinyR, dp)
            drawTurbineEmblem(c, p, padRect.right - tinyR - 14f * dp, padRect.bottom - tinyR - 10f * dp, tinyR, dp)
            c.restore()

            p.style = Paint.Style.STROKE
            p.strokeWidth = 2.2f * dp
            p.color = Color.rgb(32, 38, 52)
            c.drawRoundRect(padRect, rad, rad, p)

            val hintPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                textAlign = Paint.Align.CENTER
                textSize = 10.5f * dp
                typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
                letterSpacing = 0.18f
                color = Color.argb(135, 150, 238, 255)
            }
            val label = when (fireMode) {
                FireMode.TOUCH_AUTO -> context.getString(R.string.hint_touch)
                FireMode.ALWAYS_AUTO -> context.getString(R.string.hint_auto)
                FireMode.MANUAL -> context.getString(R.string.hint_manual)
            }
            val width = hintPaint.measureText(label)
            if (width > padRect.width() * 0.92f) hintPaint.textSize *= padRect.width() * 0.92f / width
            c.drawText(label, padRect.centerX(), padRect.bottom - 14f * dp, hintPaint)
        }
    }

    // =========================================================================
    // ARCADE_CABINET (dark 1980s synthwave neon theme)
    // =========================================================================
    private fun drawCosmicBackground(c: Canvas, p: Paint, l: ScreenLayout, dp: Float) {
        val w = l.screenW.toFloat()
        val h = l.screenH.toFloat()
        p.style = Paint.Style.FILL
        p.shader = LinearGradient(
            0f, 0f, 0f, h,
            intArrayOf(Color.rgb(8, 10, 26), Color.rgb(22, 12, 46), Color.rgb(12, 14, 34), Color.rgb(7, 9, 20)),
            floatArrayOf(0f, 0.35f, 0.72f, 1f),
            Shader.TileMode.CLAMP
        )
        c.drawRect(0f, 0f, w, h, p)
        p.shader = null

        val rng = Random(198507)
        val starCount = if (l.isPortrait) 80 else 110
        for (i in 0 until starCount) {
            val sx = rng.nextFloat() * w
            val sy = rng.nextFloat() * h * 0.78f
            val sr = (0.7f + rng.nextFloat() * 1.4f) * dp * 0.65f
            val alpha = 45 + rng.nextInt(140)
            p.color = when (i % 5) {
                0 -> Color.argb(alpha, 150, 240, 255)
                1 -> Color.argb(alpha, 255, 225, 160)
                else -> Color.argb(alpha, 235, 240, 255)
            }
            c.drawCircle(sx, sy, sr, p)
        }
    }

    private fun drawSynthwaveMarquee(c: Canvas, p: Paint, rect: RectF, dp: Float) {
        if (rect.isEmpty) return
        val m = RectF(rect.left + 8f * dp, rect.top + 3f * dp, rect.right - 8f * dp, rect.bottom - 3f * dp)
        val rad = 10f * dp

        p.style = Paint.Style.FILL
        p.shader = RadialGradient(m.centerX(), m.centerY(), m.width() * 0.58f, Color.argb(90, 255, 120, 210), Color.TRANSPARENT, Shader.TileMode.CLAMP)
        c.drawRoundRect(RectF(m.left - 6f * dp, m.top - 4f * dp, m.right + 6f * dp, m.bottom + 8f * dp), rad + 4f * dp, rad + 4f * dp, p)
        p.shader = null

        c.save()
        val clipPath = Path().apply { addRoundRect(m, rad, rad, Path.Direction.CW) }
        c.clipPath(clipPath)

        p.shader = LinearGradient(
            m.left, m.top, m.left, m.bottom,
            intArrayOf(Color.rgb(18, 8, 42), Color.rgb(58, 14, 72), Color.rgb(20, 12, 40), Color.rgb(6, 36, 42)),
            floatArrayOf(0f, 0.52f, 0.64f, 1f),
            Shader.TileMode.CLAMP
        )
        c.drawRect(m, p)
        p.shader = null

        val horizonY = m.top + m.height() * 0.68f
        val sunR = m.height() * 0.44f
        c.save()
        c.clipRect(m.left, m.top, m.right, horizonY)
        p.shader = LinearGradient(m.centerX(), horizonY - sunR * 1.4f, m.centerX(), horizonY, Color.rgb(255, 224, 96), Color.rgb(255, 58, 138), Shader.TileMode.CLAMP)
        c.drawCircle(m.centerX(), horizonY - sunR * 0.25f, sunR, p)
        p.shader = null
        p.color = Color.rgb(44, 12, 58)
        for (i in 0 until 4) {
            val sy = horizonY - sunR * (0.12f + i * 0.16f)
            c.drawRect(m.centerX() - sunR, sy, m.centerX() + sunR, sy + (1.6f + (3 - i) * 0.7f) * dp, p)
        }
        c.restore()

        p.style = Paint.Style.STROKE
        p.strokeWidth = 1.1f * dp
        p.color = Color.argb(135, 0, 235, 180)
        c.drawLine(m.left, horizonY, m.right, horizonY, p)
        for (i in 1..3) {
            val t = i / 3f
            val gy = horizonY + (m.bottom - horizonY) * (t * t)
            c.drawLine(m.left, gy, m.right, gy, p)
        }
        for (k in -7..7) {
            c.drawLine(m.centerX() + k * 6f * dp, horizonY, m.centerX() + k * m.width() * 0.11f, m.bottom, p)
        }

        val titleSize = (m.height() * 0.34f).coerceIn(18f * dp, 30f * dp)
        val tp = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            textAlign = Paint.Align.CENTER
            textSize = titleSize
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD_ITALIC)
            letterSpacing = 0.08f
        }
        val titleY = m.top + m.height() * 0.48f
        tp.style = Paint.Style.STROKE; tp.strokeWidth = 4.2f * dp; tp.color = Color.rgb(18, 8, 34)
        c.drawText("SUPER SCALER · 1985", m.centerX(), titleY, tp)
        tp.style = Paint.Style.FILL
        tp.shader = LinearGradient(
            0f, titleY - titleSize, 0f, titleY,
            intArrayOf(Color.rgb(255, 252, 220), Color.rgb(255, 200, 62), Color.rgb(255, 118, 42)),
            floatArrayOf(0f, 0.55f, 1f),
            Shader.TileMode.CLAMP
        )
        c.drawText("SUPER SCALER · 1985", m.centerX(), titleY, tp)

        val sp = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            textAlign = Paint.Align.CENTER
            textSize = (m.height() * 0.145f).coerceIn(8.5f * dp, 12.5f * dp)
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
            letterSpacing = 0.22f
            color = Color.rgb(120, 248, 255)
        }
        c.drawText("ANALOG FLIGHT ARCADE", m.centerX(), titleY + m.height() * 0.26f, sp)
        c.restore()

        p.style = Paint.Style.STROKE; p.strokeWidth = 2.6f * dp
        p.shader = LinearGradient(m.left, m.top, m.right, m.bottom, intArrayOf(Color.rgb(255, 224, 120), Color.rgb(140, 165, 195), Color.rgb(255, 196, 84)), floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP)
        c.drawRoundRect(m, rad, rad, p)
        p.shader = null
    }

    private fun drawSynthwaveSideArt(c: Canvas, p: Paint, l: ScreenLayout, dp: Float) {
        val h = l.screenH.toFloat()
        val panels = listOf(RectF(0f, 0f, l.bezelOuterRect.left, h) to true, RectF(l.bezelOuterRect.right, 0f, l.screenW.toFloat(), h) to false)
        for ((panel, isLeft) in panels) {
            if (panel.width() < 8f * dp) continue
            c.save(); c.clipRect(panel)
            val horizonY = h * 0.60f
            p.style = Paint.Style.STROKE; p.strokeWidth = 1.1f * dp; p.color = Color.argb(85, 0, 235, 185)
            c.drawLine(panel.left, horizonY, panel.right, horizonY, p)
            for (i in 1..6) {
                val t = i / 6f
                val gy = horizonY + (h - horizonY) * (t * t)
                c.drawLine(panel.left, gy, panel.right, gy, p)
            }
            val vpX = if (isLeft) l.gameRect.left else l.gameRect.right
            for (k in -4..4) {
                val bx = if (isLeft) panel.right + k * 42f * dp else panel.left + k * 42f * dp
                c.drawLine(vpX, horizonY, bx, h, p)
            }
            val dir = if (isLeft) 1f else -1f
            val anchorX = if (isLeft) panel.right - 14f * dp else panel.left + 14f * dp
            val colors = intArrayOf(Color.argb(150, 0, 225, 255), Color.argb(135, 255, 58, 165), Color.argb(150, 255, 198, 62))
            for (i in colors.indices) {
                p.color = colors[i]; p.strokeWidth = (4.5f - i * 0.7f) * dp
                val off = i * 11f * dp
                c.drawLine(anchorX - dir * (68f * dp + off), 0f, anchorX - dir * off, h * 0.64f, p)
            }
            c.restore()
        }
    }

    private fun drawSynthwaveControlDeck(c: Canvas, p: Paint, l: ScreenLayout, dp: Float) {
        val deck = l.deckRect
        if (deck.isEmpty) return
        p.style = Paint.Style.FILL
        p.shader = LinearGradient(0f, deck.top, 0f, deck.bottom, intArrayOf(Color.rgb(24, 28, 44), Color.rgb(16, 18, 30), Color.rgb(9, 11, 20)), floatArrayOf(0f, 0.22f, 1f), Shader.TileMode.CLAMP)
        c.drawRect(deck, p); p.shader = null
        p.style = Paint.Style.STROKE; p.strokeWidth = 2f * dp
        p.shader = LinearGradient(deck.left, deck.top, deck.right, deck.top, intArrayOf(Color.rgb(0, 210, 255), Color.rgb(255, 198, 72), Color.rgb(255, 68, 168)), floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP)
        c.drawLine(deck.left, deck.top + 1f * dp, deck.right, deck.top + 1f * dp, p); p.shader = null

        val padTop = deck.top + 56f * dp
        val padBottom = deck.bottom - 42f * dp
        if (padBottom - padTop >= 90f * dp) {
            val padRect = RectF(deck.left + 16f * dp, padTop, deck.right - 16f * dp, padBottom)
            val rad = 16f * dp
            c.save(); c.clipPath(Path().apply { addRoundRect(padRect, rad, rad, Path.Direction.CW) })
            p.style = Paint.Style.FILL; p.color = Color.argb(135, 7, 18, 32); c.drawRect(padRect, p)
            p.style = Paint.Style.STROKE; p.strokeWidth = 1f * dp; p.color = Color.argb(46, 0, 235, 190)
            for (i in 1..4) {
                val t = i / 5f
                val gy = padRect.top + padRect.height() * (0.18f + 0.82f * t * t)
                c.drawLine(padRect.left, gy, padRect.right, gy, p)
            }
            for (k in -4..4) {
                c.drawLine(padRect.centerX() + k * padRect.width() * 0.045f, padRect.top, padRect.centerX() + k * padRect.width() * 0.14f, padRect.bottom, p)
            }
            c.restore()
            p.style = Paint.Style.STROKE; p.strokeWidth = 1.4f * dp; p.color = Color.argb(72, 0, 220, 255)
            c.drawRoundRect(padRect, rad, rad, p)
        }
    }

    private fun drawCrtFrame(c: Canvas, p: Paint, l: ScreenLayout, dp: Float, cornerR: Float, minimal: Boolean) {
        val outer = l.bezelOuterRect
        val outerR = cornerR + 8f * dp
        p.style = Paint.Style.FILL; p.color = Color.argb(145, 0, 0, 0)
        c.drawRoundRect(RectF(outer.left - 3f * dp, outer.top + 2f * dp, outer.right + 3f * dp, outer.bottom + 5f * dp), outerR + 2f * dp, outerR + 2f * dp, p)
        p.shader = if (minimal) LinearGradient(outer.left, outer.top, outer.right, outer.bottom, Color.rgb(26, 28, 34), Color.rgb(12, 13, 17), Shader.TileMode.CLAMP)
        else LinearGradient(outer.left, outer.top, outer.right, outer.bottom, Color.rgb(52, 58, 76), Color.rgb(20, 23, 34), Shader.TileMode.CLAMP)
        c.drawRoundRect(outer, outerR, outerR, p); p.shader = null
        p.style = Paint.Style.STROKE; p.strokeWidth = 1.6f * dp
        p.color = if (minimal) Color.argb(90, 90, 100, 120) else Color.argb(145, 135, 155, 185)
        c.drawRoundRect(outer, outerR, outerR, p)
        val ledX = outer.right - 22f * dp; val ledY = outer.bottom - 6f * dp
        p.style = Paint.Style.FILL
        p.shader = RadialGradient(ledX, ledY, 5.5f * dp, Color.argb(160, 40, 255, 120), Color.TRANSPARENT, Shader.TileMode.CLAMP)
        c.drawCircle(ledX, ledY, 5.5f * dp, p); p.shader = null
        p.color = Color.rgb(120, 255, 160); c.drawCircle(ledX, ledY, 1.8f * dp, p)
    }

    private fun punchScreenAndLip(c: Canvas, p: Paint, l: ScreenLayout, dp: Float, cornerR: Float) {
        val clearPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            xfermode = PorterDuffXfermode(PorterDuff.Mode.CLEAR)
        }
        val lipPad = 6.5f * dp
        val lipRect = RectF(
            (l.gameRect.left - lipPad).coerceAtLeast(l.bezelOuterRect.left + 2f * dp),
            (l.gameRect.top - lipPad).coerceAtLeast(l.bezelOuterRect.top + 2f * dp),
            (l.gameRect.right + lipPad).coerceAtMost(l.bezelOuterRect.right - 2f * dp),
            (l.gameRect.bottom + lipPad).coerceAtMost(l.bezelOuterRect.bottom - 2f * dp)
        )
        val lipR = cornerR + 4f * dp
        c.drawRoundRect(lipRect, lipR, lipR, clearPaint)
        p.style = Paint.Style.FILL; p.color = Color.argb(138, 10, 12, 18)
        c.drawRoundRect(lipRect, lipR, lipR, p)
        c.drawRoundRect(l.gameRect, cornerR, cornerR, clearPaint)
        p.style = Paint.Style.STROKE; p.strokeWidth = 1.6f * dp; p.color = Color.argb(165, 8, 10, 16)
        c.drawRoundRect(l.gameRect, cornerR, cornerR, p)
    }
}
