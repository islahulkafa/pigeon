package app.pigeon

import android.os.Build
import android.service.quicksettings.Tile
import android.service.quicksettings.TileService
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.launch

class PigeonTileService : TileService() {
    private val tileScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var collectJob: Job? = null

    override fun onStartListening() {
        super.onStartListening()
        PigeonBridge.ensureStarted(applicationContext)
        updateTile(
            discoverable = PigeonBridge.backgroundDiscoverable.value,
            snap = PigeonBridge.snapshot.value,
        )
        collectJob?.cancel()
        collectJob = tileScope.launch {
            combine(PigeonBridge.backgroundDiscoverable, PigeonBridge.snapshot) { bg, snap ->
                bg to snap
            }.collect { (bg, snap) ->
                updateTile(bg, snap)
            }
        }
    }

    override fun onStopListening() {
        collectJob?.cancel()
        collectJob = null
        super.onStopListening()
    }

    override fun onClick() {
        super.onClick()
        PigeonBridge.ensureStarted(applicationContext)
        val currentlyEnabled = PigeonBridge.backgroundDiscoverable.value
        val nextEnabled = !currentlyEnabled
        if (nextEnabled) {
            ReceiveService.start(applicationContext)
        } else {
            ReceiveService.stop(applicationContext)
        }
        updateTile(nextEnabled, PigeonBridge.snapshot.value)
    }

    override fun onDestroy() {
        collectJob?.cancel()
        tileScope.cancel()
        super.onDestroy()
    }

    private fun updateTile(discoverable: Boolean, snap: PigeonUiSnapshot) {
        val tile = qsTile ?: return
        val activeTransfers = snap.transfers.count { it.status == 0 || it.status == 1 }
        tile.label = "Pigeon Receive"
        tile.state = if (discoverable || activeTransfers > 0) {
            Tile.STATE_ACTIVE
        } else {
            Tile.STATE_INACTIVE
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            val primaryIp = NetworkAddressProvider.activeIpv4Endpoints().firstOrNull()?.ip
            tile.subtitle = formatTileSubtitle(discoverable || activeTransfers > 0, activeTransfers, primaryIp)
        }
        tile.updateTile()
    }
}

fun formatTileSubtitle(
    discoverable: Boolean,
    activeTransferCount: Int,
    primaryIp: String?,
): String {
    if (activeTransferCount > 0) {
        return "$activeTransferCount transferring"
    }
    if (!discoverable) {
        return "Off"
    }
    val ip = primaryIp?.trim().orEmpty()
    return if (ip.isNotEmpty()) ip else "Discoverable"
}
