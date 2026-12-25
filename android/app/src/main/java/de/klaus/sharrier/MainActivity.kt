package de.klaus.sharrier

import android.app.AlertDialog
import android.content.pm.ActivityInfo
import android.graphics.Color
import android.graphics.Typeface
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.view.Gravity
import android.view.Surface
import android.view.View
import android.view.WindowManager
import android.widget.Button
import kotlin.math.abs
import android.widget.CheckBox
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.RadioButton
import android.widget.RadioGroup
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date

class MainActivity : AppCompatActivity() {

    private lateinit var settings: SettingsStore
    private lateinit var root: FrameLayout
    private lateinit var glView: GameGlView
    private lateinit var bezelView: BezelView
    private lateinit var overlay: FlightstickOverlayView
    private lateinit var romPrompt: LinearLayout
    private lateinit var statusText: TextView

    private val audioEngine = AudioEngine()
    private val romFile: File get() = File(filesDir, "sharrier.zip")
    private val saveDir: File get() = File(filesDir, "savestates").apply { mkdirs() }
    private var topCutoutPx: Int = 0
    private var isMenuPaused: Boolean = false

    private val romPicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) {
            importAndStartRom(uri)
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
        applyOrientation()
        hideSystemBars()

        root = FrameLayout(this).apply { setBackgroundColor(Color.BLACK) }

        glView = GameGlView(this, settings) { overlay.sampleInput() }
        bezelView = BezelView(this)
        overlay = FlightstickOverlayView(this, settings) { showSettingsDialog() }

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

        ViewCompat.setOnApplyWindowInsetsListener(root) { _, insets ->
            val cutout = insets.getInsets(WindowInsetsCompat.Type.displayCutout()).top
            if (cutout != topCutoutPx) {
                topCutoutPx = cutout
                refreshLayout()
            }
            insets
        }
        root.addOnLayoutChangeListener { _, left, top, right, bottom, oldL, oldT, oldR, oldB ->
            if ((right - left) != (oldR - oldL) || (bottom - top) != (oldB - oldT)) {
                refreshLayout()
            }
        }

        setContentView(root)

        if (romFile.exists()) {
            loadRomBytes(romFile.readBytes())
        } else {
            showPrompt(getString(R.string.rom_prompt))
        }
    }

    private var settingsDialog: AlertDialog? = null

    private fun pauseGameForMenu() {
        overlay.releaseAll()
        isMenuPaused = true
        glView.emuActive = false
        audioEngine.stop()
    }

    private fun resumeGameFromMenu() {
        settingsDialog = null
        overlay.releaseAll()
        isMenuPaused = false
        if (romPrompt.visibility != View.VISIBLE) {
            glView.emuActive = true
            audioEngine.start()
        }
        hideSystemBars()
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
        val layout = ViewportLayout.compute(
            w, h, resources.displayMetrics.density,
            settings.bezelStyle, settings.integerScaling, topCutoutPx,
            settings.widescreen, settings.hiRes, settings.fpsMode
        )
        bezelView.update(layout, settings.bezelStyle, settings.crtShader, settings.fireMode)
        overlay.updateLayout(layout)
        glView.updateLayout(layout)
        applyRefreshRate()
    }

    private fun slotFile(slot: Int): File = File(saveDir, "slot_$slot.shss")

    private fun formatSlotText(slot: Int): String {
        val f = slotFile(slot)
        if (!f.exists()) return getString(R.string.slot_empty, slot)
        val fmt = SimpleDateFormat(android.text.format.DateFormat.getBestDateTimePattern(
            resources.configuration.locales[0], if (android.text.format.DateFormat.is24HourFormat(this)) "MdHm" else "Mdhm"
        ), resources.configuration.locales[0])
        return getString(R.string.slot_date, slot, fmt.format(Date(f.lastModified())))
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
        romPrompt.visibility = View.GONE
        overlay.visibility = View.VISIBLE
        refreshLayout()
        glView.emuActive = true
        audioEngine.start()
        hideSystemBars()
    }

    private fun addSectionHeader(container: LinearLayout, title: String, dp: Float) {
        container.addView(TextView(this).apply {
            text = title
            textSize = 14f
            setTypeface(typeface, Typeface.BOLD)
            setPadding(0, (12 * dp).toInt(), 0, (4 * dp).toInt())
        })
    }

    private fun <T : Enum<T>> LinearLayout.radioChoice(
        selected: T, vararg options: Pair<T, String>
    ): () -> T {
        val group = RadioGroup(context)
        val choices = options.associate { (value, label) ->
            val button = RadioButton(context).apply {
                id = View.generateViewId()
                text = label
            }
            group.addView(button)
            button.id to value
        }
        // Check only after all buttons have IDs and belong to the group.
        group.check(choices.entries.single { it.value == selected }.key)
        addView(group)
        return { choices.getValue(group.checkedRadioButtonId) }
    }

    private fun showSettingsDialog() {
        // Ignore repeated taps while the menu is already open (double dialogs caused stuck states)
        if (settingsDialog?.isShowing == true) return

        // Immediately pause game & audio while menu is open
        pauseGameForMenu()

        val dp = resources.displayMetrics.density
        val pad = (16 * dp).toInt()
        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(pad, (10 * dp).toInt(), pad, pad)
        }

        // 0. Savestates (4 persistent slots)
        addSectionHeader(container, getString(R.string.states), dp)
        for (slot in 1..4) {
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(0, (2 * dp).toInt(), 0, (2 * dp).toInt())
            }
            val label = TextView(this).apply {
                text = formatSlotText(slot)
                textSize = 13f
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
            val btnLoad = Button(this).apply {
                text = getString(R.string.load)
                textSize = 12f
                isEnabled = slotFile(slot).exists()
            }
            val btnSave = Button(this).apply {
                text = getString(R.string.save)
                textSize = 12f
                setOnClickListener {
                    val bytes = NativeBridge.nativeSaveState()
                    if (bytes == null || bytes.isEmpty()) {
                        Toast.makeText(this@MainActivity, getString(R.string.save_failed), Toast.LENGTH_SHORT).show()
                        return@setOnClickListener
                    }
                    runCatching {
                        val tmp = File(saveDir, "slot_${slot}.tmp")
                        tmp.writeBytes(bytes)
                        val dst = slotFile(slot)
                        if (dst.exists()) dst.delete()
                        tmp.renameTo(dst)
                    }.onSuccess {
                        label.text = formatSlotText(slot)
                        btnLoad.isEnabled = true
                        Toast.makeText(this@MainActivity, getString(R.string.saved, slot, bytes.size / 1024), Toast.LENGTH_SHORT).show()
                    }.onFailure {
                        Toast.makeText(this@MainActivity, getString(R.string.error_detail, it.message.orEmpty()), Toast.LENGTH_SHORT).show()
                    }
                }
            }
            btnLoad.setOnClickListener {
                val f = slotFile(slot)
                if (!f.exists()) return@setOnClickListener
                runCatching { f.readBytes() }.onSuccess { bytes ->
                    if (NativeBridge.nativeLoadState(bytes)) {
                        Toast.makeText(this@MainActivity, getString(R.string.loaded, slot), Toast.LENGTH_SHORT).show()
                        settingsDialog?.dismiss()
                    } else {
                        Toast.makeText(this@MainActivity, getString(R.string.invalid_state), Toast.LENGTH_SHORT).show()
                    }
                }.onFailure {
                    Toast.makeText(this@MainActivity, getString(R.string.read_error, it.message.orEmpty()), Toast.LENGTH_SHORT).show()
                }
            }
            row.addView(label)
            row.addView(btnSave)
            row.addView(btnLoad)
            container.addView(row)
        }

        // 1. Zieh-Sensitivität (0.30x .. 3.00x in 0.05x steps)
        val sensLabel = TextView(this).apply {
            text = getString(R.string.sensitivity, settings.sensitivity)
            textSize = 14f
            setTypeface(typeface, Typeface.BOLD)
            setPadding(0, (12 * dp).toInt(), 0, 0)
        }
        val sensBar = SeekBar(this).apply {
            max = 54
            progress = ((settings.sensitivity - 0.30f) / 0.05f).toInt().coerceIn(0, 54)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, f: Boolean) {
                    val v = 0.30f + p * 0.05f
                    settings.sensitivity = v
                    sensLabel.text = getString(R.string.sensitivity, v)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        container.addView(sensLabel); container.addView(sensBar)

        // 2. Arcade-Bezel
        addSectionHeader(container, getString(R.string.bezel), dp)
        val selectedBezel = container.radioChoice(settings.bezelStyle,
            BezelStyle.DELUXE_COCKPIT to getString(R.string.deluxe),
            BezelStyle.ARCADE_CABINET to getString(R.string.synth),
            BezelStyle.MINIMAL_CRT to getString(R.string.dark),
            BezelStyle.OFF to getString(R.string.off),
        )

        // 3. RetroArch CRT-Shader
        addSectionHeader(container, getString(R.string.shader), dp)
        val selectedCrt = container.radioChoice(settings.crtShader,
            CrtShaderMode.CRT_LOTTES to getString(R.string.lottes),
            CrtShaderMode.CRT_GEOM to getString(R.string.geom),
            CrtShaderMode.CRT_SCANLINES to getString(R.string.scan),
            CrtShaderMode.OFF to getString(R.string.off),
        )

        // 4. Ausrichtung
        addSectionHeader(container, getString(R.string.orientation), dp)
        val selectedOrient = container.radioChoice(settings.orientationMode,
            OrientationMode.AUTO to getString(R.string.auto_rotate),
            OrientationMode.PORTRAIT to getString(R.string.portrait),
            OrientationMode.LANDSCAPE to getString(R.string.landscape),
        )

        // 5. Feuer-Modus
        addSectionHeader(container, getString(R.string.fire_mode), dp)
        val selectedFire = container.radioChoice(settings.fireMode,
            FireMode.TOUCH_AUTO to getString(R.string.touch_fire),
            FireMode.ALWAYS_AUTO to getString(R.string.always_fire),
            FireMode.MANUAL to getString(R.string.manual_fire),
        )

        // 6. Steuerungs-Modus
        addSectionHeader(container, getString(R.string.controls), dp)
        val selectedCtrl = container.radioChoice(settings.controlMode,
            ControlMode.RELATIVE_DRAG to getString(R.string.drag),
            ControlMode.VIRTUAL_STICK to getString(R.string.stick),
            ControlMode.DIRECT_TRACKING to getString(R.string.direct),
        )

        // 7. Feintuning
        addSectionHeader(container, getString(R.string.tuning), dp)
        val dzLabel = TextView(this).apply { text = getString(R.string.deadzone, (settings.deadzone * 100).toInt()) }
        val dzBar = SeekBar(this).apply {
            max = 25
            progress = (settings.deadzone * 100f).toInt()
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, f: Boolean) {
                    settings.deadzone = p / 100f
                    dzLabel.text = getString(R.string.deadzone, p)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        container.addView(dzLabel); container.addView(dzBar)

        val opLabel = TextView(this).apply { text = getString(R.string.opacity, (settings.overlayOpacity * 100).toInt()) }
        val opBar = SeekBar(this).apply {
            max = 80
            progress = ((settings.overlayOpacity - 0.2f) * 100f).toInt()
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, f: Boolean) {
                    val v = 0.2f + p / 100f
                    settings.overlayOpacity = v
                    opLabel.text = getString(R.string.opacity, (v * 100).toInt())
                    this@MainActivity.overlay.invalidate()
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        container.addView(opLabel); container.addView(opBar)

        val cbInvertY = CheckBox(this).apply { text = getString(R.string.invert); isChecked = settings.invertY }
        val cbInt = CheckBox(this).apply { text = getString(R.string.integer_scale); isChecked = settings.integerScaling }
        val cbNear = CheckBox(this).apply { text = getString(R.string.nearest); isChecked = settings.nearestFilter }
        container.addView(cbInvertY); container.addView(cbInt); container.addView(cbNear)

        container.addView(TextView(this).apply {
            text = getString(R.string.stats, NativeBridge.nativeGetStats().ifEmpty { getString(R.string.idle) })
            textSize = 12f
        })

        // A platform AlertDialog may stack its actions when translated labels are long.
        val builder = AlertDialog.Builder(this)
        val menu = layoutInflater.cloneInContext(builder.context).inflate(R.layout.pause_menu, null)
        menu.findViewById<ScrollView>(R.id.menu_scroll).addView(container)
        val dialog = builder.setTitle(R.string.pause)
            .setView(menu)
            .setOnDismissListener { resumeGameFromMenu() }
            .create()

        menu.findViewById<Button>(R.id.menu_reset).setOnClickListener {
            NativeBridge.nativeReset()
            overlay.resetPilotPosition()
            Toast.makeText(this, R.string.reset_done, Toast.LENGTH_SHORT).show()
            dialog.dismiss()
        }
        menu.findViewById<Button>(R.id.menu_change_rom).setOnClickListener {
            romPicker.launch(arrayOf("application/zip", "application/octet-stream", "*/*"))
            dialog.dismiss()
        }
        menu.findViewById<Button>(R.id.menu_resume).setOnClickListener {
            settings.bezelStyle = selectedBezel()
            settings.crtShader = selectedCrt()
            settings.orientationMode = selectedOrient()
            settings.fireMode = selectedFire()
            settings.controlMode = selectedCtrl()
            settings.invertY = cbInvertY.isChecked
            settings.integerScaling = cbInt.isChecked
            settings.nearestFilter = cbNear.isChecked
            applyOrientation()
            refreshLayout()
            dialog.dismiss()
        }
        dialog.show()
        settingsDialog = dialog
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
        if (!isMenuPaused && romPrompt.visibility != View.VISIBLE) {
            glView.emuActive = true
            audioEngine.start()
        }
        hideSystemBars()
    }

    override fun onPause() {
        audioEngine.stop()
        glView.onPause()
        super.onPause()
    }

    override fun onDestroy() {
        audioEngine.stop()
        NativeBridge.nativeShutdown()
        super.onDestroy()
    }
}
