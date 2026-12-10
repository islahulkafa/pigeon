package app.pigeon

import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.wifi.WifiManager
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import android.os.SystemClock
import androidx.core.app.NotificationCompat
import app.pigeon.ui.screens.formatEta
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch

class TransferActionReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action == ACTION_CANCEL_TRANSFER) {
            val txId = intent.getLongExtra(EXTRA_TRANSFER_ID, 0L)
            if (txId != 0L) {
                PigeonBridge.cancelTransfer(txId)
            }
            return
        }
        val reqId = intent.getLongExtra(EXTRA_REQUEST_ID, 0L)
        if (reqId == 0L) return
        val accept = intent.action == ACTION_ACCEPT
        PigeonBridge.respondTransferById(context.applicationContext, reqId, accept)
        val nm = context.getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager
        nm?.cancel(reqId.toInt())
    }

    companion object {
        const val ACTION_ACCEPT = "app.pigeon.ACTION_ACCEPT_TRANSFER"
        const val ACTION_DECLINE = "app.pigeon.ACTION_DECLINE_TRANSFER"
        const val ACTION_CANCEL_TRANSFER = "app.pigeon.ACTION_CANCEL_ACTIVE_TRANSFER"
        const val EXTRA_REQUEST_ID = "request_id"
        const val EXTRA_TRANSFER_ID = "transfer_id"
    }
}

class ReceiveService : Service() {
    private val serviceScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var collectorJob: Job? = null
    private var wakeLock: PowerManager.WakeLock? = null
    private var wifiLock: WifiManager.WifiLock? = null
    private var discoverableMode = false
    private var transferMode = false
    private var foregroundStarted = false
    private var lastNotifyMs = 0L
    private var lastNotifiedTxId = 0L
    private var lastNotifiedStatus = -1

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onCreate() {
        super.onCreate()
        ensureChannels(this)
        collectorJob = serviceScope.launch {
            PigeonBridge.snapshot.collect { snap ->
                handleSnapshot(snap)
            }
        }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        ensureChannels(this)
        PigeonBridge.ensureStarted(this)

        when (intent?.action) {
            ACTION_SYNC_TRANSFER -> {
                val active = intent.getBooleanExtra(EXTRA_HAS_ACTIVE, false)
                transferMode = active
                val activeTx = PigeonBridge.snapshot.value.transfers.firstOrNull {
                    it.status == 0 || it.status == 1
                }
                if (activeTx != null) {
                    acquireTransferLocks()
                    postForegroundNotification(buildTransferNotification(activeTx))
                } else {
                    releaseTransferLocks()
                    if (discoverableMode) {
                        postForegroundNotification(buildDiscoverableNotification())
                    } else {
                        // Satisfy startForegroundService contract before stopping when ending immediately
                        postForegroundNotification(buildDiscoverableNotification())
                        stopForeground(STOP_FOREGROUND_REMOVE)
                        val nm = getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager
                        nm?.cancel(SERVICE_NOTIFICATION_ID)
                        foregroundStarted = false
                        stopSelf()
                        return START_NOT_STICKY
                    }
                }
                return START_STICKY
            }

            else -> {
                discoverableMode = true
                PigeonBridge.setDiscoverable(true)
                PigeonBridge.setBackgroundDiscoverable(true)
                val activeTx = PigeonBridge.snapshot.value.transfers.firstOrNull {
                    it.status == 0 || it.status == 1
                }
                if (activeTx != null) {
                    transferMode = true
                    acquireTransferLocks()
                    postForegroundNotification(buildTransferNotification(activeTx))
                } else {
                    postForegroundNotification(buildDiscoverableNotification())
                }
                return START_STICKY
            }
        }
    }

    override fun onDestroy() {
        collectorJob?.cancel()
        serviceScope.cancel()
        releaseTransferLocks()
        if (discoverableMode) {
            PigeonBridge.setBackgroundDiscoverable(false)
        }
        foregroundStarted = false
        super.onDestroy()
    }

    private fun handleSnapshot(snap: PigeonUiSnapshot) {
        val activeTx = snap.transfers.firstOrNull { it.status == 0 || it.status == 1 }
        if (activeTx != null) {
            transferMode = true
            acquireTransferLocks()
            val now = SystemClock.elapsedRealtime()
            val statusChanged = activeTx.id != lastNotifiedTxId || activeTx.status != lastNotifiedStatus
            if (statusChanged || (now - lastNotifyMs) >= 500L) {
                lastNotifyMs = now
                lastNotifiedTxId = activeTx.id
                lastNotifiedStatus = activeTx.status
                postForegroundNotification(buildTransferNotification(activeTx))
            }
        } else if (transferMode) {
            transferMode = false
            lastNotifiedTxId = 0L
            lastNotifiedStatus = -1
            releaseTransferLocks()
            if (discoverableMode) {
                postForegroundNotification(buildDiscoverableNotification())
            } else {
                stopForeground(STOP_FOREGROUND_REMOVE)
                val nm = getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager
                nm?.cancel(SERVICE_NOTIFICATION_ID)
                foregroundStarted = false
                stopSelf()
            }
        }
    }

