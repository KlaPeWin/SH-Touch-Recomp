package de.klaus.sharrier

import android.content.Context
import android.opengl.GLSurfaceView
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.roundToInt

class GameGlView(
    context: Context,
    private val settings: SettingsStore,
    private val inputProvider: () -> Triple<Int, Int, Int>,
    private val onBgmStateChanged: (Int) -> Unit = {}
) : GLSurfaceView(context), GLSurfaceView.Renderer {

    @Volatile
    var emuActive: Boolean = false

    @Volatile
    private var viewW: Int = 1

    @Volatile
    private var viewH: Int = 1

    @Volatile
    private var currentLayout: ScreenLayout? = null

    @Volatile
    private var lastVideoKey: String = ""

    @Volatile
    private var lastBgmPacked: Int = -1

    private var lastNs: Long = 0L
    private var accNs: Long = 0L
    private val frameNs: Long = 16_666_667L // Exact 60 Hz logic pacing even on 90/120 Hz phones

    init {
        setEGLContextClientVersion(3)
        setRenderer(this)
        renderMode = RENDERMODE_CONTINUOUSLY
    }

    fun updateLayout(layout: ScreenLayout) {
        currentLayout = layout
        lastVideoKey = "" // force native video config sync on GL thread
        pushGlConfig()
    }

    fun updateVideoSettings() {
        lastVideoKey = ""
        pushGlConfig()
    }

    fun resetBgmPoll() {
        lastBgmPacked = -1
    }

    private fun pushVideoConfigIfNeeded() {
        val l = currentLayout ?: return
        val ws = settings.widescreen && l.logicalWidth > 320
        val cull = settings.widescreenCullingFix
        val key = "${l.logicalWidth}x${l.renderScale}_${ws}_${cull}"
        if (key != lastVideoKey) {
            lastVideoKey = key
            NativeBridge.nativeSetVideoConfig(l.logicalWidth, l.renderScale, ws, cull)
        }
    }

    private fun pushGlConfig() {
        val l = currentLayout
        val w = viewW.coerceAtLeast(1)
        val h = viewH.coerceAtLeast(1)
        if (l != null) {
            val g = l.gameRect
            val b = l.bezelOuterRect
            NativeBridge.nativeGlSetConfig(
                w, h,
                g.left.roundToInt(), g.top.roundToInt(), g.width().roundToInt(), g.height().roundToInt(),
                b.left.roundToInt(), b.top.roundToInt(), b.width().roundToInt(), b.height().roundToInt(),
                settings.nearestFilter,
                settings.crtShader.id,
                settings.bezelStyle != BezelStyle.OFF
            )
        } else {
            val gw: Int
            val gh: Int
            if (w * 3 > h * 4) {
                gh = h
                gw = (h * 4) / 3
            } else {
                gw = w
                gh = (w * 3) / 4
            }
            val gx = (w - gw) / 2
            val gy = (h - gh) / 2
            NativeBridge.nativeGlSetConfig(
                w, h, gx, gy, gw, gh, gx, gy, gw, gh,
                settings.nearestFilter,
                settings.crtShader.id,
                false
            )
        }
    }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        NativeBridge.nativeGlInit()
        lastNs = System.nanoTime()
        accNs = 0L
        lastVideoKey = ""
        pushGlConfig()
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        viewW = width
        viewH = height
        pushGlConfig()
    }

    override fun onDrawFrame(gl: GL10?) {
        val now = System.nanoTime()
        if (lastNs == 0L) lastNs = now
        val delta = (now - lastNs).coerceIn(0L, 100_000_000L)
        lastNs = now

        if (emuActive) {
            pushVideoConfigIfNeeded()
            accNs += delta
            val useInterp = (settings.fpsMode != FpsMode.FPS_60)
            var steps = 0
            while (accNs >= frameNs && steps < 2) {
                val (sx, sy, mask) = inputProvider()
                val nextAcc = accNs - frameNs
                // Render only on the final step when interpolation is off; when interpolation is on,
                // render strictly once after the loop via nativeRenderInterpolated(alpha).
                val shouldRender = !useInterp && (steps == 1 || nextAcc < frameNs)
                NativeBridge.nativeStepFrame(sx, sy, mask, shouldRender)
                accNs = nextAcc
                steps++
            }
            if (accNs > frameNs * 2) accNs = 0L

            if (useInterp) {
                val alpha = (accNs.toFloat() / frameNs.toFloat()).coerceIn(0f, 1f)
                NativeBridge.nativeRenderInterpolated(alpha)
            }

            val bgmPacked = NativeBridge.nativePollBgmState()
            if (bgmPacked != lastBgmPacked) {
                lastBgmPacked = bgmPacked
                val bgmState = bgmPacked and 0xFF
                post { onBgmStateChanged(bgmState) }
            }
        }

        pushGlConfig()
        NativeBridge.nativeGlRender()
    }
}
