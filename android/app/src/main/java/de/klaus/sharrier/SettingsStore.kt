package de.klaus.sharrier

import android.content.Context

enum class ControlMode {
    RELATIVE_DRAG,
    VIRTUAL_STICK,
    DIRECT_TRACKING
}

enum class GamepadStickMode {
    ABSOLUTE, // Arcade 1:1 (stick deflection maps directly to Harrier position)
    RELATIVE  // Console / Mega Drive style (stick/D-Pad steers smoothly & holds position)
}

enum class FireMode {
    TOUCH_AUTO,
    ALWAYS_AUTO,
    MANUAL
}

enum class CrtShaderMode(val id: Int) {
    OFF(0),
    CRT_LOTTES(1),
    CRT_GEOM(2),
    CRT_SCANLINES(3)
}

enum class BezelStyle(val id: Int) {
    DELUXE_COCKPIT(0),
    ARCADE_CABINET(1),
    MINIMAL_CRT(2),
    OFF(3)
}

enum class OrientationMode {
    AUTO,
    PORTRAIT,
    LANDSCAPE
}

enum class FpsMode(val targetHz: Int) {
    AUTO(0),
    FPS_120(120),
    FPS_90(90),
    FPS_60(60)
}

enum class CustomBgmMode(val id: Int) {
    OFF(0),
    MAIN_THEME(1), // Per-slot mode: Main, Boss, Bonus (empty slots keep original music)
    ALL_BGM(2)     // Replace all BGM (Boss/Bonus slots or fallback to Main track)
}

enum class BgmSlot(val bit: Int, val fileName: String) {
    MAIN(1, "custom_bgm_track"),
    BOSS(2, "custom_bgm_boss"),
    BONUS(4, "custom_bgm_bonus")
}

class SettingsStore(context: Context) {
    private val prefs = context.getSharedPreferences("sharrier_settings", Context.MODE_PRIVATE)

    var controlMode: ControlMode
        get() {
            val raw = prefs.getString("control_mode", ControlMode.RELATIVE_DRAG.name)
            return runCatching {
                ControlMode.valueOf(raw ?: ControlMode.RELATIVE_DRAG.name)
            }.getOrDefault(ControlMode.RELATIVE_DRAG)
        }
        set(value) { prefs.edit().putString("control_mode", value.name).apply() }

    var fireMode: FireMode
        get() = runCatching {
            FireMode.valueOf(prefs.getString("fire_mode", FireMode.TOUCH_AUTO.name)!!)
        }.getOrDefault(FireMode.TOUCH_AUTO)
        set(value) { prefs.edit().putString("fire_mode", value.name).apply() }

    var crtShader: CrtShaderMode
        get() = runCatching {
            CrtShaderMode.valueOf(prefs.getString("crt_shader", CrtShaderMode.CRT_LOTTES.name)!!)
        }.getOrDefault(CrtShaderMode.CRT_LOTTES)
        set(value) { prefs.edit().putString("crt_shader", value.name).apply() }

    var bezelStyle: BezelStyle
        get() = runCatching {
            BezelStyle.valueOf(prefs.getString("bezel_style_v2", BezelStyle.DELUXE_COCKPIT.name)!!)
        }.getOrDefault(BezelStyle.DELUXE_COCKPIT)
        set(value) { prefs.edit().putString("bezel_style_v2", value.name).apply() }

    var orientationMode: OrientationMode
        get() = runCatching {
            OrientationMode.valueOf(prefs.getString("orientation_mode", OrientationMode.AUTO.name)!!)
        }.getOrDefault(OrientationMode.AUTO)
        set(value) { prefs.edit().putString("orientation_mode", value.name).apply() }

    // Drag sensitivity: 0.30x .. 3.00x (1.00x = exact 1:1 follow)
    var sensitivity: Float
        get() = prefs.getFloat("sensitivity", 1.0f).coerceIn(0.30f, 3.00f)
        set(value) { prefs.edit().putFloat("sensitivity", value.coerceIn(0.30f, 3.00f)).apply() }

    var deadzone: Float
        get() = prefs.getFloat("deadzone", 0.04f).coerceIn(0.0f, 0.25f)
        set(value) { prefs.edit().putFloat("deadzone", value.coerceIn(0.0f, 0.25f)).apply() }

    var invertY: Boolean
        get() = prefs.getBoolean("invert_y", false)
        set(value) { prefs.edit().putBoolean("invert_y", value).apply() }

    var controllerEnabled: Boolean
        get() = prefs.getBoolean("controller_enabled", true)
        set(value) { prefs.edit().putBoolean("controller_enabled", value).apply() }

