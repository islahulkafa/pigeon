package app.pigeon

import android.content.Context
import android.net.Uri
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Environment
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import org.json.JSONObject
import java.io.File

data class PeerItem(
    val fingerprint: String,
    val name: String,
    val platform: String,
    val ip: String,
    val port: Int,
    val manual: Boolean,
    val trusted: Boolean,
)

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

data class PendingFileItem(
    val path: String,
    val size: Long,
)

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

data class TrustedItem(
    val fingerprint: String,
    val name: String,
)

data class PigeonUiSnapshot(
    val deviceName: String = Build.MODEL,
    val fingerprint: String = "",
    val tcpPort: Int = 0,
    val discoverable: Boolean = true,
    val autoAcceptTrusted: Boolean = true,
    val autoCopySeq: Long = 0L,
    val autoCopyText: String = "",
    val running: Boolean = false,
    val peers: List<PeerItem> = emptyList(),
    val transfers: List<TransferItem> = emptyList(),
    val pendingRequests: List<PendingRequestItem> = emptyList(),
    val history: List<HistoryItem> = emptyList(),
    val trustedDevices: List<TrustedItem> = emptyList(),
)

object PigeonBridge {
    init {
        System.loadLibrary("pigeon")
    }

    private val _snapshot = MutableStateFlow(PigeonUiSnapshot())
    val snapshot: StateFlow<PigeonUiSnapshot> = _snapshot.asStateFlow()

    private val _pendingShareUris = MutableStateFlow<List<Uri>>(emptyList())
    val pendingShareUris: StateFlow<List<Uri>> = _pendingShareUris.asStateFlow()

    private val _pendingShareText = MutableStateFlow<String?>(null)
    val pendingShareText: StateFlow<String?> = _pendingShareText.asStateFlow()

    private val ioScope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    private val _backgroundDiscoverable = MutableStateFlow(false)
    val backgroundDiscoverable: StateFlow<Boolean> = _backgroundDiscoverable.asStateFlow()

    private var started = false
    private var appContext: Context? = null
    private var multicastLock: WifiManager.MulticastLock? = null
    private val activeMediaSinks = mutableMapOf<Long, List<PendingMediaEntry>>()
    private val autoAcceptedIds = mutableSetOf<Long>()
    private val trackedActiveIds = mutableSetOf<Long>()
    @Volatile
    private var lastHasActiveTransfer = false

    private data class OutboundRetrySpec(
        val peer: PeerItem,
        val uris: List<Uri> = emptyList(),
        val treeUri: Uri? = null,
    )

    private val outboundSources = mutableMapOf<Long, OutboundRetrySpec>()

