package app.pigeon

import android.os.Build
import androidx.compose.runtime.Immutable

@Immutable
data class PeerItem(
    val fingerprint: String,
    val name: String,
    val platform: String,
    val ip: String,
    val port: Int,
    val manual: Boolean,
    val trusted: Boolean,
)

@Immutable
data class TransferItem(
    val id: Long,
    val direction: Int,
    val peerName: String,
    val status: Int,
    val currentFile: String,
    val fileCount: Int,
    val bytesTransferred: Long,
    val totalBytes: Long,
    val speedBps: Long,
    val isText: Boolean,
    val textContent: String,
    val primaryPath: String,
    val error: String,
    val etaSeconds: Long = -1L,
    val retryAttempt: Int = 0,
    val canRetry: Boolean = false,
    val canPause: Boolean = false,
    val canResume: Boolean = false,
)

@Immutable
data class PendingFileItem(
    val path: String,
    val size: Long,
)

@Immutable
data class PendingRequestItem(
    val requestId: Long,
    val isPair: Boolean,
    val isText: Boolean,
    val trusted: Boolean,
    val peerName: String,
    val fingerprint: String,
    val pairingCode: String,
    val textContent: String,
    val fileCount: Int,
    val totalBytes: Long,
    val files: List<PendingFileItem>,
)

@Immutable
data class HistoryItem(
    val id: Long,
    val direction: Int,
    val peerName: String,
    val fileCount: Int,
    val totalBytes: Long,
    val status: Int,
    val isText: Boolean,
    val textContent: String,
    val primaryPath: String,
    val error: String,
)

@Immutable
data class TrustedItem(
    val fingerprint: String,
    val name: String,
)

@Immutable
data class WebShareUiState(
    val running: Boolean = false,
    val mode: Int = 0,
    val port: Int = 0,
    val token: String = "",
    val pin: String = "",
    val requirePin: Boolean = false,
    val fileCount: Int = 0,
    val totalBytes: Long = 0L,
    val filesServed: Long = 0L,
    val filesReceived: Long = 0L,
    val bytesTransferred: Long = 0L,
)

@Immutable
data class PigeonUiSnapshot(
    val deviceName: String = Build.MODEL,
    val fingerprint: String = "",
    val tcpPort: Int = 0,
    val discoverable: Boolean = true,
    val autoAcceptTrusted: Boolean = true,
    val clipboardSyncEnabled: Boolean = false,
    val sendSpeedLimitBps: Long = 0L,
    val receiveSpeedLimitBps: Long = 0L,
    val autoCopySeq: Long = 0L,
    val autoCopyText: String = "",
    val clipboardSyncSeq: Long = 0L,
    val clipboardSyncText: String = "",
    val clipboardSyncSender: String = "",
    val running: Boolean = false,
    val peers: List<PeerItem> = emptyList(),
    val transfers: List<TransferItem> = emptyList(),
    val pendingRequests: List<PendingRequestItem> = emptyList(),
    val history: List<HistoryItem> = emptyList(),
    val trustedDevices: List<TrustedItem> = emptyList(),
)
