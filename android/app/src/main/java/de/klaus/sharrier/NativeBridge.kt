package de.klaus.sharrier

object NativeBridge {
    const val BTN_FIRE    = 1 shl 0
    const val BTN_START   = 1 shl 1
    const val BTN_COIN1   = 1 shl 2
    const val BTN_SERVICE = 1 shl 3
    const val BTN_TEST    = 1 shl 4

    init {
        System.loadLibrary("sharrier_native")
    }

    external fun nativeInit(romZipBytes: ByteArray): String
    external fun nativeStepFrame(stickX: Int, stickY: Int, buttonsMask: Int, renderVideo: Boolean)
    external fun nativeSetVideoConfig(logicalW: Int, scale: Int, widescreen: Boolean, cullFix: Boolean)
    external fun nativeRenderInterpolated(alpha: Float)
    external fun nativeSetAudioConfig(
        master: Float,
        fm: Float,
        ssg: Float,
        pcm: Float,
        customBgmMode: Int,
        customBgmSlotsMask: Int
    )
    external fun nativePollBgmState(): Int
    external fun nativeIsInGame(): Boolean
    external fun nativePullAudio(outBuffer: ShortArray, numStereoFrames: Int): Int
    external fun nativeReset()
    external fun nativeSaveState(): ByteArray?
    external fun nativeLoadState(stateBytes: ByteArray): Boolean
    external fun nativeShutdown()
    external fun nativeGetStats(): String

    external fun nativeGlInit()
    external fun nativeGlSetConfig(
        viewW: Int, viewH: Int,
        gameX: Int, gameY: Int, gameW: Int, gameH: Int,
        bezelX: Int, bezelY: Int, bezelW: Int, bezelH: Int,
        nearestFilter: Boolean,
        crtMode: Int,
        bezelGlow: Boolean
    )
    external fun nativeGlRender()
}
