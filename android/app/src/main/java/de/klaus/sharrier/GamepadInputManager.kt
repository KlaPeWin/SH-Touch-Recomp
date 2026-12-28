package de.klaus.sharrier

import android.content.Context
import android.hardware.input.InputManager
import android.os.Handler
import android.os.Looper
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * Optional Android Bluetooth/USB gamepad & joystick input handler for Space Harrier.
 * Supports hot-plug detection, deadzone + expo curves, Arcade 1:1 (Absolute) and
 * Mega Drive style (Relative) steering, and seamless coexistence with touch controls.
 *
 * Default mapping (matching the Windows PC port):
 *   - Left Stick / D-Pad: Move Harrier
 *   - A / R1 / RT: Fire (also acts as Start outside active gameplay)
 *   - X: Toggle continuous Auto-Fire
 *   - B / LT: Hold Auto-Fire
 *   - Y: Start
 *   - Select / L1: Insert Coin
 *   - Start / Guide: Pause Menu (toggle)
 */
class GamepadInputManager(
    context: Context,
    private val settings: SettingsStore,
    private val onConnectionChanged: (connected: Boolean, deviceName: String) -> Unit,
    private val onPauseMenuToggle: () -> Unit,
    private val onGamepadActivity: () -> Unit,
    private val onAutoFireToggled: (enabled: Boolean) -> Unit = {}
) {
    private val inputManager = context.getSystemService(Context.INPUT_SERVICE) as InputManager
    private val lock = Any()

    @Volatile
    var isConnected: Boolean = false
        private set

    @Volatile
    var connectedDeviceName: String = ""
        private set

    private var stickX: Float = 0f
    private var stickY: Float = 0f
    private var hatX: Float = 0f
    private var hatY: Float = 0f
    private var dpadLeft: Boolean = false
    private var dpadRight: Boolean = false
    private var dpadUp: Boolean = false
    private var dpadDown: Boolean = false

    private var fireDown: Boolean = false
    private var rtDown: Boolean = false
    private var bAutoHold: Boolean = false
    private var ltDown: Boolean = false
    private var autoFireLatched: Boolean = false
    private var coinDown: Boolean = false
    private var startDown: Boolean = false
    private var coinPulseUntilMs: Long = 0L
    private var startPulseUntilMs: Long = 0L

    private var pilotX: Float = 0f
    private var pilotY: Float = 0.2f
    private var dpadMoved: Boolean = false
    private var autoFirePhase: Int = 0

    private val deviceListener = object : InputManager.InputDeviceListener {
        override fun onInputDeviceAdded(deviceId: Int) = refreshDevices()
        override fun onInputDeviceRemoved(deviceId: Int) = refreshDevices()
        override fun onInputDeviceChanged(deviceId: Int) = refreshDevices()
    }

    fun register() {
        inputManager.registerInputDeviceListener(deviceListener, Handler(Looper.getMainLooper()))
        refreshDevices()
    }

    fun unregister() {
        runCatching { inputManager.unregisterInputDeviceListener(deviceListener) }
    }

    private fun isGamepadDevice(device: InputDevice?): Boolean {
        if (device == null || device.isVirtual) return false
        val src = device.sources
        val hasGamepad = (src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
        val hasJoystick = (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
        return hasGamepad || hasJoystick
    }

    fun refreshDevices() {
        var foundName = ""
        for (id in InputDevice.getDeviceIds()) {
            val dev = InputDevice.getDevice(id)
            if (isGamepadDevice(dev)) {
                foundName = dev?.name?.trim().orEmpty().ifEmpty { "Gamepad" }
                break
            }
        }
        val nowConnected = foundName.isNotEmpty()
        val changed = (nowConnected != isConnected) || (foundName != connectedDeviceName)
        isConnected = nowConnected
        connectedDeviceName = foundName
        if (!nowConnected) {
            releaseAll()
        }
        if (changed) {
            onConnectionChanged(nowConnected, foundName)
        }
    }

    private fun isControllerSource(source: Int): Boolean {
        return (source and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
               (source and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK ||
               (source and InputDevice.SOURCE_DPAD) == InputDevice.SOURCE_DPAD
    }

    private fun applyDeadzoneAndExpo(raw: Float, device: InputDevice?, axis: Int): Float {
        val v = raw.coerceIn(-1f, 1f)
        val deviceFlat = device?.getMotionRange(axis, InputDevice.SOURCE_JOYSTICK)?.flat ?: 0f
        val dz = maxOf(settings.deadzone, deviceFlat).coerceIn(0.04f, 0.35f)
        val av = abs(v)
        if (av <= dz) return 0f
        val mag = ((av - dz) / (1f - dz).coerceAtLeast(0.0001f)).coerceIn(0f, 1f)
        val expo = 0.20f
        val curved = (1f - expo) * mag + expo * mag * mag * mag
        return if (v < 0f) -curved else curved
    }

    fun handleMotionEvent(event: MotionEvent): Boolean {
        if (!settings.controllerEnabled) return false
        if ((event.source and InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return false
        if (event.actionMasked != MotionEvent.ACTION_MOVE) return false

        val dev = event.device
        val nx = applyDeadzoneAndExpo(event.getAxisValue(MotionEvent.AXIS_X), dev, MotionEvent.AXIS_X)
        val ny = applyDeadzoneAndExpo(event.getAxisValue(MotionEvent.AXIS_Y), dev, MotionEvent.AXIS_Y)
        val hx = event.getAxisValue(MotionEvent.AXIS_HAT_X)
        val hy = event.getAxisValue(MotionEvent.AXIS_HAT_Y)
        val rt = maxOf(
            event.getAxisValue(MotionEvent.AXIS_RTRIGGER),
            event.getAxisValue(MotionEvent.AXIS_GAS)
        ) > 0.35f
        val lt = maxOf(
            event.getAxisValue(MotionEvent.AXIS_LTRIGGER),
            event.getAxisValue(MotionEvent.AXIS_BRAKE)
        ) > 0.35f

        val active = (nx != 0f || ny != 0f || abs(hx) > 0.5f || abs(hy) > 0.5f || rt || lt)
        synchronized(lock) {
            stickX = nx
            stickY = ny
            hatX = if (abs(hx) > 0.5f) (if (hx < 0f) -1f else 1f) else 0f
            hatY = if (abs(hy) > 0.5f) (if (hy < 0f) -1f else 1f) else 0f
            rtDown = rt
            ltDown = lt
        }
        if (active) onGamepadActivity()
        return true
    }

    fun handleKeyEvent(event: KeyEvent): Boolean {
        if (!settings.controllerEnabled) return false
        val code = event.keyCode
        // Never intercept system hardware volume or power buttons
        if (code == KeyEvent.KEYCODE_VOLUME_UP ||
            code == KeyEvent.KEYCODE_VOLUME_DOWN ||
            code == KeyEvent.KEYCODE_VOLUME_MUTE ||
            code == KeyEvent.KEYCODE_POWER
        ) {
            return false
        }
        if (!isControllerSource(event.source)) return false

        val isDown = (event.action == KeyEvent.ACTION_DOWN)
        val isUp = (event.action == KeyEvent.ACTION_UP)
        if (!isDown && !isUp) return false
        val isFirstDown = isDown && event.repeatCount == 0
        val now = System.currentTimeMillis()

        var handled = true
        var toggleMenu = false
        var toggleAfState: Boolean? = null

        synchronized(lock) {
            when (code) {
                KeyEvent.KEYCODE_DPAD_LEFT -> dpadLeft = isDown
                KeyEvent.KEYCODE_DPAD_RIGHT -> dpadRight = isDown
                KeyEvent.KEYCODE_DPAD_UP -> dpadUp = isDown
                KeyEvent.KEYCODE_DPAD_DOWN -> dpadDown = isDown

                KeyEvent.KEYCODE_BUTTON_A,
                KeyEvent.KEYCODE_BUTTON_R1,
                KeyEvent.KEYCODE_BUTTON_R2 -> {
                    fireDown = isDown
                }

                KeyEvent.KEYCODE_BUTTON_X -> {
                    if (isFirstDown) {
                        autoFireLatched = !autoFireLatched
                        toggleAfState = autoFireLatched
                    }
                }

                KeyEvent.KEYCODE_BUTTON_B -> {
                    // Consume BUTTON_B during gameplay so it never triggers Android Back
                    bAutoHold = isDown
                }

                KeyEvent.KEYCODE_BUTTON_Y -> {
                    startDown = isDown
                    if (isFirstDown) {
                        startPulseUntilMs = now + 180L
                    }
                }

                KeyEvent.KEYCODE_BUTTON_SELECT,
                KeyEvent.KEYCODE_BUTTON_L1 -> {
                    coinDown = isDown
                    if (isFirstDown) {
                        coinPulseUntilMs = now + 180L
                    }
                }

                KeyEvent.KEYCODE_BUTTON_START,
                KeyEvent.KEYCODE_BUTTON_MODE -> {
                    if (isFirstDown) {
                        toggleMenu = true
                    }
                }

                else -> handled = false
            }
        }

        if (handled && isDown && !toggleMenu) {
            onGamepadActivity()
        }
        toggleAfState?.let { onAutoFireToggled(it) }
        if (toggleMenu) {
            onPauseMenuToggle()
        }
        return handled
    }

    fun releaseAll() {
        synchronized(lock) {
            stickX = 0f
            stickY = 0f
            hatX = 0f
            hatY = 0f
            dpadLeft = false
            dpadRight = false
            dpadUp = false
            dpadDown = false
            fireDown = false
            rtDown = false
            bAutoHold = false
            ltDown = false
            coinDown = false
            startDown = false
        }
    }

    fun resetPilotPosition() {
        synchronized(lock) {
            pilotX = 0f
            pilotY = 0.2f
            dpadMoved = false
            autoFireLatched = false
            autoFirePhase = 0
        }
    }

    fun passiveCoinStartMask(): Int {
        if (!settings.controllerEnabled || !isConnected) return 0
        val now = System.currentTimeMillis()
        synchronized(lock) {
            var mask = 0
            if (coinDown || now < coinPulseUntilMs) mask = mask or NativeBridge.BTN_COIN1
            if (startDown || now < startPulseUntilMs) mask = mask or NativeBridge.BTN_START
            return mask
        }
    }

    fun sampleInput(inGame: Boolean): Triple<Int, Int, Int> {
        val now = System.currentTimeMillis()
        val dt = 1f / 60f
        val sens = settings.sensitivity.coerceIn(0.30f, 3.00f)
        val invertY = settings.invertY
        val stickMode = settings.gamepadStickMode
        val fireMode = settings.fireMode

        synchronized(lock) {
            val analogActive = (stickX != 0f || stickY != 0f)
            val dxDigital = (if (dpadRight) 1f else 0f) - (if (dpadLeft) 1f else 0f) + hatX
            val dyDigital = (if (dpadDown) 1f else 0f) - (if (dpadUp) 1f else 0f) + hatY
            val digitalX = dxDigital.coerceIn(-1f, 1f)
            val digitalY = dyDigital.coerceIn(-1f, 1f)
            val digitalActive = (digitalX != 0f || digitalY != 0f)

            val effAnalogY = if (invertY) -stickY else stickY
            val effDigitalY = if (invertY) -digitalY else digitalY

            when (stickMode) {
                GamepadStickMode.ABSOLUTE -> {
                    if (analogActive) {
                        dpadMoved = false
                        pilotX = (stickX * sens).coerceIn(-1f, 1f)
                        pilotY = (effAnalogY * sens).coerceIn(-1f, 1f)
                    } else if (digitalActive) {
                        dpadMoved = true
                        pilotX = (pilotX + digitalX * 2.0f * sens * dt).coerceIn(-1f, 1f)
                        pilotY = (pilotY + effDigitalY * 2.0f * sens * dt).coerceIn(-1f, 1f)
                    } else if (!dpadMoved) {
                        pilotX = 0f
                        pilotY = 0f
                    }
                }
                GamepadStickMode.RELATIVE -> {
                    val inX = if (analogActive) stickX else digitalX
                    val inY = if (analogActive) effAnalogY else effDigitalY
                    pilotX = (pilotX + inX * 2.0f * sens * dt).coerceIn(-1f, 1f)
                    pilotY = (pilotY + inY * 2.0f * sens * dt).coerceIn(-1f, 1f)
                }
            }

            // Verified Space Harrier ADC range: X 0xE0=LEFT..0x20=RIGHT, Y 0xA0=TOP..0x60=BOTTOM
            val adcX = (128f - pilotX * 96f).roundToInt().coerceIn(0x20, 0xE0)
            val adcY = (128f - pilotY * 32f).roundToInt().coerceIn(0x60, 0xA0)

            var mask = 0
            val rawFire = fireDown || rtDown
            val autoActive = autoFireLatched || bAutoHold || ltDown || (fireMode == FireMode.ALWAYS_AUTO)
            val pulse = ((autoFirePhase++ and 3) < 2)
            if ((rawFire || autoActive) && pulse) {
                mask = mask or NativeBridge.BTN_FIRE
            }
            if (coinDown || now < coinPulseUntilMs) {
                mask = mask or NativeBridge.BTN_COIN1
            }
            if (startDown || now < startPulseUntilMs || (!inGame && rawFire)) {
                mask = mask or NativeBridge.BTN_START
            }
            return Triple(adcX, adcY, mask)
        }
    }
}
