package com.phonecam.app.media

import android.annotation.SuppressLint
import android.content.Context
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.os.Handler
import android.os.HandlerThread
import android.util.Log
import android.util.Range
import android.view.Surface
import java.util.concurrent.atomic.AtomicBoolean

class VideoEncoder(
    private val context: Context,
    private val onEncodedFrame: (data: ByteArray, isKeyframe: Boolean, timestampUs: Long) -> Unit
) {
    companion object {
        private const val TAG = "VideoEncoder"
        private const val MIME_TYPE = MediaFormat.MIMETYPE_VIDEO_AVC
    }

    private val cameraManager = context.getSystemService(Context.CAMERA_SERVICE) as CameraManager
    private var cameraThread: HandlerThread? = null
    private var cameraHandler: Handler? = null
    private var encoderThread: HandlerThread? = null
    private var encoderHandler: Handler? = null

    private var cameraDevice: CameraDevice? = null
    private var captureSession: CameraCaptureSession? = null
    private var mediaCodec: MediaCodec? = null
    private var encoderSurface: Surface? = null
    private var previewSurface: Surface? = null

    private val isRunning = AtomicBoolean(false)
    private var currentCameraId: String? = null
    private var codecConfigBytes: ByteArray? = null

    var width: Int = 1280
        private set
    var height: Int = 720
        private set
    var fps: Int = 30
        private set
    var bitrate: Int = 2_500_000
        private set
    var useFrontCamera: Boolean = false
        private set
    var torchEnabled: Boolean = false
        private set

    fun setPreviewSurface(surface: Surface?) {
        previewSurface = surface
        if (isRunning.get()) {
            restart()
        }
    }

    fun start(
        width: Int = this.width,
        height: Int = this.height,
        fps: Int = this.fps,
        bitrate: Int = this.bitrate
    ) {
        this.width = width
        this.height = height
        this.fps = fps
        this.bitrate = bitrate

        if (isRunning.getAndSet(true)) return

        cameraThread = HandlerThread("PhoneCam-Camera").apply { start() }
        cameraHandler = Handler(cameraThread!!.looper)
        encoderThread = HandlerThread("PhoneCam-Encoder").apply { start() }
        encoderHandler = Handler(encoderThread!!.looper)

        setupEncoder()
        openCamera()
    }

    fun stop() {
        if (!isRunning.getAndSet(false)) return
        closeCamera()
        releaseEncoder()

        cameraThread?.quitSafely()
        cameraThread = null
        cameraHandler = null

        encoderThread?.quitSafely()
        encoderThread = null
        encoderHandler = null
    }

    fun restart() {
        val w = width
        val h = height
        val f = fps
        val b = bitrate
        stop()
        start(w, h, f, b)
    }

    fun switchCamera() {
        useFrontCamera = !useFrontCamera
        torchEnabled = false
        if (isRunning.get()) {
            restart()
        }
    }

    fun setTorch(enabled: Boolean) {
        torchEnabled = enabled && !useFrontCamera
        val session = captureSession ?: return
        val device = cameraDevice ?: return
        try {
            val builder = createCaptureRequestBuilder(device) ?: return
            session.setRepeatingRequest(builder.build(), null, cameraHandler)
        } catch (e: Exception) {
            Log.e(TAG, "Failed to update torch", e)
        }
    }

    private fun setupEncoder() {
        val format = MediaFormat.createVideoFormat(MIME_TYPE, width, height).apply {
            setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)
            setInteger(MediaFormat.KEY_BIT_RATE, bitrate)
            setInteger(MediaFormat.KEY_FRAME_RATE, fps)
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1)
            setInteger(MediaFormat.KEY_BITRATE_MODE, MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR)
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.N) {
                setInteger(MediaFormat.KEY_PRIORITY, 0) // Realtime priority
            }
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.Q) {
                setInteger(MediaFormat.KEY_MAX_B_FRAMES, 0) // Zero B-frame reordering delay
            }
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.R) {
                setInteger(MediaFormat.KEY_LOW_LATENCY, 1)
            }
        }

        mediaCodec = MediaCodec.createEncoderByType(MIME_TYPE).apply {
            setCallback(object : MediaCodec.Callback() {
                override fun onInputBufferAvailable(codec: MediaCodec, index: Int) {}

                override fun onOutputBufferAvailable(
                    codec: MediaCodec,
                    index: Int,
                    info: MediaCodec.BufferInfo
                ) {
                    if (!isRunning.get()) return
                    try {
                        val buffer = codec.getOutputBuffer(index)
                        if (buffer != null && info.size > 0) {
                            buffer.position(info.offset)
                            buffer.limit(info.offset + info.size)
                            val data = ByteArray(info.size)
                            buffer.get(data)

                            val isConfig = (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0
                            val isKeyFrame = (info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0

                            if (isConfig) {
                                codecConfigBytes = data
                                onEncodedFrame(data, true, info.presentationTimeUs)
                            } else if (isKeyFrame) {
                                val config = codecConfigBytes
                                if (config != null) {
                                    val combined = ByteArray(config.size + data.size)
                                    System.arraycopy(config, 0, combined, 0, config.size)
                                    System.arraycopy(data, 0, combined, config.size, data.size)
                                    onEncodedFrame(combined, true, info.presentationTimeUs)
                                } else {
                                    onEncodedFrame(data, true, info.presentationTimeUs)
                                }
                            } else {
                                onEncodedFrame(data, false, info.presentationTimeUs)
                            }
                        }
                        codec.releaseOutputBuffer(index, false)
                    } catch (e: Exception) {
                        Log.e(TAG, "Encoder output error", e)
                    }
                }

                override fun onError(codec: MediaCodec, e: MediaCodec.CodecException) {
                    Log.e(TAG, "MediaCodec error", e)
                }

                override fun onOutputFormatChanged(codec: MediaCodec, format: MediaFormat) {
                    Log.i(TAG, "Output format changed: $format")
                }
            }, encoderHandler)

            configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            encoderSurface = createInputSurface()
            start()
        }
    }

    private fun releaseEncoder() {
        try {
            mediaCodec?.stop()
        } catch (_: Exception) {
        }
        try {
            mediaCodec?.release()
        } catch (_: Exception) {
        }
        mediaCodec = null
        try {
            encoderSurface?.release()
        } catch (_: Exception) {
        }
        encoderSurface = null
        codecConfigBytes = null
    }

    @SuppressLint("MissingPermission")
    private fun openCamera() {
        val targetFacing = if (useFrontCamera) {
            CameraCharacteristics.LENS_FACING_FRONT
        } else {
            CameraCharacteristics.LENS_FACING_BACK
        }

        val cameraId = cameraManager.cameraIdList.firstOrNull { id ->
            val chars = cameraManager.getCameraCharacteristics(id)
            chars.get(CameraCharacteristics.LENS_FACING) == targetFacing
        } ?: cameraManager.cameraIdList.firstOrNull()

        if (cameraId == null) {
            Log.e(TAG, "No camera available")
            return
        }
        currentCameraId = cameraId

        cameraManager.openCamera(cameraId, object : CameraDevice.StateCallback() {
            override fun onOpened(camera: CameraDevice) {
                if (!isRunning.get()) {
                    camera.close()
                    return
                }
                cameraDevice = camera
                createCaptureSession(camera)
            }

            override fun onDisconnected(camera: CameraDevice) {
                camera.close()
                cameraDevice = null
            }

            override fun onError(camera: CameraDevice, error: Int) {
                Log.e(TAG, "Camera error: $error")
                camera.close()
                cameraDevice = null
            }
        }, cameraHandler)
    }

    private fun createCaptureSession(camera: CameraDevice) {
        val targets = mutableListOf<Surface>()
        encoderSurface?.let { targets.add(it) }
        previewSurface?.takeIf { it.isValid }?.let { targets.add(it) }

        if (targets.isEmpty()) return

        @Suppress("DEPRECATION")
        camera.createCaptureSession(targets, object : CameraCaptureSession.StateCallback() {
            override fun onConfigured(session: CameraCaptureSession) {
                if (!isRunning.get()) {
                    session.close()
                    return
                }
                captureSession = session
                val builder = createCaptureRequestBuilder(camera) ?: return
                session.setRepeatingRequest(builder.build(), null, cameraHandler)
            }

            override fun onConfigureFailed(session: CameraCaptureSession) {
                Log.e(TAG, "Capture session configure failed")
            }
        }, cameraHandler)
    }

    private fun createCaptureRequestBuilder(camera: CameraDevice): CaptureRequest.Builder? {
        val builder = camera.createCaptureRequest(CameraDevice.TEMPLATE_RECORD)
        encoderSurface?.let { builder.addTarget(it) }
        previewSurface?.takeIf { it.isValid }?.let { builder.addTarget(it) }

        builder.set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO)
        builder.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, Range(fps, fps))
        builder.set(
            CaptureRequest.FLASH_MODE,
            if (torchEnabled) CaptureRequest.FLASH_MODE_TORCH else CaptureRequest.FLASH_MODE_OFF
        )
        return builder
    }

    private fun closeCamera() {
        try {
            captureSession?.close()
        } catch (_: Exception) {
        }
        captureSession = null
        try {
            cameraDevice?.close()
        } catch (_: Exception) {
        }
        cameraDevice = null
    }
}
