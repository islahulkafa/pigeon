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
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class PigeonTileService : TileService() {
    private val tileScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var collectJob: Job? = null

    override fun onStartListening() {
        super.onStartListening()
        PigeonBridge.ensureStartedAsync(applicationContext)
        collectJob?.cancel()
        collectJob = tileScope.launch {
            combine(
                PigeonBridge.backgroundDiscoverable,
                PigeonBridge.snapshot.map { snap -> snap.transfers.count { it.status == 0 || it.status == 1 } }.distinctUntilChanged(),
            ) { bg, activeCount ->
                bg to activeCount
            }.distinctUntilChanged().collect { (bg, activeCount) ->
                val primaryIp = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    withContext(Dispatchers.IO) {
                        NetworkAddressProvider.activeIpv4Endpoints().firstOrNull()?.ip
                    }
                } else {
                    null
                }
                updateTile(bg, activeCount, primaryIp)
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
        PigeonBridge.ensureStartedAsync(applicationContext)
        val currentlyEnabled = PigeonBridge.backgroundDiscoverable.value
        val nextEnabled = !currentlyEnabled
        if (nextEnabled) {
            ReceiveService.start(applicationContext)
        } else {
            ReceiveService.stop(applicationContext)
        }
        val activeCount = PigeonBridge.snapshot.value.transfers.count { it.status == 0 || it.status == 1 }
        tileScope.launch {
            val primaryIp = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                withContext(Dispatchers.IO) {
                    NetworkAddressProvider.activeIpv4Endpoints().firstOrNull()?.ip
                }
            } else {
                null
            }
            updateTile(nextEnabled, activeCount, primaryIp)
        }
    }

    override fun onDestroy() {
        collectJob?.cancel()
        tileScope.cancel()
        super.onDestroy()
    }

    private fun updateTile(discoverable: Boolean, activeTransfers: Int, primaryIp: String?) {
        val tile = qsTile ?: return
        tile.label = "Pigeon Receive"
        tile.state = if (discoverable || activeTransfers > 0) {
            Tile.STATE_ACTIVE
        } else {
            Tile.STATE_INACTIVE
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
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
