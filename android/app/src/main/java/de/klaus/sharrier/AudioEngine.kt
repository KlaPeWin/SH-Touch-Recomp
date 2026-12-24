package de.klaus.sharrier

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.os.Process
import java.util.concurrent.atomic.AtomicBoolean

class AudioEngine {
    private val sampleRate = 44100
    private val chunkFrames = 512

    // Each start() gets its own run-token so a slow-to-die old thread can never
    // be revived by a quick stop()/start() sequence (which caused duplicate audio threads).
    private var token: AtomicBoolean? = null
    private var thread: Thread? = null

    @Synchronized
    fun start() {
        if (token?.get() == true) return
        // Make sure an old thread is really gone before starting a new one
        thread?.let { runCatching { it.join(2000) } }
        thread = null

        val myToken = AtomicBoolean(true)
        token = myToken
        thread = Thread({
            Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO)
            val minBytes = AudioTrack.getMinBufferSize(
                sampleRate,
                AudioFormat.CHANNEL_OUT_STEREO,
                AudioFormat.ENCODING_PCM_16BIT
            )
            val bufBytes = maxOf(minBytes, chunkFrames * 4 * 2)
            val track = AudioTrack.Builder()
                .setAudioAttributes(
                    AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_GAME)
                        .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                        .build()
                )
                .setAudioFormat(
                    AudioFormat.Builder()
                        .setSampleRate(sampleRate)
                        .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                        .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .build()
                )
                .setTransferMode(AudioTrack.MODE_STREAM)
                .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
                .setBufferSizeInBytes(bufBytes)
                .build()

            val pcm = ShortArray(chunkFrames * 2)
            track.play()
            try {
                while (myToken.get()) {
                    NativeBridge.nativePullAudio(pcm, chunkFrames)
                    track.write(pcm, 0, pcm.size)
                }
            } finally {
                // pause+flush first so a blocked write() returns immediately
                runCatching { track.pause() }
                runCatching { track.flush() }
                runCatching { track.stop() }
                track.release()
            }
        }, "SpaceHarrierAudio").apply { start() }
    }

    @Synchronized
    fun stop() {
        val t = token ?: return
        t.set(false)
        token = null
        // Do not block the UI thread for long; start() waits for the old thread anyway.
        thread?.let { runCatching { it.join(300) } }
    }
}
