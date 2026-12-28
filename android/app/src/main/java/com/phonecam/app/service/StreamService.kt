package com.phonecam.app.service

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Intent
import android.os.Binder
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import android.util.Log
import android.view.Surface
import androidx.core.app.NotificationCompat
import com.phonecam.app.media.AudioCapture
import com.phonecam.app.media.VideoEncoder
import com.phonecam.app.protocol.PacketProtocol
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.atomic.AtomicBoolean

class StreamService : Service() {

    companion object {
        private const val TAG = "StreamService"
        private const val CHANNEL_ID = "phonecam_stream"
        private const val NOTIFICATION_ID = 1001
        private const val MAX_SEND_QUEUE = 4
    }

    enum class ConnectionState {
        STOPPED,
        WAITING,
        CONNECTED
    }

    interface Listener {
        fun onStateChanged(state: ConnectionState, width: Int, height: Int, fps: Int)
    }

    inner class LocalBinder : Binder() {
        fun getService(): StreamService = this@StreamService
    }

    private val binder = LocalBinder()
    private val isServerRunning = AtomicBoolean(false)
    private var serverSocket: ServerSocket? = null
    private var clientSocket: Socket? = null
    private var acceptThread: Thread? = null
    private var writerThread: Thread? = null
    private var wakeLock: PowerManager.WakeLock? = null

    private val sendQueue = LinkedBlockingQueue<PacketProtocol.Packet>(MAX_SEND_QUEUE)

    private lateinit var videoEncoder: VideoEncoder
    private lateinit var audioCapture: AudioCapture

    var listener: Listener? = null
    var connectionState: ConnectionState = ConnectionState.STOPPED
        private set

    override fun onCreate() {
        super.onCreate()
        createNotificationChannel()

        videoEncoder = VideoEncoder(this) { data, isKeyframe, timestampUs ->
            val flags = if (isKeyframe) PacketProtocol.FLAG_KEYFRAME else 0
            enqueuePacket(
                PacketProtocol.Packet(
                    type = PacketProtocol.TYPE_VIDEO,
                    flags = flags,
                    timestampUs = timestampUs,
                    payload = data
                )
            )
        }

        audioCapture = AudioCapture(48000) { pcm, timestampUs ->
            enqueuePacket(
                PacketProtocol.Packet(
                    type = PacketProtocol.TYPE_AUDIO,
                    flags = 0,
                    timestampUs = timestampUs,
                    payload = pcm
                )
            )
        }
    }

