package de.klaus.sharrier

import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.view.Gravity
import android.view.LayoutInflater
import android.view.View
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.RadioButton
import android.widget.RadioGroup
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.widget.SwitchCompat
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date

/**
 * Dedicated full-screen pause & settings page replacing the cramped AlertDialog popup.
 * Every RadioButton receives a unique ID BEFORE being added to its RadioGroup, and
 * selection is applied strictly AFTER all buttons are attached (preserving the V5 fix).
 */
class PauseMenuPage(
    private val context: Context,
    private val settings: SettingsStore,
    private val saveDir: File,
    private val onResumeRequested: (applied: Boolean) -> Unit,
    private val onResetRequested: () -> Unit,
    private val onSwitchRomRequested: () -> Unit,
    private val onOpacityChanged: () -> Unit,
    private val hasCustomBgm: (BgmSlot) -> Boolean = { false },
    private val onPickCustomBgmRequested: (BgmSlot) -> Unit = {},
    private val onClearCustomBgmRequested: (BgmSlot) -> Unit = {},
    private val onAudioChanged: () -> Unit = {},
    private val getControllerStatus: () -> String = { "" }
) {
    val rootView: View = LayoutInflater.from(context).inflate(R.layout.pause_menu_page, null)
    private val cardsContainer: LinearLayout = rootView.findViewById(R.id.menu_cards_container)
    private val statsText: TextView = rootView.findViewById(R.id.menu_stats_text)
    private val scrollView: ScrollView = rootView.findViewById(R.id.menu_scroll)

    private var applyAction: (() -> Unit)? = null
    private var bgmSlotViews: Map<BgmSlot, Pair<TextView, Button>> = emptyMap()
    private var bgmModeGroup: RadioGroup? = null
    private var bgmModeButtons: Map<CustomBgmMode, Int> = emptyMap()
    private var controllerStatusView: TextView? = null

    val isOpen: Boolean get() = rootView.visibility == View.VISIBLE

    init {
        rootView.findViewById<Button>(R.id.menu_header_resume).setOnClickListener { close(true) }
        rootView.findViewById<Button>(R.id.menu_resume).setOnClickListener { close(true) }
        rootView.findViewById<Button>(R.id.menu_reset).setOnClickListener {
            onResetRequested()
            close(true)
        }
        rootView.findViewById<Button>(R.id.menu_change_rom).setOnClickListener {
            close(true)
            onSwitchRomRequested()
        }
    }

    fun applyInsets(left: Int, top: Int, right: Int, bottom: Int) {
        rootView.setPadding(left, top, right, bottom)
    }

    fun open() {
        if (isOpen) return
        rebuildContent()
        scrollView.scrollTo(0, 0)
        rootView.visibility = View.VISIBLE
        rootView.bringToFront()
    }

    fun close(applyChanges: Boolean) {
        if (!isOpen) return
        if (applyChanges) {
            applyAction?.invoke()
        }
        applyAction = null
        bgmSlotViews = emptyMap()
        bgmModeGroup = null
        bgmModeButtons = emptyMap()
        controllerStatusView = null
        rootView.visibility = View.GONE
        onResumeRequested(applyChanges)
    }

    fun refreshControllerStatus() {
        controllerStatusView?.text = getControllerStatus()
    }

    private fun slotLabel(slot: BgmSlot): String = when (slot) {
        BgmSlot.MAIN -> context.getString(R.string.bgm_slot_main)
        BgmSlot.BOSS -> context.getString(R.string.bgm_slot_boss)
        BgmSlot.BONUS -> context.getString(R.string.bgm_slot_bonus)
    }

    private fun formatBgmSlotStatus(slot: BgmSlot): String {
        val label = slotLabel(slot)
        val hasTrack = hasCustomBgm(slot)
        val name = settings.getCustomBgmName(slot)
        return if (hasTrack && name.isNotEmpty()) {
            context.getString(R.string.bgm_slot_status_loaded, label, name)
        } else {
            context.getString(R.string.bgm_slot_status_empty, label)
        }
    }

    fun refreshCustomBgmUi() {
        for ((slot, views) in bgmSlotViews) {
            val (statusTv, clearBtn) = views
            val hasTrack = hasCustomBgm(slot)
            statusTv.text = formatBgmSlotStatus(slot)
            clearBtn.isEnabled = hasTrack
            clearBtn.alpha = if (hasTrack) 1.0f else 0.45f
        }
        val targetId = bgmModeButtons[settings.customBgmMode]
        if (targetId != null) {
            bgmModeGroup?.check(targetId)
        }
    }

    private fun slotFile(slot: Int): File = File(saveDir, "slot_$slot.shss")

    private fun formatSlotText(slot: Int): String {
        val f = slotFile(slot)
        if (!f.exists()) return context.getString(R.string.slot_empty, slot)
        val locale = context.resources.configuration.locales[0]
        val pattern = android.text.format.DateFormat.getBestDateTimePattern(
            locale,
            if (android.text.format.DateFormat.is24HourFormat(context)) "MdHm" else "Mdhm"
        )
        val fmt = SimpleDateFormat(pattern, locale)
        return context.getString(R.string.slot_date, slot, fmt.format(Date(f.lastModified())))
    }

    private fun createCard(title: String, dp: Float): LinearLayout {
        val pad = (14 * dp).toInt()
        val card = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundResource(R.drawable.bg_menu_card)
            setPadding(pad, (12 * dp).toInt(), pad, (12 * dp).toInt())
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                bottomMargin = (12 * dp).toInt()
            }
        }
        card.addView(TextView(context).apply {
            text = title
            textSize = 15f
            setTypeface(typeface, Typeface.BOLD)
            setTextColor(Color.rgb(120, 212, 255))
            setPadding(0, 0, 0, (6 * dp).toInt())
        })
        cardsContainer.addView(card)
        return card
    }

    private fun addSubHeader(card: LinearLayout, title: String, dp: Float) {
        card.addView(TextView(context).apply {
            text = title
            textSize = 13f
            setTypeface(typeface, Typeface.BOLD)
            setTextColor(Color.rgb(218, 228, 245))
            setPadding(0, (10 * dp).toInt(), 0, (2 * dp).toInt())
        })
    }

    private fun addSwitch(card: LinearLayout, label: String, checked: Boolean, dp: Float): SwitchCompat {
        val accent = ColorStateList(
            arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf()),
            intArrayOf(Color.rgb(42, 162, 255), Color.rgb(155, 168, 194))
        )
        val track = ColorStateList(
            arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf()),
            intArrayOf(Color.rgb(28, 92, 152), Color.rgb(52, 62, 84))
        )
        return SwitchCompat(context).apply {
            text = label
            isChecked = checked
            textSize = 14f
            setTextColor(Color.rgb(232, 238, 248))
            thumbTintList = accent
            trackTintList = track
            minimumHeight = (44 * dp).toInt()
            setPadding(0, (4 * dp).toInt(), 0, (4 * dp).toInt())
            card.addView(this)
        }
    }

    private fun <T : Enum<T>> LinearLayout.radioChoice(
        selected: T,
        dp: Float,
        vararg options: Pair<T, String>
    ): () -> T {
        val group = RadioGroup(context).apply {
            orientation = RadioGroup.VERTICAL
        }
        val tint = ColorStateList(
            arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf()),
            intArrayOf(Color.rgb(48, 172, 255), Color.rgb(140, 156, 185))
        )
        val choices = options.associate { (value, label) ->
            val button = RadioButton(context).apply {
                id = View.generateViewId()
                text = label
                textSize = 14f
                setTextColor(Color.rgb(232, 238, 248))
                buttonTintList = tint
                minHeight = (40 * dp).toInt()
                setPadding((4 * dp).toInt(), (4 * dp).toInt(), 0, (4 * dp).toInt())
            }
            group.addView(button)
            button.id to value
        }
        val targetId = choices.entries.single { it.value == selected }.key
        group.check(targetId)
        addView(group)
        return {
            val id = group.checkedRadioButtonId
            choices[id] ?: selected
        }
    }

    private fun rebuildContent() {
        val dp = context.resources.displayMetrics.density
        cardsContainer.removeAllViews()

        val rawStats = NativeBridge.nativeGetStats().ifEmpty { context.getString(R.string.idle) }
        statsText.text = context.getString(R.string.stats, rawStats)

        // === Card 1: Save States (4 Slots) ===
        val statesCard = createCard(context.getString(R.string.states), dp)
        for (slot in 1..4) {
            val row = LinearLayout(context).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(0, (3 * dp).toInt(), 0, (3 * dp).toInt())
            }
            val label = TextView(context).apply {
                text = formatSlotText(slot)
                textSize = 13.5f
                setTextColor(Color.rgb(224, 232, 246))
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
            val btnLoad = Button(context).apply {
                text = context.getString(R.string.load)
                textSize = 12f
                isAllCaps = false
                setTextColor(Color.WHITE)
                backgroundTintList = ColorStateList.valueOf(Color.rgb(42, 118, 198))
                isEnabled = slotFile(slot).exists()
            }
            val btnSave = Button(context).apply {
                text = context.getString(R.string.save)
                textSize = 12f
                isAllCaps = false
                setTextColor(Color.WHITE)
                backgroundTintList = ColorStateList.valueOf(Color.rgb(42, 148, 92))
                setOnClickListener {
                    val bytes = NativeBridge.nativeSaveState()
                    if (bytes == null || bytes.isEmpty()) {
                        Toast.makeText(context, context.getString(R.string.save_failed), Toast.LENGTH_SHORT).show()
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
                        Toast.makeText(context, context.getString(R.string.saved, slot, bytes.size / 1024), Toast.LENGTH_SHORT).show()
                    }.onFailure {
                        Toast.makeText(context, context.getString(R.string.error_detail, it.message.orEmpty()), Toast.LENGTH_SHORT).show()
                    }
                }
            }
            btnLoad.setOnClickListener {
                val f = slotFile(slot)
                if (!f.exists()) return@setOnClickListener
                runCatching { f.readBytes() }.onSuccess { bytes ->
                    if (NativeBridge.nativeLoadState(bytes)) {
                        Toast.makeText(context, context.getString(R.string.loaded, slot), Toast.LENGTH_SHORT).show()
                        close(true)
                    } else {
                        Toast.makeText(context, context.getString(R.string.invalid_state), Toast.LENGTH_SHORT).show()
                    }
                }.onFailure {
                    Toast.makeText(context, context.getString(R.string.read_error, it.message.orEmpty()), Toast.LENGTH_SHORT).show()
                }
            }
            row.addView(label)
            row.addView(btnSave)
            row.addView(btnLoad)
            statesCard.addView(row)
        }

        // === Card 2: Display & Performance ===
        val displayCard = createCard(context.getString(R.string.display_perf), dp)
        val swWidescreen = addSwitch(displayCard, context.getString(R.string.widescreen_auto), settings.widescreen, dp)
        val swCullFix = addSwitch(displayCard, context.getString(R.string.widescreen_cull_fix), settings.widescreenCullingFix, dp)
        swCullFix.isEnabled = swWidescreen.isChecked
        swCullFix.alpha = if (swWidescreen.isChecked) 1.0f else 0.45f
        swWidescreen.setOnCheckedChangeListener { _, isChecked ->
            swCullFix.isEnabled = isChecked
            swCullFix.alpha = if (isChecked) 1.0f else 0.45f
        }
        val swHiRes = addSwitch(displayCard, context.getString(R.string.hires_render), settings.hiRes, dp)

        addSubHeader(displayCard, context.getString(R.string.fps_mode), dp)
        val selectedFps = displayCard.radioChoice(
            settings.fpsMode, dp,
            FpsMode.AUTO to context.getString(R.string.fps_auto),
            FpsMode.FPS_120 to context.getString(R.string.fps_120),
            FpsMode.FPS_90 to context.getString(R.string.fps_90),
            FpsMode.FPS_60 to context.getString(R.string.fps_60)
        )

        addSubHeader(displayCard, context.getString(R.string.shader), dp)
        val selectedCrt = displayCard.radioChoice(
            settings.crtShader, dp,
            CrtShaderMode.CRT_LOTTES to context.getString(R.string.lottes),
            CrtShaderMode.CRT_GEOM to context.getString(R.string.geom),
            CrtShaderMode.CRT_SCANLINES to context.getString(R.string.scan),
            CrtShaderMode.OFF to context.getString(R.string.off)
        )

        addSubHeader(displayCard, context.getString(R.string.bezel), dp)
        val selectedBezel = displayCard.radioChoice(
            settings.bezelStyle, dp,
            BezelStyle.DELUXE_COCKPIT to context.getString(R.string.deluxe),
            BezelStyle.ARCADE_CABINET to context.getString(R.string.synth),
            BezelStyle.MINIMAL_CRT to context.getString(R.string.dark),
            BezelStyle.OFF to context.getString(R.string.off)
        )

        addSubHeader(displayCard, context.getString(R.string.orientation), dp)
        val selectedOrient = displayCard.radioChoice(
            settings.orientationMode, dp,
            OrientationMode.AUTO to context.getString(R.string.auto_rotate),
            OrientationMode.PORTRAIT to context.getString(R.string.portrait),
            OrientationMode.LANDSCAPE to context.getString(R.string.landscape)
        )

        val swInteger = addSwitch(displayCard, context.getString(R.string.integer_scale), settings.integerScaling, dp)
        val swNearest = addSwitch(displayCard, context.getString(R.string.nearest), settings.nearestFilter, dp)

        // === Card 3: Audio Mixer & Custom BGM ===
        val audioCard = createCard(context.getString(R.string.audio_mixer), dp)

        data class AudioPreset(
            val labelRes: Int,
            val fmPct: Int,
            val ssgPct: Int,
            val pcmPct: Int,
            val customBgmPct: Int
        )

        val presets = listOf(
            AudioPreset(R.string.audio_preset_arcade, 100, 100, 100, 85),
            AudioPreset(R.string.audio_preset_vocal,   85,  85, 115, 100),
            AudioPreset(R.string.audio_preset_music,  135, 120,  75, 100),
            AudioPreset(R.string.audio_preset_sfx,     65,  65, 140, 55)
        )

        addSubHeader(audioCard, context.getString(R.string.audio_presets), dp)
        val presetButtons = mutableListOf<Pair<AudioPreset, Button>>()
        var updatingFromPreset = false

        fun refreshPresetHighlights() {
            val curFm = (settings.volFm * 100f).toInt()
            val curSsg = (settings.volSsg * 100f).toInt()
            val curPcm = (settings.volPcm * 100f).toInt()
            val curBgm = (settings.volCustomBgm * 100f).toInt()
            for ((preset, btn) in presetButtons) {
                val active = (curFm == preset.fmPct && curSsg == preset.ssgPct &&
                              curPcm == preset.pcmPct && curBgm == preset.customBgmPct)
                btn.backgroundTintList = ColorStateList.valueOf(
                    if (active) Color.rgb(42, 118, 198) else Color.rgb(36, 48, 75)
                )
                btn.setTextColor(if (active) Color.WHITE else Color.rgb(210, 222, 242))
            }
        }

        // Render preset buttons in a compact 2x2 grid (above the sliders)
        val sliderRefs = mutableMapOf<Int, Pair<SeekBar, TextView>>()
        for (rowIdx in 0..1) {
            val row = LinearLayout(context).apply {
                orientation = LinearLayout.HORIZONTAL
                setPadding(0, (2 * dp).toInt(), 0, (4 * dp).toInt())
            }
            for (colIdx in 0..1) {
                val preset = presets[rowIdx * 2 + colIdx]
                val btn = Button(context).apply {
                    text = context.getString(preset.labelRes)
                    textSize = 12f
                    isAllCaps = false
                    minHeight = (38 * dp).toInt()
                    layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                        if (colIdx == 0) marginEnd = (6 * dp).toInt()
                    }
                    setOnClickListener {
                        updatingFromPreset = true
                        settings.volFm = preset.fmPct / 100f
                        settings.volSsg = preset.ssgPct / 100f
                        settings.volPcm = preset.pcmPct / 100f
                        settings.volCustomBgm = preset.customBgmPct / 100f
                        val updates = listOf(
                            R.string.vol_fm to preset.fmPct,
                            R.string.vol_ssg to preset.ssgPct,
                            R.string.vol_pcm to preset.pcmPct,
                            R.string.vol_custom_bgm to preset.customBgmPct
                        )
                        for ((res, pct) in updates) {
                            sliderRefs[res]?.let { (bar, lbl) ->
                                bar.progress = pct
                                lbl.text = context.getString(res, pct)
                            }
                        }
                        updatingFromPreset = false
                        onAudioChanged()
                        refreshPresetHighlights()
                    }
                }
                presetButtons.add(preset to btn)
                row.addView(btn)
            }
            audioCard.addView(row)
        }

        fun addGainSlider(labelRes: Int, initial: Float, maxPct: Int, onUpdate: (Float) -> Unit) {
            val initPct = (initial * 100f).toInt().coerceIn(0, maxPct)
            val lbl = TextView(context).apply {
                text = context.getString(labelRes, initPct)
                textSize = 13.5f
                setTextColor(Color.rgb(218, 228, 245))
                setPadding(0, (6 * dp).toInt(), 0, (1 * dp).toInt())
            }
            val bar = SeekBar(context).apply {
                max = maxPct
                progress = initPct
                setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                    override fun onProgressChanged(sb: SeekBar?, p: Int, f: Boolean) {
                        if (updatingFromPreset) return
                        lbl.text = context.getString(labelRes, p)
                        onUpdate(p / 100f)
                        onAudioChanged()
                        refreshPresetHighlights()
                    }
                    override fun onStartTrackingTouch(sb: SeekBar?) {}
                    override fun onStopTrackingTouch(sb: SeekBar?) {}
                })
            }
            sliderRefs[labelRes] = bar to lbl
            audioCard.addView(lbl)
            audioCard.addView(bar)
        }

        addGainSlider(R.string.vol_master, settings.volMaster, 100) { settings.volMaster = it }
        addGainSlider(R.string.vol_fm, settings.volFm, 150) { settings.volFm = it }
        addGainSlider(R.string.vol_ssg, settings.volSsg, 150) { settings.volSsg = it }
        addGainSlider(R.string.vol_pcm, settings.volPcm, 150) { settings.volPcm = it }
        addGainSlider(R.string.vol_custom_bgm, settings.volCustomBgm, 100) { settings.volCustomBgm = it }
        refreshPresetHighlights()

        addSubHeader(audioCard, context.getString(R.string.custom_bgm_header), dp)
        val slotViewsMap = mutableMapOf<BgmSlot, Pair<TextView, Button>>()
        for (slot in BgmSlot.entries) {
            val hasTrack = hasCustomBgm(slot)
            val statusTv = TextView(context).apply {
                text = formatBgmSlotStatus(slot)
                textSize = 13f
                setTextColor(Color.rgb(196, 212, 238))
                setPadding(0, (6 * dp).toInt(), 0, (2 * dp).toInt())
                maxLines = 2
            }
            val btnRow = LinearLayout(context).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(0, 0, 0, (4 * dp).toInt())
            }
            val btnPick = Button(context).apply {
                text = context.getString(R.string.custom_bgm_choose)
                textSize = 12f
                isAllCaps = false
                setTextColor(Color.WHITE)
                backgroundTintList = ColorStateList.valueOf(Color.rgb(42, 118, 198))
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                    marginEnd = (6 * dp).toInt()
                }
                setOnClickListener { onPickCustomBgmRequested(slot) }
            }
            val btnClear = Button(context).apply {
                text = context.getString(R.string.custom_bgm_clear)
                textSize = 12f
                isAllCaps = false
                setTextColor(Color.WHITE)
                backgroundTintList = ColorStateList.valueOf(Color.rgb(156, 62, 62))
                isEnabled = hasTrack
                alpha = if (hasTrack) 1.0f else 0.45f
                setOnClickListener { onClearCustomBgmRequested(slot) }
            }
            btnRow.addView(btnPick)
            btnRow.addView(btnClear)
            audioCard.addView(statusTv)
            audioCard.addView(btnRow)
            slotViewsMap[slot] = statusTv to btnClear
        }
        bgmSlotViews = slotViewsMap

        addSubHeader(audioCard, context.getString(R.string.custom_bgm_mode), dp)
        val bgmGroup = RadioGroup(context).apply {
            orientation = RadioGroup.VERTICAL
        }
        val bgmTint = ColorStateList(
            arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf()),
            intArrayOf(Color.rgb(48, 172, 255), Color.rgb(140, 156, 185))
        )
        val bgmOptions = listOf(
            CustomBgmMode.OFF to context.getString(R.string.custom_bgm_off),
            CustomBgmMode.MAIN_THEME to context.getString(R.string.custom_bgm_main),
            CustomBgmMode.ALL_BGM to context.getString(R.string.custom_bgm_all)
        )
        val bgmIdMap = mutableMapOf<CustomBgmMode, Int>()
        val bgmValMap = mutableMapOf<Int, CustomBgmMode>()
        for ((mode, label) in bgmOptions) {
            val btn = RadioButton(context).apply {
                id = View.generateViewId()
                text = label
                textSize = 14f
                setTextColor(Color.rgb(232, 238, 248))
                buttonTintList = bgmTint
                minHeight = (40 * dp).toInt()
                setPadding((4 * dp).toInt(), (4 * dp).toInt(), 0, (4 * dp).toInt())
            }
            bgmGroup.addView(btn)
            bgmIdMap[mode] = btn.id
            bgmValMap[btn.id] = mode
        }
        bgmGroup.check(bgmIdMap.getValue(settings.customBgmMode))
        bgmModeGroup = bgmGroup
        bgmModeButtons = bgmIdMap
        audioCard.addView(bgmGroup)

        // === Card 4: Controller / Gamepad (Optional) ===
        val padCard = createCard(context.getString(R.string.controller_section), dp)
        controllerStatusView = TextView(context).apply {
            text = getControllerStatus()
            textSize = 13f
            setTextColor(Color.rgb(186, 210, 240))
            setPadding(0, 0, 0, (4 * dp).toInt())
            padCard.addView(this)
        }
        val swPadEnabled = addSwitch(padCard, context.getString(R.string.controller_enable), settings.controllerEnabled, dp)
        val swPadHideTouch = addSwitch(padCard, context.getString(R.string.controller_hide_touch), settings.hideTouchOnController, dp)
        swPadHideTouch.isEnabled = swPadEnabled.isChecked
        swPadHideTouch.alpha = if (swPadEnabled.isChecked) 1.0f else 0.45f
        swPadEnabled.setOnCheckedChangeListener { _, isChecked ->
            swPadHideTouch.isEnabled = isChecked
            swPadHideTouch.alpha = if (isChecked) 1.0f else 0.45f
        }
        addSubHeader(padCard, context.getString(R.string.controller_stick_mode), dp)
        val selectedPadMode = padCard.radioChoice(
            settings.gamepadStickMode, dp,
            GamepadStickMode.ABSOLUTE to context.getString(R.string.controller_mode_abs),
            GamepadStickMode.RELATIVE to context.getString(R.string.controller_mode_rel)
        )
        padCard.addView(TextView(context).apply {
            text = context.getString(R.string.controller_mapping_hint)
            textSize = 12f
            setTextColor(Color.rgb(154, 174, 206))
            setPadding(0, (6 * dp).toInt(), 0, 0)
        })

        // === Card 5: Controls & Firing ===
        val ctrlCard = createCard(context.getString(R.string.controls), dp)

        val sensLabel = TextView(context).apply {
            text = context.getString(R.string.sensitivity, settings.sensitivity)
            textSize = 14f
            setTextColor(Color.rgb(232, 238, 248))
            setPadding(0, (4 * dp).toInt(), 0, (2 * dp).toInt())
        }
        val sensBar = SeekBar(context).apply {
            max = 54
            progress = ((settings.sensitivity - 0.30f) / 0.05f).toInt().coerceIn(0, 54)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, f: Boolean) {
                    val v = 0.30f + p * 0.05f
                    settings.sensitivity = v
                    sensLabel.text = context.getString(R.string.sensitivity, v)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        ctrlCard.addView(sensLabel); ctrlCard.addView(sensBar)

        addSubHeader(ctrlCard, context.getString(R.string.fire_mode), dp)
        val selectedFire = ctrlCard.radioChoice(
            settings.fireMode, dp,
            FireMode.TOUCH_AUTO to context.getString(R.string.touch_fire),
            FireMode.ALWAYS_AUTO to context.getString(R.string.always_fire),
            FireMode.MANUAL to context.getString(R.string.manual_fire)
        )

        addSubHeader(ctrlCard, context.getString(R.string.controls), dp)
        val selectedCtrl = ctrlCard.radioChoice(
            settings.controlMode, dp,
            ControlMode.RELATIVE_DRAG to context.getString(R.string.drag),
            ControlMode.VIRTUAL_STICK to context.getString(R.string.stick),
            ControlMode.DIRECT_TRACKING to context.getString(R.string.direct)
        )

        addSubHeader(ctrlCard, context.getString(R.string.tuning), dp)
        val dzLabel = TextView(context).apply {
            text = context.getString(R.string.deadzone, (settings.deadzone * 100).toInt())
            textSize = 13.5f
            setTextColor(Color.rgb(218, 228, 245))
        }
        val dzBar = SeekBar(context).apply {
            max = 25
            progress = (settings.deadzone * 100f).toInt()
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, f: Boolean) {
                    settings.deadzone = p / 100f
                    dzLabel.text = context.getString(R.string.deadzone, p)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        ctrlCard.addView(dzLabel); ctrlCard.addView(dzBar)

        val opLabel = TextView(context).apply {
            text = context.getString(R.string.opacity, (settings.overlayOpacity * 100).toInt())
            textSize = 13.5f
            setTextColor(Color.rgb(218, 228, 245))
            setPadding(0, (8 * dp).toInt(), 0, 0)
        }
        val opBar = SeekBar(context).apply {
            max = 80
            progress = ((settings.overlayOpacity - 0.2f) * 100f).toInt()
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, f: Boolean) {
                    val v = 0.2f + p / 100f
                    settings.overlayOpacity = v
                    opLabel.text = context.getString(R.string.opacity, (v * 100).toInt())
                    onOpacityChanged()
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        ctrlCard.addView(opLabel); ctrlCard.addView(opBar)

        val swInvertY = addSwitch(ctrlCard, context.getString(R.string.invert), settings.invertY, dp)

        // Commit selections cleanly when Resume / Back is pressed
        applyAction = {
            settings.widescreen = swWidescreen.isChecked
            settings.widescreenCullingFix = swCullFix.isChecked
            settings.hiRes = swHiRes.isChecked
            settings.fpsMode = selectedFps()
            settings.crtShader = selectedCrt()
            settings.bezelStyle = selectedBezel()
            settings.orientationMode = selectedOrient()
            settings.integerScaling = swInteger.isChecked
            settings.nearestFilter = swNearest.isChecked
            settings.customBgmMode = bgmValMap[bgmGroup.checkedRadioButtonId] ?: settings.customBgmMode
            settings.fireMode = selectedFire()
            settings.controlMode = selectedCtrl()
            settings.invertY = swInvertY.isChecked
            settings.controllerEnabled = swPadEnabled.isChecked
            settings.hideTouchOnController = swPadHideTouch.isChecked
            settings.gamepadStickMode = selectedPadMode()
        }
    }
}