    private fun postForegroundNotification(notification: android.app.Notification) {
        if (!foregroundStarted) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                startForeground(
                    SERVICE_NOTIFICATION_ID,
                    notification,
                    ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC,
                )
            } else {
                startForeground(SERVICE_NOTIFICATION_ID, notification)
            }
            foregroundStarted = true
        } else {
            val nm = getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager
            nm?.notify(SERVICE_NOTIFICATION_ID, notification)
        }
    }

    private fun buildDiscoverableNotification(): android.app.Notification {
        val openIntent = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE,
        )
        return NotificationCompat.Builder(this, CHANNEL_SERVICE)
            .setSmallIcon(android.R.drawable.stat_sys_download_done)
            .setContentTitle("Pigeon is discoverable")
            .setContentText("Ready to receive files over LAN")
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setContentIntent(openIntent)
            .build()
    }

    private fun buildTransferNotification(tx: TransferItem): android.app.Notification {
        val openIntent = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE,
        )
        val cancelIntent = PendingIntent.getBroadcast(
            this,
            tx.id.toInt() + 10000,
            Intent(this, TransferActionReceiver::class.java).apply {
                action = TransferActionReceiver.ACTION_CANCEL_TRANSFER
                putExtra(TransferActionReceiver.EXTRA_TRANSFER_ID, tx.id)
            },
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
        val titlePrefix = if (tx.direction == 0) "Sending to" else "Receiving from"
        val permille = computeProgressPermille(tx.bytesTransferred, tx.totalBytes)
        val smallIcon = if (tx.direction == 0) {
            android.R.drawable.stat_sys_upload
        } else {
            android.R.drawable.stat_sys_download
        }
        return NotificationCompat.Builder(this, CHANNEL_PROGRESS)
            .setSmallIcon(smallIcon)
            .setContentTitle("$titlePrefix ${tx.peerName}")
            .setContentText(formatTransferNotificationText(tx))
            .setProgress(1000, permille, tx.totalBytes <= 0L)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setContentIntent(openIntent)
            .addAction(0, "Cancel", cancelIntent)
            .build()
    }

    @Suppress("DEPRECATION")
    private fun acquireTransferLocks() {
        if (wakeLock == null) {
            val pm = getSystemService(Context.POWER_SERVICE) as? PowerManager
            wakeLock = pm?.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "pigeon:transfer_wakelock")
                ?.apply { setReferenceCounted(false) }
        }
        if (wakeLock?.isHeld == false) {
            runCatching { wakeLock?.acquire(60L * 60L * 1000L) }
        }
        if (wifiLock == null) {
            val wm = applicationContext.getSystemService(Context.WIFI_SERVICE) as? WifiManager
            val mode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                WifiManager.WIFI_MODE_FULL_LOW_LATENCY
            } else {
                WifiManager.WIFI_MODE_FULL_HIGH_PERF
            }
            wifiLock = wm?.createWifiLock(mode, "pigeon:transfer_wifilock")
                ?.apply { setReferenceCounted(false) }
        }
        if (wifiLock?.isHeld == false) {
            runCatching { wifiLock?.acquire() }
        }
    }

    private fun releaseTransferLocks() {
        if (wakeLock?.isHeld == true) {
            runCatching { wakeLock?.release() }
        }
        if (wifiLock?.isHeld == true) {
            runCatching { wifiLock?.release() }
        }
    }

    companion object {
        private const val CHANNEL_SERVICE = "pigeon_service"
        private const val CHANNEL_PROGRESS = "pigeon_transfer_progress"
        private const val CHANNEL_INCOMING = "pigeon_incoming"
        private const val SERVICE_NOTIFICATION_ID = 1001
        private const val ACTION_SYNC_TRANSFER = "app.pigeon.ACTION_SYNC_TRANSFER"
        private const val EXTRA_HAS_ACTIVE = "has_active"

        fun start(context: Context) {
            val intent = Intent(context, ReceiveService::class.java)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                context.startForegroundService(intent)
            } else {
                context.startService(intent)
            }
        }

        fun stop(context: Context) {
            context.stopService(Intent(context, ReceiveService::class.java))
        }

        fun syncTransferState(context: Context, hasActive: Boolean) {
            val intent = Intent(context, ReceiveService::class.java).apply {
                action = ACTION_SYNC_TRANSFER
                putExtra(EXTRA_HAS_ACTIVE, hasActive)
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                runCatching { context.startForegroundService(intent) }
            } else {
                runCatching { context.startService(intent) }
            }
        }

        fun ensureChannels(context: Context) {
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
            val nm = context.getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
            nm.createNotificationChannel(
                NotificationChannel(CHANNEL_SERVICE, "LAN Discovery", NotificationManager.IMPORTANCE_LOW)
            )
            nm.createNotificationChannel(
                NotificationChannel(CHANNEL_PROGRESS, "Transfer Progress", NotificationManager.IMPORTANCE_LOW)
            )
            nm.createNotificationChannel(
                NotificationChannel(CHANNEL_INCOMING, "Incoming Transfers", NotificationManager.IMPORTANCE_HIGH)
            )
        }

        fun postResultNotification(context: Context, tx: TransferItem) {
            ensureChannels(context)
            val openIntent = PendingIntent.getActivity(
                context,
                0,
                Intent(context, MainActivity::class.java),
                PendingIntent.FLAG_IMMUTABLE,
            )
            val completed = tx.status == 2
            val title = if (completed) "Transfer complete" else "Transfer failed"
            val dirPrefix = if (tx.direction == 0) "Sent to" else "Received from"
            val body = if (completed) {
                "$dirPrefix ${tx.peerName} - ${formatBytes(tx.totalBytes)}"
            } else {
                "$dirPrefix ${tx.peerName}: ${tx.error.ifEmpty { "Failed" }}"
            }
            val icon = if (completed) {
                android.R.drawable.stat_sys_download_done
            } else {
                android.R.drawable.stat_notify_error
            }
            val notif = NotificationCompat.Builder(context, CHANNEL_PROGRESS)
                .setSmallIcon(icon)
                .setContentTitle(title)
                .setContentText(body)
                .setOngoing(false)
                .setAutoCancel(true)
                .setContentIntent(openIntent)
                .build()
            val nm = context.getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager
            nm?.notify(2000 + (tx.id % 10000L).toInt(), notif)
        }

        fun postIncomingNotification(context: Context, req: PendingRequestItem) {
            ensureChannels(context)
            val acceptIntent = PendingIntent.getBroadcast(
                context,
                (req.requestId * 2).toInt(),
                Intent(context, TransferActionReceiver::class.java).apply {
                    action = TransferActionReceiver.ACTION_ACCEPT
                    putExtra(TransferActionReceiver.EXTRA_REQUEST_ID, req.requestId)
                },
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
            )
            val declineIntent = PendingIntent.getBroadcast(
                context,
                (req.requestId * 2 + 1).toInt(),
                Intent(context, TransferActionReceiver::class.java).apply {
                    action = TransferActionReceiver.ACTION_DECLINE
                    putExtra(TransferActionReceiver.EXTRA_REQUEST_ID, req.requestId)
                },
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
            )
            val notif = NotificationCompat.Builder(context, CHANNEL_INCOMING)
                .setSmallIcon(android.R.drawable.stat_sys_download)
                .setContentTitle("Incoming transfer from ${req.peerName}")
                .setContentText("${req.fileCount} files (${formatBytes(req.totalBytes)})")
                .setPriority(NotificationCompat.PRIORITY_HIGH)
                .setAutoCancel(true)
                .addAction(0, "Accept", acceptIntent)
                .addAction(0, "Decline", declineIntent)
                .build()
            val nm = context.getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager
            nm?.notify(req.requestId.toInt(), notif)
        }
    }
}