    fun ensureStarted(context: Context) {
        synchronized(this) {
            appContext = context.applicationContext
            if (started) {
                return
            }
            acquireMulticastLock(context.applicationContext)
            val dataDir = File(context.applicationContext.filesDir, "pigeon_data")
            dataDir.mkdirs()
            val dlDir = File(
                Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS),
                "Pigeon",
            )
            val useMediaStore = Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q
            if (useMediaStore) {
                MediaStoreSink.pruneStaleResumeEntries(context.applicationContext)
            }
            val ok = nativeStart(dataDir.absolutePath, dlDir.absolutePath, Build.MODEL, useMediaStore)
            if (ok) {
                started = true
                refreshSnapshot()
            }
        }
    }

    fun setPendingShareUris(uris: List<Uri>) {
        _pendingShareUris.value = uris
    }

    fun clearPendingShareUris() {
        _pendingShareUris.value = emptyList()
    }

    fun setPendingShareText(text: String?) {
        _pendingShareText.value = text?.takeIf { it.isNotBlank() }
    }

    fun clearPendingShareText() {
        _pendingShareText.value = null
    }

    fun setBackgroundDiscoverable(enabled: Boolean) {
        _backgroundDiscoverable.value = enabled
    }

    fun sendUris(context: Context, peer: PeerItem, uris: List<Uri>): Long {
        val opened = MediaStoreSink.openReadSources(context, uris)
        if (opened.isEmpty()) {
            return -1L
        }
        val fds = opened.map { it.fd }.toIntArray()
        val names = opened.map { it.name }.toTypedArray()
        val sizes = opened.map { it.size }.toLongArray()
        val id = nativeSendFds(peer.ip, peer.port, peer.fingerprint, peer.name, fds, names, sizes)
        if (id >= 0L) {
            synchronized(outboundSources) {
                outboundSources[id] = OutboundRetrySpec(peer = peer, uris = uris)
            }
        }
        return id
    }

    fun sendFolderTree(context: Context, peer: PeerItem, treeUri: Uri, onComplete: (Boolean) -> Unit = {}) {
        val appCtx = context.applicationContext
        ioScope.launch {
            val opened = MediaStoreSink.openFolderTreeSources(appCtx, treeUri)
            if (opened.isEmpty()) {
                onComplete(false)
                return@launch
            }
            val fds = opened.map { it.fd }.toIntArray()
            val names = opened.map { it.name }.toTypedArray()
            val sizes = opened.map { it.size }.toLongArray()
            val id = nativeSendFds(peer.ip, peer.port, peer.fingerprint, peer.name, fds, names, sizes)
            if (id >= 0L) {
                synchronized(outboundSources) {
                    outboundSources[id] = OutboundRetrySpec(peer = peer, treeUri = treeUri)
                }
            }
            onComplete(id >= 0L)
        }
    }

    fun retryTransfer(context: Context, transferId: Long) {
        if (nativeRetryTransfer(transferId)) {
            return
        }
        val spec = synchronized(outboundSources) { outboundSources[transferId] } ?: return
        val appCtx = context.applicationContext
        if (spec.treeUri != null) {
            sendFolderTree(appCtx, spec.peer, spec.treeUri)
        } else if (spec.uris.isNotEmpty()) {
            ioScope.launch {
                sendUris(appCtx, spec.peer, spec.uris)
            }
        }
    }

    fun sendText(peer: PeerItem, text: String): Long {
        return nativeSendText(peer.ip, peer.port, peer.fingerprint, peer.name, text)
    }

    fun respondTransfer(context: Context, req: PendingRequestItem, accept: Boolean) {
        if (!accept) {
            nativeRespondTransfer(req.requestId, false, IntArray(0), emptyArray())
            return
        }
        if (req.isText) {
            nativeRespondTransfer(req.requestId, true, IntArray(0), emptyArray())
            return
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            val entries = MediaStoreSink.openMediaStoreSinks(context, req.fingerprint, req.files)
            if (entries.size != req.files.size) {
                MediaStoreSink.abortEntries(context, entries)
                nativeRespondTransfer(req.requestId, false, IntArray(0), emptyArray())
                return
            }
            synchronized(activeMediaSinks) {
                activeMediaSinks[req.requestId] = entries
            }
            val fds = entries.map { it.fd }.toIntArray()
            val paths = entries.map { it.displayPath }.toTypedArray()
            nativeRespondTransfer(req.requestId, true, fds, paths)
        } else {
            nativeRespondTransfer(req.requestId, true, IntArray(0), emptyArray())
        }
    }

    fun respondTransferById(context: Context, requestId: Long, accept: Boolean) {
        val req = _snapshot.value.pendingRequests.firstOrNull { it.requestId == requestId } ?: return
        respondTransfer(context, req, accept)
    }

    fun respondPair(requestId: Long, accept: Boolean) = nativeRespondPair(requestId, accept)
    fun requestPair(peer: PeerItem): Long = nativeRequestPair(peer.ip, peer.port, peer.name)
    fun cancelTransfer(transferId: Long) = nativeCancelTransfer(transferId)
    fun pauseTransfer(transferId: Long): Boolean = nativePauseTransfer(transferId)
    fun resumeTransfer(transferId: Long): Boolean = nativeResumeTransfer(transferId)
    fun removeTrusted(fp: String) = nativeRemoveTrusted(fp)
    fun addPeerByIp(ip: String, port: Int, name: String): String = nativeAddPeerByIp(ip, port, name)

    fun connectAndPairFromUri(rawUri: String): Result<String> {
        val parsed = parseConnectUri(rawUri)
            ?: return Result.failure(IllegalArgumentException("Invalid pigeon:// QR link"))
        val name = parsed.deviceName.ifBlank { parsed.ip }
        val fp = parsed.fingerprintHex.orEmpty()
        val addErr = if (fp.isNotEmpty()) {
            nativeAddPeerPinned(parsed.ip, parsed.port, name, fp)
        } else {
            nativeAddPeerByIp(parsed.ip, parsed.port, name)
        }
        if (addErr.isNotEmpty()) {
            return Result.failure(IllegalStateException(addErr))
        }
        if (fp.isNotEmpty()) {
            nativeRequestPairPinned(parsed.ip, parsed.port, name, fp)
        } else {
            nativeRequestPair(parsed.ip, parsed.port, name)
        }
        return Result.success(name)
    }
    fun setDiscoverable(enabled: Boolean) = nativeSetDiscoverable(enabled)
    fun updateSettings(deviceName: String, autoAcceptTrusted: Boolean) =
        nativeUpdateSettings(deviceName, autoAcceptTrusted)
    fun refreshDiscovery() = nativeRefreshDiscovery()
    fun clearHistory() = nativeClearHistory()

    // Called from C++ session thread via JNI
    @Suppress("unused")
    fun onNativeSnapshotChanged() {
        refreshSnapshot()
    }

    private fun refreshSnapshot() {
        val raw = nativeSnapshotJson()
        if (raw.length <= 2) {
            return
        }
        val parsed = parseSnapshotJson(raw)
        _snapshot.value = parsed

        val ctx = appContext ?: return
        for (tx in parsed.transfers) {
            if (tx.status == 0 || tx.status == 1) {
                synchronized(trackedActiveIds) { trackedActiveIds.add(tx.id) }
            } else if (tx.status == 2 || tx.status == 5) {
                val wasActive = synchronized(trackedActiveIds) { trackedActiveIds.remove(tx.id) }
                if (wasActive) {
                    ReceiveService.postResultNotification(ctx, tx)
                }
            } else {
                synchronized(trackedActiveIds) { trackedActiveIds.remove(tx.id) }
            }
        }
        val hasActiveTransfer = parsed.transfers.any { it.status == 0 || it.status == 1 }
        if (hasActiveTransfer != lastHasActiveTransfer) {
            lastHasActiveTransfer = hasActiveTransfer
            ReceiveService.syncTransferState(ctx, hasActiveTransfer)
        }
        // Finalize or clean up MediaStore entries once transfers finish
        synchronized(activeMediaSinks) {
            val doneIds = mutableListOf<Long>()
            for ((id, entries) in activeMediaSinks) {
                val tx = parsed.transfers.firstOrNull { it.id == id } ?: continue
                if (tx.status == 2) {
                    MediaStoreSink.commitEntries(ctx, entries)
                    doneIds.add(id)
                } else if (tx.status == 3 || tx.status == 4 ||
                    (tx.status >= 5 && (tx.error.contains("Hash", ignoreCase = true) ||
                        tx.error.contains("Protocol", ignoreCase = true) ||
                        tx.error.contains("mismatch", ignoreCase = true)))
                ) {
                    MediaStoreSink.abortEntries(ctx, entries)
                    doneIds.add(id)
                } else if (tx.status == 6) {
                    MediaStoreSink.preserveEntries(ctx, entries)
                    doneIds.add(id)
                } else if (tx.status >= 5) {
                    MediaStoreSink.preserveEntries(ctx, entries)
                    doneIds.add(id)
                }
            }
            doneIds.forEach { activeMediaSinks.remove(it) }
        }

        // Auto-accept trusted incoming requests when using MediaStore sinks
        for (req in parsed.pendingRequests) {
            val shouldAutoAccept = synchronized(autoAcceptedIds) {
                !req.isPair && req.trusted && autoAcceptedIds.add(req.requestId)
            }
            if (shouldAutoAccept) {
                respondTransfer(ctx, req, true)
            } else if (!req.isPair && !req.trusted && _backgroundDiscoverable.value) {
                ReceiveService.postIncomingNotification(ctx, req)
            }
        }
    }

    private fun acquireMulticastLock(context: Context) {
        val wm = context.getSystemService(Context.WIFI_SERVICE) as? WifiManager ?: return
        if (multicastLock == null) {
            multicastLock = wm.createMulticastLock("pigeon_lan_multicast").apply {
                setReferenceCounted(false)
            }
        }
        if (multicastLock?.isHeld == false) {
            multicastLock?.acquire()
        }
    }

    private external fun nativeStart(
        dataDir: String,
        downloadDir: String,
        deviceName: String,
        requireExternalSinks: Boolean,
    ): Boolean

    private external fun nativeStop()
    private external fun nativeSnapshotJson(): String
    private external fun nativeSendFds(
        ip: String,
        port: Int,
        fingerprintHex: String,
        peerName: String,
        fds: IntArray,
        names: Array<String>,
        sizes: LongArray,
    ): Long

    private external fun nativeSendText(
        ip: String,
        port: Int,
        fingerprintHex: String,
        peerName: String,
        text: String,
    ): Long

    private external fun nativeRespondTransfer(
        requestId: Long,
        accept: Boolean,
        sinkFds: IntArray,
        displayPaths: Array<String>,
    )

    private external fun nativeCancelTransfer(transferId: Long)
    private external fun nativePauseTransfer(transferId: Long): Boolean
    private external fun nativeResumeTransfer(transferId: Long): Boolean
    private external fun nativeRetryTransfer(transferId: Long): Boolean
    private external fun nativeRequestPair(ip: String, port: Int, peerName: String): Long
    private external fun nativeRequestPairPinned(
        ip: String,
        port: Int,
        peerName: String,
        fingerprintHex: String,
    ): Long
    private external fun nativeRespondPair(requestId: Long, accept: Boolean)
    private external fun nativeRemoveTrusted(fingerprintHex: String)
    private external fun nativeAddPeerByIp(ip: String, port: Int, name: String): String
    private external fun nativeAddPeerPinned(
        ip: String,
        port: Int,
        name: String,
        fingerprintHex: String,
    ): String
    private external fun nativeSetDiscoverable(enabled: Boolean)
    private external fun nativeUpdateSettings(deviceName: String, autoAcceptTrusted: Boolean)
    private external fun nativeRefreshDiscovery()
    private external fun nativeClearHistory()

    private fun parseSnapshotJson(raw: String): PigeonUiSnapshot {
        val obj = JSONObject(raw)
        val peersArr = obj.optJSONArray("peers")
        val peers = buildList {
            if (peersArr != null) {
                for (i in 0 until peersArr.length()) {
                    val p = peersArr.getJSONObject(i)
                    add(
                        PeerItem(
                            fingerprint = p.optString("fingerprint"),
                            name = p.optString("name"),
                            platform = p.optString("platform"),
                            ip = p.optString("ip"),
                            port = p.optInt("port"),
                            manual = p.optBoolean("manual"),
                            trusted = p.optBoolean("trusted"),
                        )
                    )
                }
            }
        }
        val txArr = obj.optJSONArray("transfers")
        val transfers = buildList {
            if (txArr != null) {
                for (i in 0 until txArr.length()) {
                    val t = txArr.getJSONObject(i)
                    val txId = t.optLong("id")
                    val direction = t.optInt("direction")
                    val status = t.optInt("status")
                    val hasLocalRetry = synchronized(outboundSources) { outboundSources.containsKey(txId) }
                    add(
                        TransferItem(
                            id = txId,
                            direction = direction,
                            peerName = t.optString("peerName"),
                            status = status,
                            currentFile = t.optString("currentFile"),
                            fileCount = t.optInt("fileCount"),
                            bytesTransferred = t.optLong("bytesTransferred"),
                            totalBytes = t.optLong("totalBytes"),
                            speedBps = t.optLong("speedBps"),
                            isText = t.optBoolean("isText"),
                            textContent = t.optString("textContent"),
                            primaryPath = t.optString("primaryPath"),
                            error = t.optString("error"),
                            etaSeconds = t.optLong("etaSeconds", -1L),
                            retryAttempt = t.optInt("retryAttempt", 0),
                            canRetry = t.optBoolean("canRetry", false) || (direction == 0 && status == 5 && hasLocalRetry),
                            canPause = t.optBoolean("canPause", false),
                            canResume = t.optBoolean("canResume", false),
                        )
                    )
                }
            }
        }
        val reqArr = obj.optJSONArray("pendingRequests")
        val pending = buildList {
            if (reqArr != null) {
                for (i in 0 until reqArr.length()) {
                    val r = reqArr.getJSONObject(i)
                    val fArr = r.optJSONArray("files")
                    val files = buildList {
                        if (fArr != null) {
                            for (j in 0 until fArr.length()) {
                                val f = fArr.getJSONObject(j)
                                add(PendingFileItem(f.optString("path"), f.optLong("size")))
                            }
                        }
                    }
                    add(
                        PendingRequestItem(
                            requestId = r.optLong("requestId"),
                            isPair = r.optBoolean("isPair"),
                            isText = r.optBoolean("isText"),
                            trusted = r.optBoolean("trusted"),
                            peerName = r.optString("peerName"),
                            fingerprint = r.optString("fingerprint"),
                            pairingCode = r.optString("pairingCode"),
                            textContent = r.optString("textContent"),
                            fileCount = r.optInt("fileCount"),
                            totalBytes = r.optLong("totalBytes"),
                            files = files,
                        )
                    )
                }
            }
        }
        val histArr = obj.optJSONArray("history")
        val history = buildList {
            if (histArr != null) {
                for (i in 0 until histArr.length()) {
                    val h = histArr.getJSONObject(i)
                    add(
                        HistoryItem(
                            id = h.optLong("id"),
                            direction = h.optInt("direction"),
                            peerName = h.optString("peerName"),
                            fileCount = h.optInt("fileCount"),
                            totalBytes = h.optLong("totalBytes"),
                            status = h.optInt("status"),
                            isText = h.optBoolean("isText"),
                            textContent = h.optString("textContent"),
                            primaryPath = h.optString("primaryPath"),
                            error = h.optString("error"),
                        )
                    )
                }
            }
        }
        val trustArr = obj.optJSONArray("trustedDevices")
        val trusted = buildList {
            if (trustArr != null) {
                for (i in 0 until trustArr.length()) {
                    val d = trustArr.getJSONObject(i)
                    add(TrustedItem(d.optString("fingerprint"), d.optString("name")))
                }
            }
        }
        return PigeonUiSnapshot(
            deviceName = obj.optString("deviceName", Build.MODEL),
            fingerprint = obj.optString("fingerprint"),
            tcpPort = obj.optInt("tcpPort"),
            discoverable = obj.optBoolean("discoverable", true),
            autoAcceptTrusted = obj.optBoolean("autoAcceptTrusted", true),
            autoCopySeq = obj.optLong("autoCopySeq", 0L),
            autoCopyText = obj.optString("autoCopyText", ""),
            running = obj.optBoolean("running", false),
            peers = peers,
            transfers = transfers,
            pendingRequests = pending,
            history = history,
            trustedDevices = trusted,
        )
    }
}
