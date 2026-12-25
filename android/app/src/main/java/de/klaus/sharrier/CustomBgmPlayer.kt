package de.klaus.sharrier

import android.content.Context
import android.media.AudioAttributes
import android.media.MediaPlayer
import android.net.Uri
import android.provider.OpenableColumns
import java.io.File

/**
 * Bring-Your-Own Custom BGM player with dedicated Main Theme, Boss, and Bonus Stage slots.
 * Copies user-selected audio files (MP3/OGG/M4A/FLAC/WAV) into app-private storage and
 * switches playback cleanly based on the emulated Space Harrier Z80 BGM state.
 */
class CustomBgmPlayer(context: Context) {
    private val filesDir: File = context.filesDir

    private var player: MediaPlayer? = null
    private var activeSlot: BgmSlot? = null
    private var prepared: Boolean = false
    private var currentVol: Float = 0.85f

    fun trackFile(slot: BgmSlot): File = File(filesDir, slot.fileName)

    fun hasTrack(slot: BgmSlot): Boolean {
        val f = trackFile(slot)
        return f.exists() && f.length() > 0L
    }

    fun slotsMask(): Int {
        var mask = 0
        for (slot in BgmSlot.entries) {
            if (hasTrack(slot)) mask = mask or slot.bit
        }
        return mask
    }

    fun importFromUri(context: Context, slot: BgmSlot, uri: Uri): Result<String> = runCatching {
        val displayName = queryDisplayName(context, uri) ?: "Custom BGM"
        val dst = trackFile(slot)
        val tmp = File(filesDir, "${slot.fileName}.tmp")
        if (tmp.exists()) tmp.delete()

        context.contentResolver.openInputStream(uri)?.use { input ->
            tmp.outputStream().use { output ->
                input.copyTo(output)
            }
        } ?: error("Cannot open audio stream")
        if (tmp.length() == 0L) {
            tmp.delete()
            error("Audio file is empty")
        }

        // Validate that MediaPlayer can decode this file before replacing the existing slot
        val probe = MediaPlayer()
        try {
            probe.setAudioAttributes(buildAudioAttributes())
            probe.setDataSource(tmp.absolutePath)
            probe.prepare()
        } catch (t: Throwable) {
            runCatching { probe.release() }
            if (tmp.exists()) tmp.delete()
            throw t
        }
        runCatching { probe.release() }

        if (activeSlot == slot) {
            releasePlayer()
        }
        if (dst.exists()) dst.delete()
        if (!tmp.renameTo(dst)) {
            tmp.copyTo(dst, overwrite = true)
            tmp.delete()
        }
        displayName
    }

    fun clearTrack(slot: BgmSlot) {
        if (activeSlot == slot) {
            releasePlayer()
        }
        val dst = trackFile(slot)
        val tmp = File(filesDir, "${slot.fileName}.tmp")
        if (dst.exists()) dst.delete()
        if (tmp.exists()) tmp.delete()
    }

    fun setVolume(vol: Float) {
        currentVol = vol.coerceIn(0f, 1f)
        if (prepared) {
            runCatching { player?.setVolume(currentVol, currentVol) }
        }
    }

    /**
     * Exact mirror of C++ Machine::should_mute_bgm_state():
     *   bgmState: 0=Stopped, 1=MainTheme, 2=Boss, 3=Bonus, 4=OtherBgm
     */
    private fun resolveTargetSlot(bgmState: Int, mode: CustomBgmMode): BgmSlot? = when (mode) {
        CustomBgmMode.OFF -> null
        CustomBgmMode.MAIN_THEME -> when (bgmState) {
            1 -> BgmSlot.MAIN.takeIf { hasTrack(it) }
            2 -> BgmSlot.BOSS.takeIf { hasTrack(it) }
            3 -> BgmSlot.BONUS.takeIf { hasTrack(it) }
            else -> null
        }
        CustomBgmMode.ALL_BGM -> when (bgmState) {
            1 -> BgmSlot.MAIN.takeIf { hasTrack(it) }
            2 -> BgmSlot.BOSS.takeIf { hasTrack(it) } ?: BgmSlot.MAIN.takeIf { hasTrack(it) }
            3 -> BgmSlot.BONUS.takeIf { hasTrack(it) } ?: BgmSlot.MAIN.takeIf { hasTrack(it) }
            4 -> BgmSlot.MAIN.takeIf { hasTrack(it) }
            else -> null
        }
    }

    fun updateForGameState(bgmState: Int, mode: CustomBgmMode, gameActive: Boolean) {
        if (!gameActive) {
            pauseForUi()
            return
        }

        val targetSlot = resolveTargetSlot(bgmState, mode)
        if (targetSlot != null) {
            val mp = ensurePrepared(targetSlot) ?: return
            runCatching {
                mp.setVolume(currentVol, currentVol)
                if (!mp.isPlaying) {
                    mp.start()
                }
            }
        } else {
            val mp = player ?: return
            if (!prepared) return
            runCatching {
                if (mp.isPlaying) mp.pause()
                mp.seekTo(0)
            }
        }
    }

    fun pauseForUi() {
        val mp = player ?: return
        if (!prepared) return
        runCatching {
            if (mp.isPlaying) mp.pause()
        }
    }

    fun stopAndReset() {
        val mp = player ?: return
        if (!prepared) return
        runCatching {
            if (mp.isPlaying) mp.pause()
            mp.seekTo(0)
        }
    }

    fun release() {
        releasePlayer()
    }

    private fun ensurePrepared(slot: BgmSlot): MediaPlayer? {
        val f = trackFile(slot)
        if (!f.exists() || f.length() == 0L) return null
        if (prepared && activeSlot == slot && player != null) return player
        releasePlayer()
        return runCatching {
            MediaPlayer().apply {
                setAudioAttributes(buildAudioAttributes())
                setDataSource(f.absolutePath)
                isLooping = true
                prepare()
                setVolume(currentVol, currentVol)
                player = this
                activeSlot = slot
                prepared = true
            }
        }.getOrElse {
            releasePlayer()
            null
        }
    }

    private fun releasePlayer() {
        val mp = player
        player = null
        activeSlot = null
        prepared = false
        if (mp != null) {
            runCatching {
                if (mp.isPlaying) mp.stop()
            }
            runCatching { mp.release() }
        }
    }

    private fun buildAudioAttributes(): AudioAttributes =
        AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_GAME)
            .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
            .build()

    private fun queryDisplayName(context: Context, uri: Uri): String? = runCatching {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
            ?.use { cursor ->
                if (cursor.moveToFirst()) {
                    val idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    if (idx >= 0) cursor.getString(idx) else null
                } else null
            }
    }.getOrNull()
}
