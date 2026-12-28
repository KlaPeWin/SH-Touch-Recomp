package de.klaus.sharrier

import android.content.pm.ActivityInfo
import android.graphics.Color
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.view.Gravity
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.Surface
import android.view.View
import android.view.WindowManager
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.activity.OnBackPressedCallback
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import java.io.File
import kotlin.math.abs

class MainActivity : AppCompatActivity() {

    private lateinit var settings: SettingsStore
    private lateinit var root: FrameLayout
    private lateinit var glView: GameGlView
    private lateinit var bezelView: BezelView
    private lateinit var overlay: FlightstickOverlayView
    private lateinit var gamepad: GamepadInputManager
    private lateinit var romPrompt: LinearLayout
    private lateinit var statusText: TextView
    private lateinit var pauseMenuPage: PauseMenuPage

    private val audioEngine = AudioEngine()
    private val customBgmPlayer by lazy { CustomBgmPlayer(this) }
    private val romFile: File get() = File(filesDir, "sharrier.zip")
    private val saveDir: File get() = File(filesDir, "savestates").apply { mkdirs() }
    private var topCutoutPx: Int = 0
    private var isMenuPaused: Boolean = false
    private var lastBgmState: Int = 0
    private var pendingBgmSlot: BgmSlot = BgmSlot.MAIN
    @Volatile
    private var activeSourceIsGamepad: Boolean = false