    override fun onBind(intent: Intent?): IBinder = binder

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        startForeground(NOTIFICATION_ID, buildNotification("Waiting for PC via USB..."))
        startServer()
        return START_STICKY
    }

    override fun onDestroy() {
        stopServer()
        super.onDestroy()
    }

    fun setPreviewSurface(surface: Surface?) {
        videoEncoder.setPreviewSurface(surface)
    }

    fun switchCamera() {
        videoEncoder.switchCamera()
        sendStateEvent()
    }

    fun toggleTorch(): Boolean {
        val next = !videoEncoder.torchEnabled
        videoEncoder.setTorch(next)
        sendStateEvent()
        return videoEncoder.torchEnabled
    }

    fun toggleMute(): Boolean {
        val next = !audioCapture.isMuted.get()
        audioCapture.isMuted.set(next)
        sendStateEvent()
        return next
    }

    fun isMuted(): Boolean = audioCapture.isMuted.get()
    fun isTorchOn(): Boolean = videoEncoder.torchEnabled
    fun isServerActive(): Boolean = isServerRunning.get()

    fun startServer() {
        if (isServerRunning.getAndSet(true)) return

        acquireWakeLock()
        updateState(ConnectionState.WAITING)

        acceptThread = Thread({
            try {
                serverSocket = ServerSocket(PacketProtocol.PORT)
                Log.i(TAG, "Listening on 0.0.0.0:${PacketProtocol.PORT} (USB + Wi-Fi)")
                while (isServerRunning.get()) {
                    val socket = serverSocket?.accept() ?: break
                    handleClient(socket)
                }
            } catch (e: Exception) {
                if (isServerRunning.get()) {
                    Log.e(TAG, "Server error", e)
                }
            }
        }, "PhoneCam-Accept").apply { start() }
    }

    fun stopServer() {
        if (!isServerRunning.getAndSet(false)) return
        closeClient()
        try {
            serverSocket?.close()
        } catch (_: Exception) {
        }
        serverSocket = null
        acceptThread?.interrupt()
        acceptThread = null
        releaseWakeLock()
        updateState(ConnectionState.STOPPED)
        stopForeground(STOP_FOREGROUND_REMOVE)
    }

    private fun handleClient(socket: Socket) {
        clientSocket = socket
        socket.tcpNoDelay = true
        sendQueue.clear()

        updateState(ConnectionState.CONNECTED)
        updateNotification("Streaming camera & mic to PC")

        val out = DataOutputStream(BufferedOutputStream(socket.getOutputStream(), 65536))
        val input = DataInputStream(BufferedInputStream(socket.getInputStream()))

        val clientActive = AtomicBoolean(true)

        writerThread = Thread({
            try {
                while (clientActive.get() && isServerRunning.get()) {
                    val pkt = sendQueue.take()
                    PacketProtocol.writePacket(out, pkt.type, pkt.flags, pkt.timestampUs, pkt.payload)
                }
            } catch (_: InterruptedException) {
            } catch (e: Exception) {
                Log.w(TAG, "Writer stopped: ${e.message}")
            } finally {
                clientActive.set(false)
            }
        }, "PhoneCam-Writer").apply { start() }

        sendHelloEvent()
        sendStateEvent()
        videoEncoder.start()
        audioCapture.start()

        try {
            while (clientActive.get() && isServerRunning.get()) {
                val pkt = PacketProtocol.readPacket(input) ?: break
                if (pkt.type == PacketProtocol.TYPE_CONTROL) {
                    handleControlJson(String(pkt.payload, Charsets.UTF_8))
                }
            }
        } catch (e: Exception) {
            Log.w(TAG, "Reader stopped: ${e.message}")
        } finally {
            clientActive.set(false)
            videoEncoder.stop()
            audioCapture.stop()
            closeClient()
            if (isServerRunning.get()) {
                updateState(ConnectionState.WAITING)
                updateNotification("Waiting for PC via USB...")
            }
        }
    }

    private fun handleControlJson(jsonStr: String) {
        try {
            val obj = JSONObject(jsonStr)
            when (obj.optString("cmd")) {
                "set_config" -> {
                    val w = obj.optInt("width", videoEncoder.width)
                    val h = obj.optInt("height", videoEncoder.height)
                    val fps = obj.optInt("fps", videoEncoder.fps)
                    val bitrate = obj.optInt("bitrate", videoEncoder.bitrate)
                    videoEncoder.stop()
                    videoEncoder.start(w, h, fps, bitrate)
                    updateState(connectionState)
                }
                "switch_camera" -> switchCamera()
                "set_torch" -> {
                    videoEncoder.setTorch(obj.optBoolean("enabled", false))
                    sendStateEvent()
                }
                "set_mic_mute" -> {
                    audioCapture.isMuted.set(obj.optBoolean("muted", false))
                    sendStateEvent()
                }
                "ping" -> sendControlJson(JSONObject().put("event", "pong"))
            }
        } catch (e: Exception) {
            Log.e(TAG, "Invalid control JSON: $jsonStr", e)
        }
    }

    private fun sendHelloEvent() {
        val obj = JSONObject()
            .put("event", "hello")
            .put("device", "${Build.MANUFACTURER} ${Build.MODEL}")
            .put("width", videoEncoder.width)
            .put("height", videoEncoder.height)
            .put("fps", videoEncoder.fps)
            .put("sampleRate", 48000)
            .put("channels", AudioCapture.CHANNELS)
        sendControlJson(obj)
    }

    private fun sendStateEvent() {
        val obj = JSONObject()
            .put("event", "state")
            .put("facing", if (videoEncoder.useFrontCamera) "front" else "back")
            .put("torch", videoEncoder.torchEnabled)
            .put("micMuted", audioCapture.isMuted.get())
        sendControlJson(obj)
    }

    private fun sendControlJson(obj: JSONObject) {
        enqueuePacket(
            PacketProtocol.Packet(
                type = PacketProtocol.TYPE_CONTROL,
                flags = 0,
                timestampUs = System.nanoTime() / 1000L,
                payload = obj.toString().toByteArray(Charsets.UTF_8)
            )
        )
    }

    private fun enqueuePacket(packet: PacketProtocol.Packet) {
        if (!sendQueue.offer(packet)) {
            if (packet.type == PacketProtocol.TYPE_VIDEO && packet.flags != PacketProtocol.FLAG_KEYFRAME) {
                return // Drop non-keyframe video under backpressure to preserve low latency
            }
            sendQueue.poll()
            sendQueue.offer(packet)
        }
    }

    private fun closeClient() {
        writerThread?.interrupt()
        writerThread = null
        try {
            clientSocket?.close()
        } catch (_: Exception) {
        }
        clientSocket = null
        sendQueue.clear()
    }

    private fun updateState(state: ConnectionState) {
        connectionState = state
        listener?.onStateChanged(state, videoEncoder.width, videoEncoder.height, videoEncoder.fps)
    }

    private fun acquireWakeLock() {
        val pm = getSystemService(POWER_SERVICE) as PowerManager
        wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "PhoneCam::StreamLock").apply {
            acquire(6 * 60 * 60 * 1000L)
        }
    }

    private fun releaseWakeLock() {
        try {
            if (wakeLock?.isHeld == true) wakeLock?.release()
        } catch (_: Exception) {
        }
        wakeLock = null
    }

    private fun createNotificationChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val channel = NotificationChannel(
                CHANNEL_ID,
                "PhoneCam USB Stream",
                NotificationManager.IMPORTANCE_LOW
            )
            val nm = getSystemService(NotificationManager::class.java)
            nm.createNotificationChannel(channel)
        }
    }

    private fun buildNotification(text: String): Notification {
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setContentTitle("PhoneCam")
            .setContentText(text)
            .setSmallIcon(android.R.drawable.ic_menu_camera)
            .setOngoing(true)
            .build()
    }

    private fun updateNotification(text: String) {
        val nm = getSystemService(NotificationManager::class.java)
        nm.notify(NOTIFICATION_ID, buildNotification(text))
    }
}
