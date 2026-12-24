package de.klaus.sharrier

import android.app.AlertDialog
import android.content.pm.ActivityInfo
import android.graphics.Color
import android.graphics.Typeface
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.view.Gravity
import android.view.View
import android.view.WindowManager
import android.widget.Button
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
import java.util.Locale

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
            showPrompt("Bitte wähle deine eigene sharrier.zip (Rev A, 51 Dateien) aus.\nKeine ROM-Daten sind in dieser App enthalten (BYOR).")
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

    private fun refreshLayout() {
        val w = root.width
        val h = root.height
        if (w <= 0 || h <= 0) return
        val layout = ViewportLayout.compute(
            w, h, resources.displayMetrics.density,
            settings.bezelStyle, settings.integerScaling, topCutoutPx
        )
        bezelView.update(layout, settings.bezelStyle, settings.crtShader, settings.fireMode)
        overlay.updateLayout(layout)
        glView.updateLayout(layout)
    }

    private fun slotFile(slot: Int): File = File(saveDir, "slot_$slot.shss")

    private fun formatSlotText(slot: Int): String {
        val f = slotFile(slot)
        if (!f.exists()) return "Slot $slot  ·  (leer)"
        val fmt = SimpleDateFormat("dd.MM. HH:mm", Locale.GERMANY)
        return "Slot $slot  ·  ${fmt.format(Date(f.lastModified()))}"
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
                text = "sharrier.zip auswählen"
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

    private fun importAndStartRom(uri: Uri) {
        runCatching {
            val bytes = contentResolver.openInputStream(uri)?.use { it.readBytes() }
                ?: error("Konnte Datei nicht lesen.")
            val err = NativeBridge.nativeInit(bytes)
            if (err.isNotEmpty()) {
                showPrompt(err)
                return
            }
            romFile.writeBytes(bytes)
            startGame()
        }.onFailure {
            showPrompt("Fehler beim Laden:\n${it.message}")
        }
    }

    private fun loadRomBytes(bytes: ByteArray) {
        val err = NativeBridge.nativeInit(bytes)
        if (err.isNotEmpty()) {
            showPrompt(err)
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

        // Will hold dialog ref so Load button can dismiss immediately
        var activeDialog: AlertDialog? = null

        // 0. Savestates (4 persistent slots)
        addSectionHeader(container, "Savestates (4 Slots)", dp)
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
                text = "Laden"
                textSize = 12f
                isEnabled = slotFile(slot).exists()
            }
            val btnSave = Button(this).apply {
                text = "Speichern"
                textSize = 12f
                setOnClickListener {
                    val bytes = NativeBridge.nativeSaveState()
                    if (bytes == null || bytes.isEmpty()) {
                        Toast.makeText(this@MainActivity, "Speichern fehlgeschlagen", Toast.LENGTH_SHORT).show()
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
                        Toast.makeText(this@MainActivity, "Slot $slot gespeichert (${bytes.size / 1024} KB)", Toast.LENGTH_SHORT).show()
                    }.onFailure {
                        Toast.makeText(this@MainActivity, "Fehler: ${it.message}", Toast.LENGTH_SHORT).show()
                    }
                }
            }
            btnLoad.setOnClickListener {
                val f = slotFile(slot)
                if (!f.exists()) return@setOnClickListener
                runCatching { f.readBytes() }.onSuccess { bytes ->
                    if (NativeBridge.nativeLoadState(bytes)) {
                        Toast.makeText(this@MainActivity, "Slot $slot geladen", Toast.LENGTH_SHORT).show()
                        activeDialog?.dismiss()
                    } else {
                        Toast.makeText(this@MainActivity, "Savestate ungültig", Toast.LENGTH_SHORT).show()
                    }
                }.onFailure {
                    Toast.makeText(this@MainActivity, "Lesefehler: ${it.message}", Toast.LENGTH_SHORT).show()
                }
            }
            row.addView(label)
            row.addView(btnSave)
            row.addView(btnLoad)
            container.addView(row)
        }

        // 1. Zieh-Sensitivität (0.30x .. 3.00x in 0.05x steps)
        val sensLabel = TextView(this).apply {
            text = "Zieh-Sensitivität: ${"%.2f".format(settings.sensitivity)}x"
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
                    sensLabel.text = "Zieh-Sensitivität: ${"%.2f".format(v)}x"
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        container.addView(sensLabel); container.addView(sensBar)

        // 2. Arcade-Bezel
        addSectionHeader(container, "Arcade-Bezel", dp)
        val selectedBezel = container.radioChoice(settings.bezelStyle,
            BezelStyle.DELUXE_COCKPIT to "Deluxe Cockpit 1985 (Empfohlen)",
            BezelStyle.ARCADE_CABINET to "80s Synthwave Cabinet",
            BezelStyle.MINIMAL_CRT to "Minimal Dark CRT",
            BezelStyle.OFF to "Aus",
        )

        // 3. RetroArch CRT-Shader
        addSectionHeader(container, "CRT-Shader (RetroArch)", dp)
        val selectedCrt = container.radioChoice(settings.crtShader,
            CrtShaderMode.CRT_LOTTES to "CRT-Lottes (Empfohlen)",
            CrtShaderMode.CRT_GEOM to "CRT-Geom (Arcade-Röhre)",
            CrtShaderMode.CRT_SCANLINES to "CRT-Scanlines (Flach)",
            CrtShaderMode.OFF to "Aus",
        )

        // 4. Ausrichtung
        addSectionHeader(container, "Ausrichtung", dp)
        val selectedOrient = container.radioChoice(settings.orientationMode,
            OrientationMode.AUTO to "Auto (Drehen)",
            OrientationMode.PORTRAIT to "Hochformat (Portrait)",
            OrientationMode.LANDSCAPE to "Querformat (Landscape)",
        )

        // 5. Feuer-Modus
        addSectionHeader(container, "Feuer-Modus", dp)
        val selectedFire = container.radioChoice(settings.fireMode,
            FireMode.TOUCH_AUTO to "Touch + Dauerfeuer (Standard)",
            FireMode.ALWAYS_AUTO to "Dauerfeuer immer an",
            FireMode.MANUAL to "Manuell (zeigt FIRE-Button)",
        )

        // 6. Steuerungs-Modus
        addSectionHeader(container, "Steuerungs-Modus", dp)
        val selectedCtrl = container.radioChoice(settings.controlMode,
            ControlMode.CHERUB_DRAG to "1:1 Drag wie Cherub Stage 4",
            ControlMode.VIRTUAL_STICK to "Virtueller Flightstick (federt zurück)",
            ControlMode.DIRECT_TRACKING to "Direkte Finger-Position",
        )

        // 7. Feintuning
        addSectionHeader(container, "Feintuning", dp)
        val dzLabel = TextView(this).apply { text = "Deadzone (Virtueller Stick): ${(settings.deadzone * 100).toInt()}%" }
        val dzBar = SeekBar(this).apply {
            max = 25
            progress = (settings.deadzone * 100f).toInt()
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, f: Boolean) {
                    settings.deadzone = p / 100f
                    dzLabel.text = "Deadzone (Virtueller Stick): $p%"
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        container.addView(dzLabel); container.addView(dzBar)

        val opLabel = TextView(this).apply { text = "Button-Deckkraft: ${(settings.overlayOpacity * 100).toInt()}%" }
        val opBar = SeekBar(this).apply {
            max = 80
            progress = ((settings.overlayOpacity - 0.2f) * 100f).toInt()
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, f: Boolean) {
                    val v = 0.2f + p / 100f
                    settings.overlayOpacity = v
                    opLabel.text = "Button-Deckkraft: ${(v * 100).toInt()}%"
                    this@MainActivity.overlay.invalidate()
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        container.addView(opLabel); container.addView(opBar)

        val cbInvertY = CheckBox(this).apply { text = "Y-Achse invertieren (Flight-Yoke)"; isChecked = settings.invertY }
        val cbInt = CheckBox(this).apply { text = "Integer-Scaling"; isChecked = settings.integerScaling }
        val cbNear = CheckBox(this).apply { text = "Nearest-Neighbor (wenn CRT Aus)"; isChecked = settings.nearestFilter }
        container.addView(cbInvertY); container.addView(cbInt); container.addView(cbNear)

        container.addView(TextView(this).apply {
            text = "\nStatus: ${NativeBridge.nativeGetStats()}"
            textSize = 12f
        })

        val scroll = ScrollView(this).apply { addView(container) }
        activeDialog = AlertDialog.Builder(this)
            .setTitle("PAUSE  ·  MENÜ")
            .setView(scroll)
            .setPositiveButton("Fortsetzen") { _, _ ->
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
            }
            .setNeutralButton("Reset") { _, _ ->
                NativeBridge.nativeReset()
                overlay.resetPilotPosition()
                Toast.makeText(this, "Spiel zurückgesetzt", Toast.LENGTH_SHORT).show()
            }
            .setNegativeButton("ROM wechseln") { _, _ ->
                romPicker.launch(arrayOf("application/zip", "application/octet-stream", "*/*"))
            }
            .setOnDismissListener { resumeGameFromMenu() }
            .show()
        settingsDialog = activeDialog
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
