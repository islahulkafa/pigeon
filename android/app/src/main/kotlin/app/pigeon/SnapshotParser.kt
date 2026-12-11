package app.pigeon

import android.os.Build
import org.json.JSONObject

internal fun parseSnapshotJson(raw: String, hasLocalRetry: (Long) -> Boolean): PigeonUiSnapshot {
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
                        canRetry = t.optBoolean("canRetry", false) ||
                            (direction == 0 && status == 5 && hasLocalRetry(txId)),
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
        clipboardSyncEnabled = obj.optBoolean("clipboardSyncEnabled", false),
        sendSpeedLimitBps = obj.optLong("sendSpeedLimitBps", 0L),
        receiveSpeedLimitBps = obj.optLong("receiveSpeedLimitBps", 0L),
        autoCopySeq = obj.optLong("autoCopySeq", 0L),
        autoCopyText = obj.optString("autoCopyText", ""),
        clipboardSyncSeq = obj.optLong("clipboardSyncSeq", 0L),
        clipboardSyncText = obj.optString("clipboardSyncText", ""),
        clipboardSyncSender = obj.optString("clipboardSyncSender", ""),
        running = obj.optBoolean("running", false),
        peers = peers,
        transfers = transfers,
        pendingRequests = pending,
        history = history,
        trustedDevices = trusted,
    )
}

internal fun parseWebShareStatusJson(raw: String): WebShareUiState? {
    val obj = runCatching { JSONObject(raw) }.getOrNull() ?: return null
    return WebShareUiState(
        running = obj.optBoolean("running", false),
        mode = obj.optInt("mode", 0),
        port = obj.optInt("port", 0),
        token = obj.optString("token"),
        pin = obj.optString("pin"),
        requirePin = obj.optBoolean("requirePin", false),
        fileCount = obj.optInt("fileCount", 0),
        totalBytes = obj.optLong("totalBytes", 0L),
        filesServed = obj.optLong("filesServed", 0L),
        filesReceived = obj.optLong("filesReceived", 0L),
        bytesTransferred = obj.optLong("bytesTransferred", 0L),
    )
}
