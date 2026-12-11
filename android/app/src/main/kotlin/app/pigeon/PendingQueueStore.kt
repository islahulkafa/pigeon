package app.pigeon

import android.content.Context
import android.net.Uri
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

data class PersistedAndroidSend(
    val id: Long,
    val peerName: String,
    val peerFingerprint: String,
    val lastIp: String,
    val lastPort: Int,
    val uris: List<String>,
    val isFolderTree: Boolean,
    val fileCount: Int,
    val totalBytes: Long,
    val createdAtMs: Long,
)

object PendingQueueStore {
    private const val QUEUE_FILE = "pending_send_queue.json"
    private const val MAX_AGE_MS = 7L * 24L * 3600L * 1000L
    private val lock = Any()

    fun loadValid(context: Context): List<PersistedAndroidSend> {
        synchronized(lock) {
            val now = System.currentTimeMillis()
            val arr = loadArrayLocked(context)
            val valid = mutableListOf<PersistedAndroidSend>()
            val filteredArr = JSONArray()
            for (i in 0 until arr.length()) {
                val obj = arr.optJSONObject(i) ?: continue
                val createdAt = obj.optLong("createdAtMs", 0L)
                if ((now - createdAt) > MAX_AGE_MS) continue
                val urisArr = obj.optJSONArray("uris") ?: continue
                val uriList = mutableListOf<String>()
                var allReadable = urisArr.length() > 0
                val isTree = obj.optBoolean("isFolderTree", false)
                for (j in 0 until urisArr.length()) {
                    val u = urisArr.optString(j)
                    if (u.isEmpty()) {
                        allReadable = false
                        break
                    }
                    if (!isTree) {
                        val canRead = runCatching {
                            context.contentResolver.openFileDescriptor(Uri.parse(u), "r")?.use { true } ?: false
                        }.getOrDefault(false)
                        if (!canRead) {
                            allReadable = false
                            break
                        }
                    }
                    uriList.add(u)
                }
                if (!allReadable) continue
                valid.add(
                    PersistedAndroidSend(
                        id = obj.optLong("id", System.currentTimeMillis()),
                        peerName = obj.optString("peerName", "Device"),
                        peerFingerprint = obj.optString("peerFingerprint", ""),
                        lastIp = obj.optString("lastIp", ""),
                        lastPort = obj.optInt("lastPort", 0),
                        uris = uriList,
                        isFolderTree = isTree,
                        fileCount = obj.optInt("fileCount", uriList.size),
                        totalBytes = obj.optLong("totalBytes", 0L),
                        createdAtMs = createdAt,
                    )
                )
                filteredArr.put(obj)
            }
            if (filteredArr.length() != arr.length()) {
                saveArrayLocked(context, filteredArr)
            }
            return valid
        }
    }

    fun upsert(context: Context, item: PersistedAndroidSend) {
        synchronized(lock) {
            val arr = loadArrayLocked(context)
            val next = JSONArray()
            next.put(
                JSONObject().apply {
                    put("id", item.id)
                    put("peerName", item.peerName)
                    put("peerFingerprint", item.peerFingerprint)
                    put("lastIp", item.lastIp)
                    put("lastPort", item.lastPort)
                    put("isFolderTree", item.isFolderTree)
                    put("fileCount", item.fileCount)
                    put("totalBytes", item.totalBytes)
                    put("createdAtMs", item.createdAtMs)
                    put("uris", JSONArray(item.uris))
                }
            )
            for (i in 0 until arr.length()) {
                val obj = arr.optJSONObject(i) ?: continue
                if (obj.optLong("id", -1L) != item.id) {
                    next.put(obj)
                }
            }
            saveArrayLocked(context, next)
        }
    }

    fun remove(context: Context, id: Long) {
        synchronized(lock) {
            val arr = loadArrayLocked(context)
            val next = JSONArray()
            for (i in 0 until arr.length()) {
                val obj = arr.optJSONObject(i) ?: continue
                if (obj.optLong("id", -1L) != id) {
                    next.put(obj)
                }
            }
            saveArrayLocked(context, next)
        }
    }

    private fun loadArrayLocked(context: Context): JSONArray {
        val file = File(context.filesDir, QUEUE_FILE)
        if (!file.exists()) return JSONArray()
        return runCatching { JSONArray(file.readText()) }.getOrElse { JSONArray() }
    }

    private fun saveArrayLocked(context: Context, arr: JSONArray) {
        val file = File(context.filesDir, QUEUE_FILE)
        runCatching { file.writeText(arr.toString()) }
    }
}
