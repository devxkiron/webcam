package com.phonecam.app.media

import android.annotation.SuppressLint
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaRecorder
import android.util.Log
import java.util.concurrent.atomic.AtomicBoolean

class AudioCapture(
    private val sampleRate: Int = 48000,
    private val onAudioChunk: (pcmData: ByteArray, timestampUs: Long) -> Unit
) {
    companion object {
        private const val TAG = "AudioCapture"
        const val CHANNELS = 1
        private const val FRAME_SAMPLES = 960 // 20 ms at 48 kHz
        private const val CHUNK_BYTES = FRAME_SAMPLES * 2 // 16-bit PCM
    }

    private var audioRecord: AudioRecord? = null
    private var captureThread: Thread? = null
    private val isRunning = AtomicBoolean(false)
    val isMuted = AtomicBoolean(false)

    @SuppressLint("MissingPermission")
    fun start() {
        if (isRunning.getAndSet(true)) return

        val minBufSize = AudioRecord.getMinBufferSize(
            sampleRate,
            AudioFormat.CHANNEL_IN_MONO,
            AudioFormat.ENCODING_PCM_16BIT
        )
        val bufferSize = maxOf(minBufSize, CHUNK_BYTES * 4)

        audioRecord = AudioRecord(
            MediaRecorder.AudioSource.MIC,
            sampleRate,
            AudioFormat.CHANNEL_IN_MONO,
            AudioFormat.ENCODING_PCM_16BIT,
            bufferSize
        )

        if (audioRecord?.state != AudioRecord.STATE_INITIALIZED) {
            Log.e(TAG, "AudioRecord failed to initialize")
            isRunning.set(false)
            audioRecord?.release()
            audioRecord = null
            return
        }

        audioRecord?.startRecording()
        captureThread = Thread({
            val buffer = ByteArray(CHUNK_BYTES)
            val silence = ByteArray(CHUNK_BYTES)
            while (isRunning.get()) {
                val read = audioRecord?.read(buffer, 0, buffer.size) ?: -1
                if (read > 0) {
                    val timestampUs = System.nanoTime() / 1000L
                    if (isMuted.get()) {
                        onAudioChunk(silence, timestampUs)
                    } else if (read == buffer.size) {
                        onAudioChunk(buffer.copyOf(), timestampUs)
                    } else {
                        onAudioChunk(buffer.copyOf(read), timestampUs)
                    }
                }
            }
        }, "PhoneCam-Audio").apply { start() }
    }

    fun stop() {
        if (!isRunning.getAndSet(false)) return
        try {
            captureThread?.join(500)
        } catch (_: InterruptedException) {
        }
        captureThread = null
        try {
            audioRecord?.stop()
        } catch (_: Exception) {
        }
        try {
            audioRecord?.release()
        } catch (_: Exception) {
        }
        audioRecord = null
    }
}