    private val romPicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) {
            importAndStartRom(uri)
        }
    }

    private val bgmPicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) {
            importCustomBgm(pendingBgmSlot, uri)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window.attributes.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }

        settings = SettingsStore(this)
        gamepad = GamepadInputManager(
            context = this,
            settings = settings,
            onConnectionChanged = { _, _ ->
                runOnUiThread {
                    if (::overlay.isInitialized) refreshLayout()
                    if (::pauseMenuPage.isInitialized) pauseMenuPage.refreshControllerStatus()
                }
            },
            onPauseMenuToggle = {
                runOnUiThread {
                    if (!::pauseMenuPage.isInitialized) return@runOnUiThread
                    if (pauseMenuPage.isOpen) {
                        pauseMenuPage.close(true)
                    } else if (::romPrompt.isInitialized && romPrompt.visibility != View.VISIBLE) {
                        openPauseMenu()
                    }
                }
            },
            onGamepadActivity = {
                activeSourceIsGamepad = true
                if (::overlay.isInitialized) overlay.suppressTouchWake()
            },
            onAutoFireToggled = { enabled ->
                runOnUiThread {
                    Toast.makeText(
                        this,
                        if (enabled) R.string.controller_autofire_on else R.string.controller_autofire_off,
                        Toast.LENGTH_SHORT
                    ).show()
                }
            }
        )
        gamepad.register()
        applyOrientation()
        hideSystemBars()

        root = FrameLayout(this).apply { setBackgroundColor(Color.BLACK) }

        glView = GameGlView(
            context = this,
            settings = settings,
            inputProvider = {
                if (settings.controllerEnabled && activeSourceIsGamepad) {
                    gamepad.sampleInput(NativeBridge.nativeIsInGame())
                } else {
                    val (sx, sy, mask) = overlay.sampleInput()
                    Triple(sx, sy, mask or gamepad.passiveCoinStartMask())
                }
            },
            onBgmStateChanged = { state ->
                lastBgmState = state
                val active = !isMenuPaused && !pauseMenuPage.isOpen && romPrompt.visibility != View.VISIBLE
                customBgmPlayer.updateForGameState(state, settings.customBgmMode, active)
            }
        )
        bezelView = BezelView(this)
        overlay = FlightstickOverlayView(this, settings) { openPauseMenu() }.apply {
            onTouchActivity = { activeSourceIsGamepad = false }
        }

        root.addView(glView, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT
        ))
        root.addView(bezelView, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT
        ))
        root.addView(overlay, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT
        ))

        romPrompt = buildByorPrompt()
        root.addView(romPrompt, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT
        ))

        pauseMenuPage = PauseMenuPage(
            context = this,
            settings = settings,
            saveDir = saveDir,
            onResumeRequested = { applied ->
                if (applied) {
                    applyOrientation()
                    refreshLayout()
                    glView.updateVideoSettings()
                }
                resumeGameFromMenu()
            },
            onResetRequested = {
                lastBgmState = 0
                customBgmPlayer.stopAndReset()
                glView.resetBgmPoll()
                NativeBridge.nativeReset()
                overlay.resetPilotPosition()
                gamepad.resetPilotPosition()
                Toast.makeText(this, R.string.reset_done, Toast.LENGTH_SHORT).show()
            },
            onSwitchRomRequested = {
                romPicker.launch(arrayOf("application/zip", "application/octet-stream", "*/*"))
            },
            onOpacityChanged = {
                overlay.invalidate()
            },
            hasCustomBgm = { slot -> customBgmPlayer.hasTrack(slot) },
            onPickCustomBgmRequested = { slot ->
                pendingBgmSlot = slot
                bgmPicker.launch(arrayOf("audio/*"))
            },
            onClearCustomBgmRequested = { slot ->
                customBgmPlayer.clearTrack(slot)
                settings.setCustomBgmName(slot, "")
                if (customBgmPlayer.slotsMask() == 0) {
                    settings.customBgmMode = CustomBgmMode.OFF
                }
                pushAudioConfig()
                glView.resetBgmPoll()
                pauseMenuPage.refreshCustomBgmUi()
                Toast.makeText(this, R.string.custom_bgm_removed, Toast.LENGTH_SHORT).show()
            },
            onAudioChanged = {
                pushAudioConfig()
            },
            getControllerStatus = {
                if (gamepad.isConnected) {
                    getString(R.string.controller_connected, gamepad.connectedDeviceName)
                } else {
                    getString(R.string.controller_disconnected)
                }
            }
        )
        root.addView(pauseMenuPage.rootView, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT
        ))

        ViewCompat.setOnApplyWindowInsetsListener(root) { _, insets ->
            val cut = insets.getInsets(WindowInsetsCompat.Type.displayCutout())
            val sys = insets.getInsets(WindowInsetsCompat.Type.systemBars())
            pauseMenuPage.applyInsets(
                maxOf(cut.left, sys.left),
                maxOf(cut.top, sys.top),
                maxOf(cut.right, sys.right),
                maxOf(cut.bottom, sys.bottom)
            )
            if (cut.top != topCutoutPx) {
                topCutoutPx = cut.top
                refreshLayout()
            }
            insets
        }
        root.addOnLayoutChangeListener { _, left, top, right, bottom, oldL, oldT, oldR, oldB ->
            if ((right - left) != (oldR - oldL) || (bottom - top) != (oldB - oldT)) {
                refreshLayout()
            }
        }

        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                if (pauseMenuPage.isOpen) {
                    pauseMenuPage.close(true)
                } else {
                    isEnabled = false
                    onBackPressedDispatcher.onBackPressed()
                    isEnabled = true
                }
            }
        })

        setContentView(root)
        applyRefreshRate()

        if (romFile.exists()) {
            loadRomBytes(romFile.readBytes())
        } else {
            showPrompt(getString(R.string.rom_prompt))
        }
    }

    private fun openPauseMenu() {
        if (pauseMenuPage.isOpen) return
        overlay.releaseAll()
        gamepad.releaseAll()
        isMenuPaused = true
        glView.emuActive = false
        audioEngine.stop()
        customBgmPlayer.pauseForUi()
        pauseMenuPage.open()
    }

    private fun resumeGameFromMenu() {
        overlay.releaseAll()
        gamepad.releaseAll()
        isMenuPaused = false
        if (romPrompt.visibility != View.VISIBLE) {
            pushAudioConfig()
            glView.resetBgmPoll()
            lastBgmState = NativeBridge.nativePollBgmState() and 0xFF
            glView.emuActive = true
            audioEngine.start()
            customBgmPlayer.updateForGameState(lastBgmState, settings.customBgmMode, true)
        }
        applyRefreshRate()
        hideSystemBars()
    }

    private fun pushAudioConfig() {
        val mask = customBgmPlayer.slotsMask()
        val effectiveMode = if (mask != 0) settings.customBgmMode else CustomBgmMode.OFF
        NativeBridge.nativeSetAudioConfig(
            settings.volMaster,
            settings.volFm,
            settings.volSsg,
            settings.volPcm,
            effectiveMode.id,
            mask
        )
        customBgmPlayer.setVolume(settings.volMaster * settings.volCustomBgm)
    }

    private fun importCustomBgm(slot: BgmSlot, uri: Uri) {
        customBgmPlayer.importFromUri(this, slot, uri).onSuccess { displayName ->
            settings.setCustomBgmName(slot, displayName)
            if (settings.customBgmMode == CustomBgmMode.OFF) {
                settings.customBgmMode = CustomBgmMode.MAIN_THEME
            }
            pushAudioConfig()
            glView.resetBgmPoll()
            pauseMenuPage.refreshCustomBgmUi()
            Toast.makeText(this, getString(R.string.custom_bgm_saved, displayName), Toast.LENGTH_SHORT).show()
        }.onFailure { err ->
            Toast.makeText(this, getString(R.string.custom_bgm_error, err.message.orEmpty()), Toast.LENGTH_LONG).show()
        }
    }

    private fun applyOrientation() {
        requestedOrientation = when (settings.orientationMode) {
            OrientationMode.AUTO -> ActivityInfo.SCREEN_ORIENTATION_FULL_SENSOR
            OrientationMode.PORTRAIT -> ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT
            OrientationMode.LANDSCAPE -> ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
        }
    }

    private fun applyRefreshRate() {
        val targetHz = settings.fpsMode.targetHz
        runCatching {
            val disp = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) display else @Suppress("DEPRECATION") windowManager.defaultDisplay
            if (disp != null) {
                val curMode = disp.mode
                val sameRes = disp.supportedModes.filter {
                    it.physicalWidth == curMode.physicalWidth && it.physicalHeight == curMode.physicalHeight
                }.ifEmpty { disp.supportedModes.toList() }
                val best = if (targetHz == 0) {
                    sameRes.maxByOrNull { it.refreshRate }
                } else {
                    sameRes.minByOrNull { abs(it.refreshRate - targetHz.toFloat()) }
                }
                if (best != null) {
                    val lp = window.attributes
                    lp.preferredDisplayModeId = best.modeId
                    lp.preferredRefreshRate = best.refreshRate
                    window.attributes = lp
                }
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    val s = glView.holder.surface
                    if (s != null && s.isValid) {
                        val desired = if (targetHz == 0) (best?.refreshRate ?: 0f) else targetHz.toFloat()
                        s.setFrameRate(desired, Surface.FRAME_RATE_COMPATIBILITY_DEFAULT)
                    }
                }
            }
        }
    }

    private fun refreshLayout() {
        val w = root.width
        val h = root.height
        if (w <= 0 || h <= 0) return
        val hideStrip = settings.controllerEnabled && settings.hideTouchOnController && gamepad.isConnected
        val layout = ViewportLayout.compute(
            w, h, resources.displayMetrics.density,
            settings.bezelStyle, settings.integerScaling, topCutoutPx,
            settings.widescreen, settings.hiRes, settings.fpsMode,
            hideStrip
        )
        overlay.hideButtonsForController = hideStrip
        bezelView.update(layout, settings.bezelStyle, settings.crtShader, settings.fireMode)
        overlay.updateLayout(layout)
        glView.updateLayout(layout)
        applyRefreshRate()
    }

    private fun buildByorPrompt(): LinearLayout {
        val dp = resources.displayMetrics.density
        val pad = (28 * dp).toInt()
        return LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            setBackgroundColor(Color.argb(235, 10, 14, 26))
            setPadding(pad, pad, pad, pad)

            addView(TextView(context).apply {
                setText(R.string.app_name)
                textSize = 24f
                setTextColor(Color.rgb(255, 215, 70))
                gravity = Gravity.CENTER
            })

            statusText = TextView(context).apply {
                text = ""
                textSize = 14f
                setTextColor(Color.rgb(215, 225, 240))
                gravity = Gravity.CENTER
                setPadding(0, (14 * dp).toInt(), 0, (18 * dp).toInt())
            }
            addView(statusText)

            addView(Button(context).apply {
                text = getString(R.string.choose_rom)
                setBackgroundColor(Color.rgb(35, 130, 220))
                setTextColor(Color.WHITE)
                setOnClickListener {
                    romPicker.launch(arrayOf("application/zip", "application/octet-stream", "*/*"))
                }
            })
        }
    }

    private fun showPrompt(msg: String) {
        glView.emuActive = false
        audioEngine.stop()
        statusText.text = msg
        romPrompt.visibility = View.VISIBLE
        bezelView.visibility = View.GONE
        overlay.visibility = View.GONE
    }

    private fun showRomError(err: String) {
        showPrompt(when (err) {
            "EMPTY" -> getString(R.string.empty_rom)
            "INIT" -> getString(R.string.init_failed)
            else -> getString(R.string.invalid_rom, err)
        })
    }

    private fun importAndStartRom(uri: Uri) {
        runCatching {
            val bytes = contentResolver.openInputStream(uri)?.use { it.readBytes() }
                ?: error(getString(R.string.read_failed))
            val err = NativeBridge.nativeInit(bytes)
            if (err.isNotEmpty()) {
                showRomError(err)
                return
            }
            romFile.writeBytes(bytes)
            startGame()
        }.onFailure {
            showPrompt(getString(R.string.load_error, it.message.orEmpty()))
        }
    }

    private fun loadRomBytes(bytes: ByteArray) {
        val err = NativeBridge.nativeInit(bytes)
        if (err.isNotEmpty()) {
            showRomError(err)
        } else {
            startGame()
        }
    }

    private fun startGame() {
        isMenuPaused = false
        lastBgmState = 0
        romPrompt.visibility = View.GONE
        overlay.visibility = View.VISIBLE
        refreshLayout()
        pushAudioConfig()
        glView.resetBgmPoll()
        glView.emuActive = true
        audioEngine.start()
        applyRefreshRate()
        hideSystemBars()
    }

    private fun hideSystemBars() {
        WindowCompat.setDecorFitsSystemWindows(window, false)
        WindowInsetsControllerCompat(window, window.decorView).let { ctrl ->
            ctrl.hide(WindowInsetsCompat.Type.systemBars())
            ctrl.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    override fun onResume() {
        super.onResume()
        glView.onResume()
        applyRefreshRate()
        if (!isMenuPaused && !pauseMenuPage.isOpen && romPrompt.visibility != View.VISIBLE) {
            pushAudioConfig()
            lastBgmState = NativeBridge.nativePollBgmState() and 0xFF
            glView.emuActive = true
            audioEngine.start()
            customBgmPlayer.updateForGameState(lastBgmState, settings.customBgmMode, true)
        }
        hideSystemBars()
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (::settings.isInitialized && ::gamepad.isInitialized && ::pauseMenuPage.isInitialized && ::romPrompt.isInitialized) {
            if (pauseMenuPage.isOpen) {
                if (settings.controllerEnabled && event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0 &&
                    (event.keyCode == KeyEvent.KEYCODE_BUTTON_START || event.keyCode == KeyEvent.KEYCODE_BUTTON_B)
                ) {
                    pauseMenuPage.close(true)
                    return true
                }
                return super.dispatchKeyEvent(event)
            }
            if (romPrompt.visibility != View.VISIBLE && gamepad.handleKeyEvent(event)) {
                return true
            }
        }
        return super.dispatchKeyEvent(event)
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if (::gamepad.isInitialized && ::pauseMenuPage.isInitialized && ::romPrompt.isInitialized) {
            if (!pauseMenuPage.isOpen && romPrompt.visibility != View.VISIBLE && gamepad.handleMotionEvent(event)) {
                return true
            }
        }
        return super.onGenericMotionEvent(event)
    }

    override fun onPause() {
        if (::gamepad.isInitialized) gamepad.releaseAll()
        customBgmPlayer.pauseForUi()
        audioEngine.stop()
        glView.onPause()
        super.onPause()
    }

    override fun onDestroy() {
        if (::gamepad.isInitialized) gamepad.unregister()
        customBgmPlayer.release()
        audioEngine.stop()
        NativeBridge.nativeShutdown()
        super.onDestroy()
    }
}
