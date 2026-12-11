package app.pigeon

import android.content.ContentValues
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.DocumentsContract
import android.provider.MediaStore
import android.provider.OpenableColumns
import androidx.annotation.RequiresApi
import org.json.JSONObject
import java.io.File
import java.security.MessageDigest

data class OpenedReadSource(
    val fd: Int,
    val name: String,
    val size: Long,
)

data class PendingMediaEntry(
    val uri: Uri,
    val fd: Int,
    val displayPath: String,
    val resumeKey: String,
)

data class PartialCacheInfo(
    val fileCount: Int = 0,
    val totalBytes: Long = 0L,
)

object MediaStoreSink {
    fun openReadSources(context: Context, uris: List<Uri>): List<OpenedReadSource> {
        val resolver = context.contentResolver
        val out = mutableListOf<OpenedReadSource>()
        for ((index, uri) in uris.withIndex()) {
            var displayName = "file_${index + 1}"
            var size = 0L
            resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE), null, null, null)
                ?.use { cursor ->
                    if (cursor.moveToFirst()) {
                        val nameIdx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                        val sizeIdx = cursor.getColumnIndex(OpenableColumns.SIZE)
                        if (nameIdx >= 0 && !cursor.isNull(nameIdx)) {
                            displayName = cursor.getString(nameIdx)
                        }
                        if (sizeIdx >= 0 && !cursor.isNull(sizeIdx)) {
                            size = cursor.getLong(sizeIdx)
                        }
                    }
                }
            val pfd = resolver.openFileDescriptor(uri, "r") ?: continue
            val actualSize = if (size > 0L) size else pfd.statSize.coerceAtLeast(0L)
            out.add(OpenedReadSource(pfd.detachFd(), displayName, actualSize))
        }
        return out
    }

    fun openFolderTreeSources(context: Context, treeUri: Uri, maxFiles: Int = 2000): List<OpenedReadSource> {
        val resolver = context.contentResolver
        val rootDocId = runCatching { DocumentsContract.getTreeDocumentId(treeUri) }.getOrNull() ?: return emptyList()
        val rootName = queryDocumentName(context, treeUri, rootDocId) ?: "Folder"
        val out = mutableListOf<OpenedReadSource>()

        fun walk(docId: String, prefix: String) {
            if (out.size >= maxFiles) return
            val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, docId)
            val projection = arrayOf(
                DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_SIZE,
            )
            resolver.query(childrenUri, projection, null, null, null)?.use { cursor ->
                val idCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
                val nameCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
                val mimeCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_MIME_TYPE)
                val sizeCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_SIZE)
                while (cursor.moveToNext() && out.size < maxFiles) {
                    val childId = if (idCol >= 0) cursor.getString(idCol) else continue
                    val name = if (nameCol >= 0 && !cursor.isNull(nameCol)) cursor.getString(nameCol) else continue
                    val mime = if (mimeCol >= 0 && !cursor.isNull(mimeCol)) cursor.getString(mimeCol) else ""
                    val size = if (sizeCol >= 0 && !cursor.isNull(sizeCol)) cursor.getLong(sizeCol) else 0L
                    val relPath = buildRelativeFolderPath(prefix, name)
                    if (mime == DocumentsContract.Document.MIME_TYPE_DIR) {
                        walk(childId, relPath)
                    } else {
                        val docUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, childId)
                        val pfd = runCatching { resolver.openFileDescriptor(docUri, "r") }.getOrNull() ?: continue
                        val actualSize = if (size > 0L) size else pfd.statSize.coerceAtLeast(0L)
                        out.add(OpenedReadSource(pfd.detachFd(), relPath, actualSize))
                    }
                }
            }
        }

        walk(rootDocId, rootName)
        return out
    }

    private fun queryDocumentName(context: Context, treeUri: Uri, docId: String): String? {
        val docUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, docId)
        context.contentResolver.query(
            docUri,
            arrayOf(DocumentsContract.Document.COLUMN_DISPLAY_NAME),
            null,
            null,
            null,
        )?.use { cursor ->
            if (cursor.moveToFirst()) {
                val idx = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
                if (idx >= 0 && !cursor.isNull(idx)) {
                    return cursor.getString(idx)
                }
            }
        }
        return null
    }

    private const val RESUME_INDEX_FILE = "pigeon_resume_index.json"
    private const val RESUME_MAX_AGE_MS = 24L * 3600L * 1000L
    private val indexLock = Any()

    @RequiresApi(Build.VERSION_CODES.Q)
    fun openMediaStoreSinks(
        context: Context,
        senderFingerprint: String,
        files: List<PendingFileItem>,
    ): List<PendingMediaEntry> {
        val resolver = context.contentResolver
        val out = mutableListOf<PendingMediaEntry>()
        val nowMs = System.currentTimeMillis()
        synchronized(indexLock) {
            val index = loadIndexLocked(context)
            for (file in files) {
                val resumeKey = computeResumeKey(senderFingerprint, file.path, file.size)
                val existingObj = index.optJSONObject(resumeKey)
                var reusedEntry: PendingMediaEntry? = null
                if (existingObj != null) {
                    val uriStr = existingObj.optString("uri")
                    if (uriStr.isNotEmpty()) {
                        val existingUri = Uri.parse(uriStr)
                        val pfd = runCatching { resolver.openFileDescriptor(existingUri, "rw") }.getOrNull()
                        if (pfd != null) {
                            existingObj.put("updatedAtMs", nowMs)
                            reusedEntry = PendingMediaEntry(
                                uri = existingUri,
                                fd = pfd.detachFd(),
                                displayPath = existingUri.toString(),
                                resumeKey = resumeKey,
                            )
                        } else {
                            index.remove(resumeKey)
                        }
                    }
                }
                if (reusedEntry != null) {
                    out.add(reusedEntry)
                    continue
                }

                val normalized = file.path.replace('\\', '/').trimStart('/')
                val slash = normalized.lastIndexOf('/')
                val relDir = if (slash > 0) {
                    "${Environment.DIRECTORY_DOWNLOADS}/Pigeon/${normalized.substring(0, slash)}"
                } else {
                    "${Environment.DIRECTORY_DOWNLOADS}/Pigeon"
                }
                val fileName = if (slash >= 0) normalized.substring(slash + 1) else normalized

                val values = ContentValues().apply {
                    put(MediaStore.Downloads.DISPLAY_NAME, fileName)
                    put(MediaStore.Downloads.RELATIVE_PATH, relDir)
                    put(MediaStore.Downloads.IS_PENDING, 1)
                }
                val uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values) ?: break
                val pfd = runCatching { resolver.openFileDescriptor(uri, "rw") }.getOrNull()
                    ?: runCatching { resolver.openFileDescriptor(uri, "w") }.getOrNull()
                if (pfd == null) {
                    runCatching { resolver.delete(uri, null, null) }
                    break
                }
                index.put(
                    resumeKey,
                    JSONObject().apply {
                        put("uri", uri.toString())
                        put("updatedAtMs", nowMs)
                    },
                )
                out.add(PendingMediaEntry(uri, pfd.detachFd(), uri.toString(), resumeKey))
            }
            saveIndexLocked(context, index)
        }
        return out
    }

    fun commitEntries(context: Context, entries: List<PendingMediaEntry>) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return
        val values = ContentValues().apply { put(MediaStore.Downloads.IS_PENDING, 0) }
        synchronized(indexLock) {
            val index = loadIndexLocked(context)
            for (entry in entries) {
                runCatching { context.contentResolver.update(entry.uri, values, null, null) }
                index.remove(entry.resumeKey)
            }
            saveIndexLocked(context, index)
        }
    }

    fun preserveEntries(context: Context, entries: List<PendingMediaEntry>) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return
        val nowMs = System.currentTimeMillis()
        synchronized(indexLock) {
            val index = loadIndexLocked(context)
            for (entry in entries) {
                index.put(
                    entry.resumeKey,
                    JSONObject().apply {
                        put("uri", entry.uri.toString())
                        put("updatedAtMs", nowMs)
                    },
                )
            }
            saveIndexLocked(context, index)
        }
    }

    fun abortEntries(context: Context, entries: List<PendingMediaEntry>) {
        synchronized(indexLock) {
            val index = loadIndexLocked(context)
            for (entry in entries) {
                runCatching { context.contentResolver.delete(entry.uri, null, null) }
                index.remove(entry.resumeKey)
            }
            saveIndexLocked(context, index)
        }
    }

    @RequiresApi(Build.VERSION_CODES.Q)
    fun openSingleWebUploadSink(context: Context, filename: String): PendingMediaEntry? {
        val resolver = context.contentResolver
        val cleanName = filename.replace('\\', '/').substringAfterLast('/').ifBlank { "upload.bin" }
        val values = ContentValues().apply {
            put(MediaStore.Downloads.DISPLAY_NAME, cleanName)
            put(MediaStore.Downloads.RELATIVE_PATH, "${Environment.DIRECTORY_DOWNLOADS}/Pigeon")
            put(MediaStore.Downloads.IS_PENDING, 1)
        }
        val uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values) ?: return null
        val pfd = runCatching { resolver.openFileDescriptor(uri, "rw") }.getOrNull()
            ?: runCatching { resolver.openFileDescriptor(uri, "w") }.getOrNull()
        if (pfd == null) {
            runCatching { resolver.delete(uri, null, null) }
            return null
        }
        return PendingMediaEntry(uri, pfd.detachFd(), uri.toString(), "")
    }

    fun commitSingleEntry(context: Context, entry: PendingMediaEntry) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return
        val values = ContentValues().apply { put(MediaStore.Downloads.IS_PENDING, 0) }
        runCatching { context.contentResolver.update(entry.uri, values, null, null) }
    }

    fun abortSingleEntry(context: Context, entry: PendingMediaEntry) {
        runCatching { context.contentResolver.delete(entry.uri, null, null) }
    }

    fun pruneStaleResumeEntries(context: Context, maxAgeMs: Long = RESUME_MAX_AGE_MS) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return
        val cutoff = System.currentTimeMillis() - maxAgeMs
        synchronized(indexLock) {
            val index = loadIndexLocked(context)
            val staleKeys = mutableListOf<String>()
            val keys = index.keys()
            while (keys.hasNext()) {
                val key = keys.next()
                val obj = index.optJSONObject(key)
                val updatedAt = obj?.optLong("updatedAtMs", 0L) ?: 0L
                if (updatedAt < cutoff) {
                    val uriStr = obj?.optString("uri").orEmpty()
                    if (uriStr.isNotEmpty()) {
                        runCatching { context.contentResolver.delete(Uri.parse(uriStr), null, null) }
                    }
                    staleKeys.add(key)
                }
            }
            staleKeys.forEach { index.remove(it) }
            if (staleKeys.isNotEmpty()) {
                saveIndexLocked(context, index)
            }
        }
    }

    fun inspectPartialCache(context: Context): PartialCacheInfo {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return PartialCacheInfo()
        synchronized(indexLock) {
            val index = loadIndexLocked(context)
            var count = 0
            var totalBytes = 0L
            val keys = index.keys()
            while (keys.hasNext()) {
                val key = keys.next()
                val uriStr = index.optJSONObject(key)?.optString("uri").orEmpty()
                if (uriStr.isEmpty()) continue
                val uri = runCatching { Uri.parse(uriStr) }.getOrNull() ?: continue
                runCatching {
                    context.contentResolver.openFileDescriptor(uri, "r")?.use { pfd ->
                        count++
                        totalBytes += pfd.statSize.coerceAtLeast(0L)
                    }
                }
            }
            return PartialCacheInfo(fileCount = count, totalBytes = totalBytes)
        }
    }

    fun clearPartialCache(context: Context) {
        synchronized(indexLock) {
            val index = loadIndexLocked(context)
            val keys = index.keys()
            while (keys.hasNext()) {
                val key = keys.next()
                val uriStr = index.optJSONObject(key)?.optString("uri").orEmpty()
                if (uriStr.isNotEmpty()) {
                    runCatching { context.contentResolver.delete(Uri.parse(uriStr), null, null) }
                }
            }
            saveIndexLocked(context, JSONObject())
        }
    }

    private fun loadIndexLocked(context: Context): JSONObject {
        val file = File(context.filesDir, RESUME_INDEX_FILE)
        if (!file.exists()) return JSONObject()
        return runCatching { JSONObject(file.readText()) }.getOrElse { JSONObject() }
    }

    private fun saveIndexLocked(context: Context, index: JSONObject) {
        val file = File(context.filesDir, RESUME_INDEX_FILE)
        runCatching { file.writeText(index.toString()) }
    }
}

fun computeResumeKey(senderFingerprint: String, relativePath: String, totalBytes: Long): String {
    val cleanRel = relativePath.replace('\\', '/').trimStart('/')
    val input = "${senderFingerprint.lowercase()}\n$cleanRel\n$totalBytes".toByteArray(Charsets.UTF_8)
    val digest = MessageDigest.getInstance("SHA-256").digest(input)
    val sb = StringBuilder(32)
    for (i in 0 until 16) {
        sb.append(String.format("%02x", digest[i].toInt() and 0xFF))
    }
    return sb.toString()
}

fun buildRelativeFolderPath(prefix: String, childName: String): String {
    val cleanChild = childName.replace('\\', '/').trim('/')
    val cleanPrefix = prefix.replace('\\', '/').trim('/')
    return if (cleanPrefix.isEmpty()) cleanChild else "$cleanPrefix/$cleanChild"
}
