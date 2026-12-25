package de.klaus.sharrier

import android.graphics.RectF
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Single source of truth for screen geometry shared across OpenGL ES CRT viewport,
 * bezel reflection shader, procedural Arcade BezelView, and non-overlapping touch buttons.
 * All coordinates are Android top-down pixel coordinates.
 */
data class ScreenLayout(
    val screenW: Int,
    val screenH: Int,
    val isPortrait: Boolean,
    val gameRect: RectF,       // Exact 4:3 (or auto-fitted widescreen up to 21:9) viewport
    val bezelOuterRect: RectF, // Outer CRT plastic/metal frame around gameRect
    val marqueeRect: RectF,    // Portrait top arcade marquee area (empty in landscape)
    val deckRect: RectF,       // Portrait bottom control deck area (empty in landscape)
    val rightSideRect: RectF,  // Landscape right panel strictly outside bezelOuterRect
    val logicalWidth: Int,     // Logical arcade width (320 in 4:3, up to 560 in 21:9)
    val renderScale: Int       // Internal vertical/horizontal Hi-Res multiplier (1, 2, or 3)
)

object ViewportLayout {

    fun compute(
        screenW: Int,
        screenH: Int,
        density: Float,
        bezelStyle: BezelStyle,
        integerScaling: Boolean,
        topInsetPx: Int = 0,
        widescreen: Boolean = false,
        hiRes: Boolean = true,
        fpsMode: FpsMode = FpsMode.AUTO
    ): ScreenLayout {
        val w = max(1, screenW)
        val h = max(1, screenH)
        val isPortrait = h > w
        val useWs = widescreen && !isPortrait

        val frameThick = when (bezelStyle) {
            BezelStyle.DELUXE_COCKPIT -> (if (useWs) 10f else 15f) * density
            BezelStyle.ARCADE_CABINET -> (if (useWs) 10f else 14f) * density
            BezelStyle.MINIMAL_CRT -> (if (useWs) 8f else 11f) * density
            BezelStyle.OFF -> 0f
        }

        if (isPortrait) {
            val safeTop = max(topInsetPx.toFloat(), 28f * density)
            val marqueeH = when (bezelStyle) {
                BezelStyle.DELUXE_COCKPIT -> (h * 0.10f).coerceIn(60f * density, 98f * density)
                BezelStyle.ARCADE_CABINET -> (h * 0.095f).coerceIn(58f * density, 94f * density)
                BezelStyle.MINIMAL_CRT -> 14f * density
                BezelStyle.OFF -> 8f * density
            }
            val marqueeRect = RectF(0f, safeTop, w.toFloat(), safeTop + marqueeH)

            val availW = (w - frameThick * 2f).coerceAtLeast(160f)
            val maxGameH = (h - marqueeRect.bottom - frameThick * 2f) * 0.60f

            val gw: Float
            val gh: Float
            if (integerScaling) {
                val scale = max(1, min((availW / 320f).toInt(), (maxGameH / 224f).toInt()))
                gw = (320 * scale).toFloat()
                gh = (224 * scale).toFloat()
            } else {
                if (availW * 3f > maxGameH * 4f) {
                    gh = maxGameH
                    gw = gh * (4f / 3f)
                } else {
                    gw = availW
                    gh = gw * (3f / 4f)
                }
            }

            val gx = ((w - gw) * 0.5f).roundToInt().toFloat()
            val gy = (marqueeRect.bottom + frameThick + 4f * density).roundToInt().toFloat()
            val gameRect = RectF(gx, gy, gx + gw.roundToInt(), gy + gh.roundToInt())
            val bezelOuterRect = RectF(
                (gameRect.left - frameThick).coerceAtLeast(0f),
                (gameRect.top - frameThick).coerceAtLeast(0f),
                (gameRect.right + frameThick).coerceAtMost(w.toFloat()),
                (gameRect.bottom + frameThick).coerceAtMost(h.toFloat())
            )
            val deckRect = RectF(0f, bezelOuterRect.bottom, w.toFloat(), h.toFloat())
            val renderScale = if (!hiRes) 1 else if (gameRect.height() >= 760f && fpsMode == FpsMode.FPS_60) 3 else 2
            return ScreenLayout(w, h, true, gameRect, bezelOuterRect, marqueeRect, deckRect, RectF(), 320, renderScale)
        } else if (useWs) {
            // Landscape auto-widescreen: fit cleanly outside the non-overlapping right button strip
            val minSideStrip = 68f * density
            val availW = (w - minSideStrip - frameThick * 2f).coerceAtLeast(160f)
            val availH = (h - frameThick * 2f).coerceAtLeast(120f)
            val ar = (availW / availH).coerceIn(4f / 3f, 21f / 9f)
            val logicalW = (((320f * (ar / (4f / 3f))) / 2f).roundToInt() * 2).coerceIn(320, 560)

            val fitAr = (logicalW.toFloat() / 320f) * (4f / 3f)
            val gw: Float
            val gh: Float
            if (availW > availH * fitAr) {
                gh = availH
                gw = gh * fitAr
            } else {
                gw = availW
                gh = gw / fitAr
            }

            val maxLeft = (w - minSideStrip - frameThick - gw).coerceAtLeast(frameThick)
            val gx = ((frameThick + maxLeft) * 0.5f).roundToInt().toFloat()
            val gy = ((h - gh) * 0.5f).roundToInt().toFloat()
            val gameRect = RectF(gx, gy, gx + gw.roundToInt(), gy + gh.roundToInt())
            val bezelOuterRect = RectF(
                (gameRect.left - frameThick).coerceAtLeast(0f),
                (gameRect.top - frameThick).coerceAtLeast(0f),
                (gameRect.right + frameThick).coerceAtMost(w.toFloat()),
                (gameRect.bottom + frameThick).coerceAtMost(h.toFloat())
            )
            val rightSideRect = RectF(bezelOuterRect.right, 0f, w.toFloat(), h.toFloat())
            val renderScale = if (!hiRes) 1 else if (gameRect.height() >= 760f && fpsMode == FpsMode.FPS_60) 3 else 2
            return ScreenLayout(w, h, false, gameRect, bezelOuterRect, RectF(), RectF(), rightSideRect, logicalW, renderScale)
        } else {
            // Classic 4:3 Landscape: guarantee at least minSideStrip on the right (zero overlap)
            val minSideStrip = 74f * density
            val fullAvailW = (w - frameThick * 2f).coerceAtLeast(160f)
            val fullAvailH = (h - frameThick * 2f).coerceAtLeast(120f)

            fun fitSize(aw: Float, ah: Float): Pair<Float, Float> {
                return if (integerScaling) {
                    val scale = max(1, min((aw / 320f).toInt(), (ah / 224f).toInt()))
                    (320 * scale).toFloat() to (224 * scale).toFloat()
                } else {
                    if (aw * 3f > ah * 4f) (ah * (4f / 3f)) to ah
                    else aw to (aw * (3f / 4f))
                }
            }

            var (gw, gh) = fitSize(fullAvailW, fullAvailH)
            var gx = ((w - gw) * 0.5f).roundToInt().toFloat()
            var gy = ((h - gh) * 0.5f).roundToInt().toFloat()

            if (w - (gx + gw + frameThick) < minSideStrip) {
                val safeAvailW = (w - frameThick * 2f - minSideStrip).coerceAtLeast(160f)
                val fitted = fitSize(safeAvailW, fullAvailH)
                gw = fitted.first
                gh = fitted.second
                val maxLeft = (w - minSideStrip - frameThick - gw).coerceAtLeast(frameThick)
                gx = min(((w - gw) * 0.5f), maxLeft).roundToInt().toFloat()
                gy = ((h - gh) * 0.5f).roundToInt().toFloat()
            }

            val gameRect = RectF(gx, gy, gx + gw.roundToInt(), gy + gh.roundToInt())
            val bezelOuterRect = RectF(
                (gameRect.left - frameThick).coerceAtLeast(0f),
                (gameRect.top - frameThick).coerceAtLeast(0f),
                (gameRect.right + frameThick).coerceAtMost(w.toFloat()),
                (gameRect.bottom + frameThick).coerceAtMost(h.toFloat())
            )
            val rightSideRect = RectF(bezelOuterRect.right, 0f, w.toFloat(), h.toFloat())
            val renderScale = if (!hiRes) 1 else if (gameRect.height() >= 760f && fpsMode == FpsMode.FPS_60) 3 else 2
            return ScreenLayout(w, h, false, gameRect, bezelOuterRect, RectF(), RectF(), rightSideRect, 320, renderScale)
        }
    }
}
