package com.phonecam.app

import android.Manifest
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.os.IBinder
import android.view.SurfaceHolder
import android.view.WindowManager
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import com.phonecam.app.databinding.ActivityMainBinding
import com.phonecam.app.service.StreamService

class MainActivity : AppCompatActivity(), StreamService.Listener {

    private lateinit var binding: ActivityMainBinding
    private var streamService: StreamService? = null
    private var bound = false

    private val permissionLauncher = registerForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) { results ->
        val granted = results.values.all { it }
        if (granted) {
            startAndBindService()
        } else {
            Toast.makeText(this, "Camera and Microphone permissions are required", Toast.LENGTH_LONG).show()
        }
    }

    private val serviceConnection = object : ServiceConnection {
        override fun onServiceConnected(name: ComponentName?, service: IBinder?) {
            val binder = service as StreamService.LocalBinder
            streamService = binder.getService().apply {
                listener = this@MainActivity
                if (binding.previewSurface.holder.surface.isValid) {
                    setPreviewSurface(binding.previewSurface.holder.surface)
                }
                onStateChanged(connectionState, 1280, 720, 30)
            }
            bound = true
            refreshButtons()
        }

        override fun onServiceDisconnected(name: ComponentName?) {
            streamService?.listener = null
            streamService = null
            bound = false
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        binding = ActivityMainBinding.inflate(layoutInflater)
        setContentView(binding.root)

        binding.previewSurface.holder.addCallback(object : SurfaceHolder.Callback {
            override fun surfaceCreated(holder: SurfaceHolder) {
                streamService?.setPreviewSurface(holder.surface)
            }

            override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {}

            override fun surfaceDestroyed(holder: SurfaceHolder) {
                streamService?.setPreviewSurface(null)
            }
        })

        binding.btnFlip.setOnClickListener {
            streamService?.switchCamera()
        }

        binding.btnTorch.setOnClickListener {
            streamService?.toggleTorch()
            refreshButtons()
        }

        binding.btnMute.setOnClickListener {
            streamService?.toggleMute()
            refreshButtons()
        }

        binding.btnToggleStream.setOnClickListener {
            val svc = streamService ?: return@setOnClickListener
            if (svc.isServerActive()) {
                svc.stopServer()
            } else {
                ContextCompat.startForegroundService(this, Intent(this, StreamService::class.java))
                svc.startServer()
            }
            refreshButtons()
        }

        ensurePermissions()
    }

    override fun onDestroy() {
        if (bound) {
            streamService?.listener = null
            unbindService(serviceConnection)
            bound = false
        }
        super.onDestroy()
    }

    override fun onStateChanged(
        state: StreamService.ConnectionState,
        width: Int,
        height: Int,
        fps: Int
    ) {
        runOnUiThread {
            binding.statsText.text = "${height}p · ${fps}fps"
            when (state) {
                StreamService.ConnectionState.STOPPED -> {
                    binding.statusText.text = getString(R.string.status_stopped)
                    binding.statusDot.setBackgroundResource(android.R.drawable.presence_offline)
                }
                StreamService.ConnectionState.WAITING -> {
                    val ip = getLocalIpAddress()
                    binding.statusText.text = if (ip != null) "Waiting (USB / Wi-Fi: $ip)" else getString(R.string.status_waiting)
                    binding.statusDot.setBackgroundResource(android.R.drawable.presence_away)
                }
                StreamService.ConnectionState.CONNECTED -> {
                    binding.statusText.text = getString(R.string.status_connected)
                    binding.statusDot.setBackgroundResource(android.R.drawable.presence_online)
                }
            }
            refreshButtons()
        }
    }

    private fun refreshButtons() {
        val svc = streamService ?: return
        binding.btnToggleStream.text = if (svc.isServerActive()) "Stop Server" else "Start Server"
        binding.btnTorch.text = if (svc.isTorchOn()) "Flash: ON" else "Flash"
        binding.btnMute.text = if (svc.isMuted()) "Mic: MUTED" else "Mic"
    }

    private fun ensurePermissions() {
        val needed = mutableListOf(
            Manifest.permission.CAMERA,
            Manifest.permission.RECORD_AUDIO
        )
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            needed.add(Manifest.permission.POST_NOTIFICATIONS)
        }
        val missing = needed.filter {
            ContextCompat.checkSelfPermission(this, it) != PackageManager.PERMISSION_GRANTED
        }
        if (missing.isEmpty()) {
            startAndBindService()
        } else {
            permissionLauncher.launch(missing.toTypedArray())
        }
    }

    private fun startAndBindService() {
        val intent = Intent(this, StreamService::class.java)
        ContextCompat.startForegroundService(this, intent)
        bindService(intent, serviceConnection, Context.BIND_AUTO_CREATE)
    }

    private fun getLocalIpAddress(): String? {
        return try {
            java.net.NetworkInterface.getNetworkInterfaces().toList()
                .flatMap { it.inetAddresses.toList() }
                .firstOrNull { !it.isLoopbackAddress && it is java.net.Inet4Address }
                ?.hostAddress
        } catch (_: Exception) {
            null
        }
    }
}
