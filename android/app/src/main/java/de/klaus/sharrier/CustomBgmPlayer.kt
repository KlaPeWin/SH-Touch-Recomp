package de.klaus.sharrier

import android.content.Context
import android.media.AudioAttributes
import android.media.MediaPlayer
import android.net.Uri
import android.provider.OpenableColumns
import java.io.File

/**
 * Bring-Your-Own Custom BGM player backed by Android MediaPlayer.
 * Copies the user-selected audio file (MP3/OGG/M4A/FLAC/WAV) into app-private storage
 * and syncs playback cleanly with the emulated Space Harrier Z80 BGM state.
 */
class CustomBgmPlayer(context: Context) {
    val trackFile: File = File(context.filesDir, "custom_bgm_track")
    private val tmpFile: File = File(context.filesDir, "custom_bgm_track.tmp")

    private var player: MediaPlayer? = null
    private var prepared: Boolean = false
    private var currentVol: Float = 0.85f
    private var lastBgmState: Int = 0

    fun hasTrack(): Boolean = trackFile.exists() && trackFile.length() > 0L

    fun importFromUri(context: Context, uri: Uri): Result<String> = runCatching {
        val displayName = queryDisplayName(context, uri) ?: "Custom BGM"
        if (tmpFile.exists()) tmpFile.delete()
        context.contentResolver.openInputStream(uri)?.use { input ->
            tmpFile.outputStream().use { output ->
                input.copyTo(output)
            }
        } ?: error("Cannot open audio stream")
        if (tmpFile.length() == 0L) {
            tmpFile.delete()
            error("Audio file is empty")
        }

        // Validate that MediaPlayer can decode this file before replacing the existing track
        val probe = MediaPlayer()
        try {
            probe.setAudioAttributes(buildAudioAttributes())
            probe.setDataSource(tmpFile.absolutePath)
            probe.prepare()
        } catch (t: Throwable) {
            runCatching { probe.release() }
            if (tmpFile.exists()) tmpFile.delete()
            throw t
        }
        runCatching { probe.release() }

        releasePlayer()
        if (trackFile.exists()) trackFile.delete()
        if (!tmpFile.renameTo(trackFile)) {
            tmpFile.copyTo(trackFile, overwrite = true)
            tmpFile.delete()
        }
        displayName
    }

    fun clearTrack() {
        releasePlayer()
        if (trackFile.exists()) trackFile.delete()
        if (tmpFile.exists()) tmpFile.delete()
    }

    fun setVolume(vol: Float) {
        currentVol = vol.coerceIn(0f, 1f)
        if (prepared) {
            runCatching { player?.setVolume(currentVol, currentVol) }
        }
    }

    fun updateForGameState(bgmState: Int, mode: CustomBgmMode, gameActive: Boolean) {
        lastBgmState = bgmState
        val shouldPlay = gameActive && hasTrack() && when (mode) {
            CustomBgmMode.OFF -> false
            CustomBgmMode.MAIN_THEME -> (bgmState == 1)
            CustomBgmMode.ALL_BGM -> (bgmState == 1 || bgmState == 2)
        }

        if (shouldPlay) {
            val mp = ensurePrepared() ?: return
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
                if (bgmState == 0 || (mode == CustomBgmMode.MAIN_THEME && bgmState == 2)) {
                    mp.seekTo(0)
                }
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
        lastBgmState = 0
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

    private fun ensurePrepared(): MediaPlayer? {
        if (!hasTrack()) return null
        if (prepared && player != null) return player
        releasePlayer()
        return runCatching {
            MediaPlayer().apply {
                setAudioAttributes(buildAudioAttributes())
                setDataSource(trackFile.absolutePath)
                isLooping = true
                prepare()
                setVolume(currentVol, currentVol)
                player = this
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
