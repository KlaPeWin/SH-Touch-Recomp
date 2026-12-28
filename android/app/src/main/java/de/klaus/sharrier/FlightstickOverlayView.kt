package de.klaus.sharrier

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.view.MotionEvent
import android.view.View
import kotlin.math.hypot
import kotlin.math.roundToInt

/**
 * Multi-touch analog overlay feeding Space Harrier's verified ADC range:
 *   - ADC0 (X): 0xE0 = LEFT, 0x80 = CENTER, 0x20 = RIGHT
 *   - ADC1 (Y): 0x60 = BOTTOM (ground), 0x80 = CENTER, 0xA0 = TOP (sky)
 *
 * UI rules:
 *   - Virtual buttons (COIN, START, KONFIG) NEVER overlap gameRect (strictly placed in
 *     deckRect in Portrait or rightSideRect in Landscape).
 *   - Default FireMode.TOUCH_AUTO fires automatically at 15 Hz whenever the player touches/drags
 *     (and stops on release), so no FIRE/AUTO button clutters the screen unless MANUAL mode is chosen.
 */
class FlightstickOverlayView(
    context: Context,
    private val settings: SettingsStore,
    private val onSettingsRequested: () -> Unit
) : View(context) {

    @Volatile
    private var stickX: Int = 0x80

    @Volatile
    private var stickY: Int = 0x7A

    @Volatile
    private var buttonsMask: Int = 0

    // Normalized target position: pilotX in [-1 (left)..+1 (right)], pilotY in [-1 (top)..+1 (bottom)]
    private var pilotX: Float = 0f
    private var pilotY: Float = 0.2f

    private var stickPointerId: Int = MotionEvent.INVALID_POINTER_ID
    private var stickOriginX: Float = 0f
    private var stickOriginY: Float = 0f
    private var stickCurX: Float = 0f
    private var stickCurY: Float = 0f
    private var lastDragX: Float = 0f
    private var lastDragY: Float = 0f
    private var stickActive: Boolean = false

    private val firePointerIds = mutableSetOf<Int>()
    private var coinDown = false
    private var startDown = false
    private var coinPulseUntilMs = 0L
    private var startPulseUntilMs = 0L
    private var autoFirePhase = 0

    private var layout: ScreenLayout? = null
    private val fireRect = RectF()
    private val coinRect = RectF()
    private val startRect = RectF()
    private val settingsRect = RectF()

    @Volatile
    var hideButtonsForController: Boolean = false
        set(value) {
            if (field != value) {
                field = value
                if (!value) touchWakeUntilMs = 0L
                postInvalidate()
            }
        }

    var onTouchActivity: (() -> Unit)? = null

    @Volatile
    private var touchWakeUntilMs: Long = 0L

    fun suppressTouchWake() {
        if (touchWakeUntilMs != 0L) {
            touchWakeUntilMs = 0L
            postInvalidate()
        }
    }

    private fun shouldDrawButtons(): Boolean {
        return !hideButtonsForController || System.currentTimeMillis() < touchWakeUntilMs
    }

    private val ringPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 5f
    }
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
    }
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textAlign = Paint.Align.CENTER
        isFakeBoldText = true
    }

    init {
        updateAdcFromPilot()
    }

    fun updateLayout(newLayout: ScreenLayout) {
        layout = newLayout
        recomputeButtonRects()
        invalidate()
    }

    private var coinPointerId: Int = MotionEvent.INVALID_POINTER_ID
    private var startPointerId: Int = MotionEvent.INVALID_POINTER_ID

    /** Releases every latched touch state (sticks, fire, coin, start). Called when the menu opens/closes. */
    fun releaseAll() {
        stickPointerId = MotionEvent.INVALID_POINTER_ID
        coinPointerId = MotionEvent.INVALID_POINTER_ID
        startPointerId = MotionEvent.INVALID_POINTER_ID
        stickActive = false
        coinDown = false
        startDown = false
        firePointerIds.clear()
        if (settings.controlMode == ControlMode.VIRTUAL_STICK) {
            pilotX = 0f
            pilotY = 0f
            updateAdcFromPilot()
        }
        postInvalidate()
    }

    override fun onWindowFocusChanged(hasWindowFocus: Boolean) {
        super.onWindowFocusChanged(hasWindowFocus)
        if (!hasWindowFocus) releaseAll()
    }

    fun resetPilotPosition() {
        pilotX = 0f
        pilotY = 0.2f
        stickPointerId = MotionEvent.INVALID_POINTER_ID
        stickActive = false
        autoFirePhase = 0
        updateAdcFromPilot()
        invalidate()
    }

    private fun updateAdcFromPilot() {
        stickX = (128f - pilotX * 96f).roundToInt().coerceIn(0x20, 0xE0)
        stickY = (128f - pilotY * 32f).roundToInt().coerceIn(0x60, 0xA0)
    }

    private fun playfieldRect(): RectF {
        layout?.gameRect?.let {
            if (it.width() > 1f && it.height() > 1f) return it
        }
        val w = width.coerceAtLeast(1).toFloat()
        val h = height.coerceAtLeast(1).toFloat()
        val vw: Float
        val vh: Float
        if (w * 3f > h * 4f) {
            vh = h
            vw = vh * (4f / 3f)
        } else {
            vw = w
            vh = vw * (3f / 4f)
        }
        val vx = (w - vw) * 0.5f
        val vy = (h - vh) * 0.5f
        return RectF(vx, vy, vx + vw, vy + vh)
    }

    private fun recomputeButtonRects() {
        val l = layout ?: return
        val dp = resources.displayMetrics.density
        fireRect.setEmpty()

        if (l.isPortrait) {
            // 3 clean pills centered inside deckRect (guaranteed below bezelOuterRect!)
            // On DELUXE_COCKPIT leave top 38dp clear for the round analog gauges!
            val deck = l.deckRect
            val barH = 34f * dp
            val topOffset = if (settings.bezelStyle == BezelStyle.DELUXE_COCKPIT) 44f * dp else 10f * dp
            val barY = deck.top + topOffset
            val gap = 10f * dp
            val btnW = ((deck.width() - 32f * dp - gap * 2f) / 3f).coerceIn(68f * dp, 108f * dp)
            val totalW = btnW * 3f + gap * 2f
            val startX = deck.centerX() - totalW * 0.5f
            coinRect.set(startX, barY, startX + btnW, barY + barH)
            startRect.set(coinRect.right + gap, barY, coinRect.right + gap + btnW, barY + barH)
            settingsRect.set(startRect.right + gap, barY, startRect.right + gap + btnW, barY + barH)

            if (settings.fireMode == FireMode.MANUAL) {
                val fireR = 46f * dp
                val fx = deck.right - 22f * dp - fireR
                val fy = (deck.bottom - 52f * dp - fireR).coerceAtLeast(barY + barH + 16f * dp + fireR)
                fireRect.set(fx - fireR, fy - fireR, fx + fireR, fy + fireR)
            }
        } else {
            // Strictly inside rightSideRect (guaranteed right of bezelOuterRect!)
            // When centered in controller mode (narrow side strip), place top-right fallback pills
            // strictly for temporary touch-wake visibility so MENU stays reachable.
            val side = l.rightSideRect
            val sideW = side.width()
            val gap = 10f * dp
            val btnH = 34f * dp
            val topY = 14f * dp
            if (sideW < 54f * dp) {
                val btnW = 64f * dp
                val bx = l.screenW - 14f * dp - btnW
                settingsRect.set(bx, topY, bx + btnW, topY + btnH)
                startRect.set(bx, settingsRect.bottom + gap, bx + btnW, settingsRect.bottom + gap + btnH)
                coinRect.set(bx, startRect.bottom + gap, bx + btnW, startRect.bottom + gap + btnH)
                if (settings.fireMode == FireMode.MANUAL) {
                    val fireR = 38f * dp
                    val fx = l.screenW - 20f * dp - fireR
                    val fy = (l.screenH - 20f * dp - fireR).coerceAtLeast(coinRect.bottom + 18f * dp + fireR)
                    fireRect.set(fx - fireR, fy - fireR, fx + fireR, fy + fireR)
                }
            } else {
                val btnW = (sideW - 14f * dp).coerceIn(50f * dp, 76f * dp)
                val bx = (side.left + (sideW - btnW) * 0.5f).coerceAtLeast(l.bezelOuterRect.right + 4f * dp)
                settingsRect.set(bx, topY, bx + btnW, topY + btnH)
                startRect.set(bx, settingsRect.bottom + gap, bx + btnW, settingsRect.bottom + gap + btnH)
                coinRect.set(bx, startRect.bottom + gap, bx + btnW, startRect.bottom + gap + btnH)

                if (settings.fireMode == FireMode.MANUAL) {
                    val fireR = ((sideW - 16f * dp) * 0.5f).coerceIn(28f * dp, 46f * dp)
                    val fx = side.centerX()
                    val fy = (side.bottom - 20f * dp - fireR).coerceAtLeast(coinRect.bottom + 18f * dp + fireR)
                    fireRect.set(fx - fireR, fy - fireR, fx + fireR, fy + fireR)
                }
            }
        }
    }

    fun sampleInput(): Triple<Int, Int, Int> {
        val now = System.currentTimeMillis()
        var mask = 0
        val manualFire = firePointerIds.isNotEmpty()
        val autoActive = when (settings.fireMode) {
            FireMode.TOUCH_AUTO -> stickActive
            FireMode.ALWAYS_AUTO -> true
            FireMode.MANUAL -> false
        }
        if (manualFire) {
            mask = mask or NativeBridge.BTN_FIRE
        } else if (autoActive) {
            // 2 frames ON / 2 frames OFF (15 Hz) cleanly retriggers Space Harrier's edge fire check
            if ((autoFirePhase++ and 3) < 2) mask = mask or NativeBridge.BTN_FIRE
        }
        if (coinDown || now < coinPulseUntilMs) mask = mask or NativeBridge.BTN_COIN1
        if (startDown || now < startPulseUntilMs) mask = mask or NativeBridge.BTN_START
        buttonsMask = mask
        return Triple(stickX, stickY, mask)
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        recomputeButtonRects()
    }

    private fun applyRelativeDrag(px: Float, py: Float) {
        val dx = px - lastDragX
        val dy = py - lastDragY
        lastDragX = px
        lastDragY = py
        stickCurX = px
        stickCurY = py

        val play = playfieldRect()
        val lw = layout?.logicalWidth?.coerceAtLeast(320) ?: 320
        // In widescreen Harrier still moves across the central 4:3 width, so keep 1:1 drag feel identical
        val corePlayW = play.width().coerceAtLeast(1f) * (320f / lw.toFloat())
        val scaleX = (2.0f / (corePlayW * 0.79f)) * settings.sensitivity
        val scaleY = (2.0f / (play.height().coerceAtLeast(1f) * 0.71f)) * settings.sensitivity

        pilotX = (pilotX + dx * scaleX).coerceIn(-1f, 1f)
        val effDy = if (settings.invertY) -dy else dy
        pilotY = (pilotY + effDy * scaleY).coerceIn(-1f, 1f)
        updateAdcFromPilot()
    }

    private fun applyVirtualStick(px: Float, py: Float) {
        val dp = resources.displayMetrics.density
        val maxRadius = (92f * dp) / settings.sensitivity.coerceAtLeast(0.30f)
        val dx = px - stickOriginX
        val dy = py - stickOriginY
        val dist = hypot(dx, dy)
        val dz = settings.deadzone

        var nx = 0f
        var ny = 0f
        if (dist > 0.001f) {
            val rawMag = (dist / maxRadius).coerceIn(0f, 1f)
            if (rawMag > dz) {
                val scaled = ((rawMag - dz) / (1f - dz)).coerceIn(0f, 1f)
                nx = (dx / dist) * scaled
                ny = (dy / dist) * scaled
            }
        }
        pilotX = nx.coerceIn(-1f, 1f)
        pilotY = (if (settings.invertY) -ny else ny).coerceIn(-1f, 1f)
        updateAdcFromPilot()

        val clampDist = minOf(dist, maxRadius)
        if (dist > 0.001f) {
            stickCurX = stickOriginX + (dx / dist) * clampDist
            stickCurY = stickOriginY + (dy / dist) * clampDist
        } else {
            stickCurX = stickOriginX
            stickCurY = stickOriginY
        }
    }

    private fun applyDirectTracking(px: Float, py: Float) {
        val play = playfieldRect()
        val lw = layout?.logicalWidth?.coerceAtLeast(320) ?: 320
        val coreW = play.width().coerceAtLeast(1f) * (320f / lw.toFloat())
        val coreLeft = play.centerX() - coreW * 0.5f
        val nx = ((px - coreLeft) / coreW) * 2f - 1f
        val ny = ((py - play.top) / play.height().coerceAtLeast(1f)) * 2f - 1f
        pilotX = nx.coerceIn(-1f, 1f)
        pilotY = (if (settings.invertY) -ny else ny).coerceIn(-1f, 1f)
        stickCurX = px
        stickCurY = py
        updateAdcFromPilot()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val idx = event.actionIndex
        val pid = event.getPointerId(idx)
        val x = event.getX(idx)
        val y = event.getY(idx)
        val now = System.currentTimeMillis()

        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                onTouchActivity?.invoke()
                val btnsVisible = shouldDrawButtons()
                if (hideButtonsForController) {
                    touchWakeUntilMs = now + 4500L
                    postDelayed({ postInvalidate() }, 4550L)
                    invalidate()
                }
                if (btnsVisible) {
                    when {
                        settingsRect.contains(x, y) -> {
                            onSettingsRequested()
                            return true
                        }
                        coinRect.contains(x, y) -> {
                            coinDown = true
                            coinPointerId = pid
                            coinPulseUntilMs = now + 180L
                            invalidate()
                            return true
                        }
                        startRect.contains(x, y) -> {
                            startDown = true
                            startPointerId = pid
                            startPulseUntilMs = now + 180L
                            resetPilotPosition()
                            return true
                        }
                        !fireRect.isEmpty && isNearFire(x, y) -> {
                            firePointerIds.add(pid)
                            invalidate()
                            return true
                        }
                    }
                }
                if (stickPointerId == MotionEvent.INVALID_POINTER_ID) {
                    stickPointerId = pid
                    stickActive = true
                    autoFirePhase = 0 // immediate shot on frame 0 in TOUCH_AUTO mode
                    stickOriginX = x
                    stickOriginY = y
                    stickCurX = x
                    stickCurY = y
                    lastDragX = x
                    lastDragY = y
                    when (settings.controlMode) {
                        ControlMode.RELATIVE_DRAG -> {
                            // Zero jump on touch-down (exact OsakaFlight.cs behavior)
                        }
                        ControlMode.VIRTUAL_STICK -> applyVirtualStick(x, y)
                        ControlMode.DIRECT_TRACKING -> applyDirectTracking(x, y)
                    }
                    invalidate()
                    return true
                }
            }

            MotionEvent.ACTION_MOVE -> {
                for (p in 0 until event.pointerCount) {
                    val mpid = event.getPointerId(p)
                    if (mpid == stickPointerId) {
                        val curX = event.getX(p)
                        val curY = event.getY(p)
                        when (settings.controlMode) {
                            ControlMode.RELATIVE_DRAG -> applyRelativeDrag(curX, curY)
                            ControlMode.VIRTUAL_STICK -> applyVirtualStick(curX, curY)
                            ControlMode.DIRECT_TRACKING -> applyDirectTracking(curX, curY)
                        }
                        invalidate()
                    }
                }
            }

            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP, MotionEvent.ACTION_CANCEL -> {
                if (pid == stickPointerId || event.actionMasked == MotionEvent.ACTION_CANCEL) {
                    stickPointerId = MotionEvent.INVALID_POINTER_ID
                    stickActive = false
                    if (settings.controlMode == ControlMode.VIRTUAL_STICK) {
                        pilotX = 0f
                        pilotY = 0f
                        updateAdcFromPilot()
                    }
                }
                firePointerIds.remove(pid)
                if (pid == coinPointerId) {
                    coinDown = false
                    coinPointerId = MotionEvent.INVALID_POINTER_ID
                }
                if (pid == startPointerId) {
                    startDown = false
                    startPointerId = MotionEvent.INVALID_POINTER_ID
                }
                if (event.actionMasked == MotionEvent.ACTION_CANCEL ||
                    event.actionMasked == MotionEvent.ACTION_UP) {
                    // Last finger gone or gesture cancelled: nothing may stay latched
                    releaseAll()
                }
                invalidate()
            }
        }
        return true
    }

    private fun isNearFire(x: Float, y: Float): Boolean {
        val r = fireRect.width() * 0.62f
        return hypot(x - fireRect.centerX(), y - fireRect.centerY()) <= r
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val alpha = (settings.overlayOpacity * 255f).toInt().coerceIn(40, 255)
        val dp = resources.displayMetrics.density

        when (settings.controlMode) {
            ControlMode.RELATIVE_DRAG -> {
                if (stickActive) {
                    fillPaint.color = Color.argb(alpha / 6, 110, 220, 255)
                    canvas.drawCircle(stickCurX, stickCurY, 20f * dp, fillPaint)
                    ringPaint.strokeWidth = 2.5f * dp * 0.6f
                    ringPaint.color = Color.argb((alpha * 0.65f).toInt(), 110, 220, 255)
                    canvas.drawCircle(stickCurX, stickCurY, 20f * dp, ringPaint)
                    ringPaint.strokeWidth = 5f
                }
            }
            ControlMode.VIRTUAL_STICK -> {
                if (stickActive) {
                    val maxR = (92f * dp) / settings.sensitivity.coerceAtLeast(0.30f)
                    fillPaint.color = Color.argb(alpha / 5, 110, 220, 255)
                    canvas.drawCircle(stickOriginX, stickOriginY, maxR, fillPaint)
                    ringPaint.color = Color.argb((alpha * 0.85f).toInt(), 110, 220, 255)
                    canvas.drawCircle(stickOriginX, stickOriginY, maxR, ringPaint)
                    if (settings.deadzone > 0.01f) {
                        ringPaint.strokeWidth = 2f
                        ringPaint.color = Color.argb(alpha / 2, 255, 255, 255)
                        canvas.drawCircle(stickOriginX, stickOriginY, maxR * settings.deadzone, ringPaint)
                        ringPaint.strokeWidth = 5f
                    }
                    fillPaint.color = Color.argb(alpha, 255, 215, 70)
                    canvas.drawCircle(stickCurX, stickCurY, 24f * dp, fillPaint)
                    ringPaint.color = Color.argb(alpha, 255, 255, 255)
                    canvas.drawCircle(stickCurX, stickCurY, 24f * dp, ringPaint)
                }
            }
            ControlMode.DIRECT_TRACKING -> {
                if (stickActive) {
                    ringPaint.strokeWidth = 3f
                    ringPaint.color = Color.argb((alpha * 0.75f).toInt(), 255, 215, 70)
                    canvas.drawCircle(stickCurX, stickCurY, 18f * dp, ringPaint)
                    ringPaint.strokeWidth = 5f
                }
            }
        }

        // Only 3 clean buttons strictly outside the game image: COIN, START, KONFIG
        // (hidden automatically while a controller is active unless woken by a touch tap)
        if (!shouldDrawButtons()) return
        val isPort = layout?.isPortrait ?: (height > width)
        drawPill(canvas, coinRect, context.getString(R.string.coin), Color.rgb(190, 145, 30), coinDown, alpha, dp)
        drawPill(canvas, startRect, context.getString(R.string.start), Color.rgb(42, 130, 210), startDown, alpha, dp)
        drawPill(canvas, settingsRect, if (isPort) context.getString(R.string.menu) else "⚙", Color.rgb(70, 78, 98), false, alpha, dp)

        // Optional FIRE button ONLY in MANUAL fire mode
        if (!fireRect.isEmpty) {
            val fireActive = firePointerIds.isNotEmpty()
            fillPaint.color = if (fireActive) {
                Color.argb(alpha, 255, 92, 48)
            } else {
                Color.argb((alpha * 0.72f).toInt(), 210, 42, 42)
            }
            canvas.drawCircle(fireRect.centerX(), fireRect.centerY(), fireRect.width() * 0.5f, fillPaint)
            ringPaint.strokeWidth = 3f
            ringPaint.color = Color.argb(alpha, 255, 240, 200)
            canvas.drawCircle(fireRect.centerX(), fireRect.centerY(), fireRect.width() * 0.5f, ringPaint)
            ringPaint.strokeWidth = 5f
            textPaint.textSize = 14f * dp
            textPaint.color = Color.argb(alpha, 255, 255, 255)
            canvas.drawText(context.getString(R.string.fire), fireRect.centerX(), fireRect.centerY() + 5f * dp, textPaint)
        }
    }

    private fun drawPill(
        canvas: Canvas,
        rect: RectF,
        label: String,
        baseColor: Int,
        pressed: Boolean,
        alpha: Int,
        dp: Float
    ) {
        if (rect.isEmpty) return
        val a = if (pressed) alpha else (alpha * 0.80f).toInt()
        val r = if (pressed) (Color.red(baseColor) + 45).coerceAtMost(255) else Color.red(baseColor)
        val g = if (pressed) (Color.green(baseColor) + 45).coerceAtMost(255) else Color.green(baseColor)
        val b = if (pressed) (Color.blue(baseColor) + 45).coerceAtMost(255) else Color.blue(baseColor)
        fillPaint.color = Color.argb(a, r, g, b)
        val rad = rect.height() * 0.5f
        canvas.drawRoundRect(rect, rad, rad, fillPaint)
        ringPaint.strokeWidth = 2f
        ringPaint.color = Color.argb(alpha, 240, 248, 255)
        canvas.drawRoundRect(rect, rad, rad, ringPaint)
        ringPaint.strokeWidth = 5f
        textPaint.textSize = 11.5f * dp
        textPaint.color = Color.argb(alpha, 255, 255, 255)
        if (textPaint.measureText(label) > rect.width() * 0.88f) {
            textPaint.textSize *= rect.width() * 0.88f / textPaint.measureText(label)
        }
        canvas.drawText(label, rect.centerX(), rect.centerY() + 4f * dp, textPaint)
    }
}