    var gamepadStickMode: GamepadStickMode
        get() = runCatching {
            GamepadStickMode.valueOf(prefs.getString("gamepad_stick_mode", GamepadStickMode.ABSOLUTE.name)!!)
        }.getOrDefault(GamepadStickMode.ABSOLUTE)
        set(value) { prefs.edit().putString("gamepad_stick_mode", value.name).apply() }

    var hideTouchOnController: Boolean
        get() = prefs.getBoolean("hide_touch_on_controller", true)
        set(value) { prefs.edit().putBoolean("hide_touch_on_controller", value).apply() }

    var integerScaling: Boolean
        get() = prefs.getBoolean("integer_scaling", false)
        set(value) { prefs.edit().putBoolean("integer_scaling", value).apply() }

    var nearestFilter: Boolean
        get() = prefs.getBoolean("nearest_filter", true)
        set(value) { prefs.edit().putBoolean("nearest_filter", value).apply() }

    var overlayOpacity: Float
        get() = prefs.getFloat("overlay_opacity", 0.78f).coerceIn(0.2f, 1.0f)
        set(value) { prefs.edit().putFloat("overlay_opacity", value.coerceIn(0.2f, 1.0f)).apply() }

    var widescreen: Boolean
        get() = prefs.getBoolean("widescreen", true)
        set(value) { prefs.edit().putBoolean("widescreen", value).apply() }

    var widescreenCullingFix: Boolean
        get() = prefs.getBoolean("widescreen_culling_fix", true)
        set(value) { prefs.edit().putBoolean("widescreen_culling_fix", value).apply() }

    var hiRes: Boolean
        get() = prefs.getBoolean("hi_res", true)
        set(value) { prefs.edit().putBoolean("hi_res", value).apply() }

    var fpsMode: FpsMode
        get() = runCatching {
            FpsMode.valueOf(prefs.getString("fps_mode", FpsMode.AUTO.name)!!)
        }.getOrDefault(FpsMode.AUTO)
        set(value) { prefs.edit().putString("fps_mode", value.name).apply() }

    var volMaster: Float
        get() = prefs.getFloat("vol_master", 1.0f).coerceIn(0.0f, 1.0f)
        set(value) { prefs.edit().putFloat("vol_master", value.coerceIn(0.0f, 1.0f)).apply() }

    var volFm: Float
        get() = prefs.getFloat("vol_fm", 1.0f).coerceIn(0.0f, 1.5f)
        set(value) { prefs.edit().putFloat("vol_fm", value.coerceIn(0.0f, 1.5f)).apply() }

    var volSsg: Float
        get() = prefs.getFloat("vol_ssg", 1.0f).coerceIn(0.0f, 1.5f)
        set(value) { prefs.edit().putFloat("vol_ssg", value.coerceIn(0.0f, 1.5f)).apply() }

    var volPcm: Float
        get() = prefs.getFloat("vol_pcm", 1.0f).coerceIn(0.0f, 1.5f)
        set(value) { prefs.edit().putFloat("vol_pcm", value.coerceIn(0.0f, 1.5f)).apply() }

    var volCustomBgm: Float
        get() = prefs.getFloat("vol_custom_bgm", 0.85f).coerceIn(0.0f, 1.0f)
        set(value) { prefs.edit().putFloat("vol_custom_bgm", value.coerceIn(0.0f, 1.0f)).apply() }

    var customBgmMode: CustomBgmMode
        get() = runCatching {
            CustomBgmMode.valueOf(prefs.getString("custom_bgm_mode", CustomBgmMode.OFF.name)!!)
        }.getOrDefault(CustomBgmMode.OFF)
        set(value) { prefs.edit().putString("custom_bgm_mode", value.name).apply() }

    var customBgmName: String
        get() = prefs.getString("custom_bgm_name", "") ?: ""
        set(value) { prefs.edit().putString("custom_bgm_name", value).apply() }

    var customBgmBossName: String
        get() = prefs.getString("custom_bgm_boss_name", "") ?: ""
        set(value) { prefs.edit().putString("custom_bgm_boss_name", value).apply() }

    var customBgmBonusName: String
        get() = prefs.getString("custom_bgm_bonus_name", "") ?: ""
        set(value) { prefs.edit().putString("custom_bgm_bonus_name", value).apply() }

    fun getCustomBgmName(slot: BgmSlot): String = when (slot) {
        BgmSlot.MAIN -> customBgmName
        BgmSlot.BOSS -> customBgmBossName
        BgmSlot.BONUS -> customBgmBonusName
    }

    fun setCustomBgmName(slot: BgmSlot, name: String) {
        when (slot) {
            BgmSlot.MAIN -> customBgmName = name
            BgmSlot.BOSS -> customBgmBossName = name
            BgmSlot.BONUS -> customBgmBonusName = name
        }
    }
}