fun computeProgressPermille(bytesTransferred: Long, totalBytes: Long): Int {
    if (totalBytes <= 0L) return 0
    return ((bytesTransferred * 1000L) / totalBytes).toInt().coerceIn(0, 1000)
}

fun formatTransferNotificationText(tx: TransferItem): String {
    val base = "${formatBytes(tx.bytesTransferred)} / ${formatBytes(tx.totalBytes)}"
    if (tx.status == 1 && tx.retryAttempt > 0) {
        return "$base, Reconnecting (${tx.retryAttempt}/3)"
    }
    if (tx.status == 1 && tx.speedBps > 0L) {
        val eta = formatEta(tx.etaSeconds)
        return if (eta.isNotEmpty()) "$base, ${formatBytes(tx.speedBps)}/s, $eta"
        else "$base, ${formatBytes(tx.speedBps)}/s"
    }
    return base
}

fun formatBytes(bytes: Long): String {
    val kb = 1024.0
    val mb = kb * 1024.0
    val gb = mb * 1024.0
    val d = bytes.toDouble()
    return when {
        d >= gb -> String.format("%.2f GiB", d / gb)
        d >= mb -> String.format("%.1f MiB", d / mb)
        d >= kb -> String.format("%.1f KiB", d / kb)
        else -> "$bytes B"
    }
}
