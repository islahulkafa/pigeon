package app.pigeon

import android.content.ClipData
import android.content.ClipDescription
import android.content.ClipboardManager
import android.content.Context
import android.net.Uri
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Environment
import android.os.Handler
import android.os.Looper
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import java.io.File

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

    private val _webShareState = MutableStateFlow(WebShareUiState())
    val webShareState: StateFlow<WebShareUiState> = _webShareState.asStateFlow()

    private val _restoredSends = MutableStateFlow<List<PersistedAndroidSend>>(emptyList())
    val restoredSends: StateFlow<List<PersistedAndroidSend>> = _restoredSends.asStateFlow()

    private val _partialCacheInfo = MutableStateFlow(PartialCacheInfo())
    val partialCacheInfo: StateFlow<PartialCacheInfo> = _partialCacheInfo.asStateFlow()

    private val webUploadSinks = mutableMapOf<Int, PendingMediaEntry>()

    private var started = false
    private var appContext: Context? = null
    private var multicastLock: WifiManager.MulticastLock? = null
    private val activeMediaSinks = mutableMapOf<Long, List<PendingMediaEntry>>()
    private val autoAcceptedIds = mutableSetOf<Long>()
    private val notifiedRequestIds = mutableSetOf<Long>()
    private val trackedActiveIds = mutableSetOf<Long>()
    @Volatile
    private var lastHasActiveTransfer = false
    @Volatile
    private var lastAppliedClipSeq = 0L
    @Volatile
    private var lastAppliedClipHash = ""
    private val mainHandler = Handler(Looper.getMainLooper())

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
                _restoredSends.value = PendingQueueStore.loadValid(context.applicationContext)
                _partialCacheInfo.value = MediaStoreSink.inspectPartialCache(context.applicationContext)
                refreshSnapshot()
            }
        }
    }

    fun ensureStartedAsync(context: Context, onReady: () -> Unit = {}) {
        val appCtx = context.applicationContext
        if (started) {
            onReady()
            return
        }
        ioScope.launch {
            ensureStarted(appCtx)
            mainHandler.post(onReady)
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
            PendingQueueStore.upsert(
                context.applicationContext,
                PersistedAndroidSend(
                    id = id,
                    peerName = peer.name,
                    peerFingerprint = peer.fingerprint,
                    lastIp = peer.ip,
                    lastPort = peer.port,
                    uris = uris.map { it.toString() },
                    isFolderTree = false,
                    fileCount = opened.size,
                    totalBytes = sizes.sum(),
                    createdAtMs = System.currentTimeMillis(),
                ),
            )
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
                PendingQueueStore.upsert(
                    appCtx,
                    PersistedAndroidSend(
                        id = id,
                        peerName = peer.name,
                        peerFingerprint = peer.fingerprint,
                        lastIp = peer.ip,
                        lastPort = peer.port,
                        uris = listOf(treeUri.toString()),
                        isFolderTree = true,
                        fileCount = opened.size,
                        totalBytes = sizes.sum(),
                        createdAtMs = System.currentTimeMillis(),
                    ),
                )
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

    fun sendUrisToPeers(context: Context, peers: List<PeerItem>, uris: List<Uri>) {
        if (peers.isEmpty() || uris.isEmpty()) return
        val appCtx = context.applicationContext
        ioScope.launch {
            for (peer in peers) {
                sendUris(appCtx, peer, uris)
            }
        }
    }

    fun sendFolderTreeToPeers(
        context: Context,
        peers: List<PeerItem>,
        treeUri: Uri,
        onComplete: (Boolean) -> Unit = {},
    ) {
        if (peers.isEmpty()) {
            onComplete(false)
            return
        }
        val appCtx = context.applicationContext
        ioScope.launch {
            var anyOk = false
            for (peer in peers) {
                val opened = MediaStoreSink.openFolderTreeSources(appCtx, treeUri)
                if (opened.isEmpty()) continue
                val fds = opened.map { it.fd }.toIntArray()
                val names = opened.map { it.name }.toTypedArray()
                val sizes = opened.map { it.size }.toLongArray()
                val id = nativeSendFds(peer.ip, peer.port, peer.fingerprint, peer.name, fds, names, sizes)
                if (id >= 0L) {
                    anyOk = true
                    synchronized(outboundSources) {
                        outboundSources[id] = OutboundRetrySpec(peer = peer, treeUri = treeUri)
                    }
                    PendingQueueStore.upsert(
                        appCtx,
                        PersistedAndroidSend(
                            id = id,
                            peerName = peer.name,
                            peerFingerprint = peer.fingerprint,
                            lastIp = peer.ip,
                            lastPort = peer.port,
                            uris = listOf(treeUri.toString()),
                            isFolderTree = true,
                            fileCount = opened.size,
                            totalBytes = sizes.sum(),
                            createdAtMs = System.currentTimeMillis(),
                        ),
                    )
                }
            }
            onComplete(anyOk)
        }
    }

    fun sendTextToPeers(peers: List<PeerItem>, text: String) {
        if (peers.isEmpty()) return
        ioScope.launch {
            for (peer in peers) {
                sendText(peer, text)
            }
        }
    }

    fun pushClipboardFromDevice(context: Context): Int {
        if (!_snapshot.value.clipboardSyncEnabled) return 0
        val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return 0
        val clip = cm.primaryClip ?: return 0
        if (clip.itemCount <= 0) return 0
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            val sensitive = clip.description.extras?.getBoolean(ClipDescription.EXTRA_IS_SENSITIVE, false) == true
            if (sensitive) return 0
        }
        val text = clip.getItemAt(0).coerceToText(context)?.toString().orEmpty()
        if (text.isEmpty() || text.toByteArray(Charsets.UTF_8).size > 60 * 1024) return 0
        val hash = sha256Hex(text)
        if (hash == lastAppliedClipHash) return 0
        lastAppliedClipHash = hash
        return nativeBroadcastClipboard(text)
    }

    fun respondTransfer(context: Context, req: PendingRequestItem, accept: Boolean) {
        val appCtx = context.applicationContext
        ioScope.launch {
            if (!accept) {
                nativeRespondTransfer(req.requestId, false, IntArray(0), emptyArray())
                return@launch
            }
            if (req.isText) {
                nativeRespondTransfer(req.requestId, true, IntArray(0), emptyArray())
                return@launch
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                val entries = MediaStoreSink.openMediaStoreSinks(appCtx, req.fingerprint, req.files)
                if (entries.size != req.files.size) {
                    MediaStoreSink.abortEntries(appCtx, entries)
                    nativeRespondTransfer(req.requestId, false, IntArray(0), emptyArray())
                    return@launch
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
    fun updateSettings(
        deviceName: String,
        autoAcceptTrusted: Boolean,
        clipboardSyncEnabled: Boolean = false,
        sendSpeedLimitBps: Long = 0L,
        receiveSpeedLimitBps: Long = 0L,
    ) = nativeUpdateSettings(
        deviceName,
        autoAcceptTrusted,
        clipboardSyncEnabled,
        sendSpeedLimitBps,
        receiveSpeedLimitBps,
    )
    fun clearPartialCache(context: Context) {
        val appCtx = context.applicationContext
        ioScope.launch {
            MediaStoreSink.clearPartialCache(appCtx)
            nativeClearPartialCache()
            _partialCacheInfo.value = MediaStoreSink.inspectPartialCache(appCtx)
        }
    }
    fun refreshPartialCacheInfo(context: Context) {
        val appCtx = context.applicationContext
        ioScope.launch {
            _partialCacheInfo.value = MediaStoreSink.inspectPartialCache(appCtx)
        }
    }
    fun resumeRestoredSend(context: Context, item: PersistedAndroidSend) {
        val appCtx = context.applicationContext
        PendingQueueStore.remove(appCtx, item.id)
        _restoredSends.value = _restoredSends.value.filterNot { it.id == item.id }
        val resolvedPeer = _snapshot.value.peers.firstOrNull {
            item.peerFingerprint.isNotEmpty() && it.fingerprint == item.peerFingerprint
        } ?: PeerItem(
            fingerprint = item.peerFingerprint,
            name = item.peerName,
            platform = "",
            ip = item.lastIp,
            port = item.lastPort,
            manual = false,
            trusted = false,
        )
        if (item.isFolderTree) {
            val treeUri = runCatching { Uri.parse(item.uris.first()) }.getOrNull() ?: return
            sendFolderTree(appCtx, resolvedPeer, treeUri)
        } else {
            val uris = item.uris.mapNotNull { runCatching { Uri.parse(it) }.getOrNull() }
            if (uris.isNotEmpty()) {
                ioScope.launch { sendUris(appCtx, resolvedPeer, uris) }
            }
        }
    }
    fun dismissRestoredSend(context: Context, id: Long) {
        PendingQueueStore.remove(context.applicationContext, id)
        _restoredSends.value = _restoredSends.value.filterNot { it.id == id }
    }
    fun refreshDiscovery() = nativeRefreshDiscovery()
    fun clearHistory() = nativeClearHistory()

    fun startWebShareSend(context: Context, uris: List<Uri>, requirePin: Boolean, onDone: (Boolean) -> Unit = {}) {
        val appCtx = context.applicationContext
        ioScope.launch {
            val opened = MediaStoreSink.openReadSources(appCtx, uris)
            if (opened.isEmpty()) {
                onDone(false)
                return@launch
            }
            val fds = opened.map { it.fd }.toIntArray()
            val names = opened.map { it.name }.toTypedArray()
            val sizes = opened.map { it.size }.toLongArray()
            val ok = nativeStartWebShareSend(fds, names, sizes, requirePin)
            onDone(ok)
        }
    }

    fun startWebShareReceive(requirePin: Boolean): Boolean = nativeStartWebShareReceive(requirePin)

    fun stopWebShare() = nativeStopWebShare()

    @Suppress("unused")
    fun onNativeWebShareChanged() {
        val parsed = parseWebShareStatusJson(nativeWebShareStatusJson()) ?: return
        _webShareState.value = parsed
    }

    @Suppress("unused")
    fun openWebUploadSink(filename: String): Int {
        val ctx = appContext ?: return -1
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return -1
        val entry = MediaStoreSink.openSingleWebUploadSink(ctx, filename) ?: return -1
        synchronized(webUploadSinks) {
            webUploadSinks[entry.fd] = entry
        }
        return entry.fd
    }

    @Suppress("unused")
    fun commitWebUploadSink(fdKey: Int) {
        val ctx = appContext ?: return
        val entry = synchronized(webUploadSinks) { webUploadSinks.remove(fdKey) } ?: return
        MediaStoreSink.commitSingleEntry(ctx, entry)
    }

    @Suppress("unused")
    fun abortWebUploadSink(fdKey: Int) {
        val ctx = appContext ?: return
        val entry = synchronized(webUploadSinks) { webUploadSinks.remove(fdKey) } ?: return
        MediaStoreSink.abortSingleEntry(ctx, entry)
    }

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
        val parsed = parseSnapshotJson(raw) { txId ->
            synchronized(outboundSources) { outboundSources.containsKey(txId) }
        }
        _snapshot.value = parsed

        val ctx = appContext ?: return
        if (parsed.clipboardSyncSeq > lastAppliedClipSeq) {
            lastAppliedClipSeq = parsed.clipboardSyncSeq
            if (parsed.clipboardSyncText.isNotEmpty()) {
                lastAppliedClipHash = sha256Hex(parsed.clipboardSyncText)
                val clipText = parsed.clipboardSyncText
                mainHandler.post {
                    val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
                    cm?.setPrimaryClip(ClipData.newPlainText("Pigeon Sync", clipText))
                }
            }
        }
        for (tx in parsed.transfers) {
            if (tx.status == 0 || tx.status == 1) {
                synchronized(trackedActiveIds) { trackedActiveIds.add(tx.id) }
            } else if (tx.status == 2 || tx.status == 5) {
                val wasActive = synchronized(trackedActiveIds) { trackedActiveIds.remove(tx.id) }
                if (wasActive) {
                    ReceiveService.postResultNotification(ctx, tx)
                }
                if (tx.direction == 0 && tx.status == 2) {
                    PendingQueueStore.remove(ctx, tx.id)
                }
            } else {
                synchronized(trackedActiveIds) { trackedActiveIds.remove(tx.id) }
                if (tx.direction == 0 && (tx.status == 3 || tx.status == 4)) {
                    PendingQueueStore.remove(ctx, tx.id)
                }
            }
        }
        val hasActiveTransfer = parsed.transfers.any { it.status == 0 || it.status == 1 }
        if (hasActiveTransfer != lastHasActiveTransfer) {
            lastHasActiveTransfer = hasActiveTransfer
            ReceiveService.syncTransferState(ctx, hasActiveTransfer)
            if (!hasActiveTransfer) {
                refreshPartialCacheInfo(ctx)
            }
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
        val activeRequestIds = parsed.pendingRequests.mapTo(HashSet()) { it.requestId }
        synchronized(notifiedRequestIds) {
            notifiedRequestIds.retainAll(activeRequestIds)
        }
        for (req in parsed.pendingRequests) {
            val shouldAutoAccept = synchronized(autoAcceptedIds) {
                !req.isPair && req.trusted && autoAcceptedIds.add(req.requestId)
            }
            if (shouldAutoAccept) {
                respondTransfer(ctx, req, true)
            } else if (!req.isPair && !req.trusted && _backgroundDiscoverable.value) {
                val shouldNotify = synchronized(notifiedRequestIds) { notifiedRequestIds.add(req.requestId) }
                if (shouldNotify) {
                    ReceiveService.postIncomingNotification(ctx, req)
                }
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
    private external fun nativeUpdateSettings(
        deviceName: String,
        autoAcceptTrusted: Boolean,
        clipboardSyncEnabled: Boolean,
        sendSpeedLimitBps: Long,
        receiveSpeedLimitBps: Long,
    )
    private external fun nativeBroadcastClipboard(text: String): Int
    private external fun nativeClearPartialCache()
    private external fun nativeRefreshDiscovery()
    private external fun nativeClearHistory()
    private external fun nativeStartWebShareSend(
        fds: IntArray,
        names: Array<String>,
        sizes: LongArray,
        requirePin: Boolean,
    ): Boolean
    private external fun nativeStartWebShareReceive(requirePin: Boolean): Boolean
    private external fun nativeStopWebShare()
    private external fun nativeWebShareStatusJson(): String
}
