package app.pigeon

import java.security.MessageDigest
import java.util.Locale

fun formatBytes(bytes: Long): String {
    val kb = 1024.0
    val mb = kb * 1024.0
    val gb = mb * 1024.0
    val d = bytes.toDouble()
    return when {
        d >= gb -> String.format(Locale.US, "%.2f GiB", d / gb)
        d >= mb -> String.format(Locale.US, "%.1f MiB", d / mb)
        d >= kb -> String.format(Locale.US, "%.1f KiB", d / kb)
        else -> "$bytes B"
    }
}

fun formatEta(seconds: Long): String {
    if (seconds < 0L) return ""
    val mins = seconds / 60L
    val remSecs = seconds % 60L
    val hours = mins / 60L
    val remMins = mins % 60L
    return when {
        hours > 0L -> "${hours}h ${remMins}m left"
        mins > 0L -> "${mins}m ${remSecs}s left"
        else -> "${remSecs}s left"
    }
}

fun formatTransferRate(bytesPerSec: Long): String = "${formatBytes(bytesPerSec)}/s"

fun formatCount(count: Int, singular: String, plural: String = "${singular}s"): String =
    if (count == 1) "$count $singular" else "$count $plural"

fun isHttpUrl(text: String): Boolean {
    val trimmed = text.trim()
    return trimmed.startsWith("http://", ignoreCase = true) ||
        trimmed.startsWith("https://", ignoreCase = true)
}

fun formatFingerprintGroups(hex: String, maxChars: Int = 64): String {
    val clean = hex.trim().take(maxChars)
    if (clean.isEmpty()) return ""
    return clean.chunked(4).joinToString(" ")
}

fun sha256Hex(text: String): String {
    val digest = MessageDigest.getInstance("SHA-256").digest(text.toByteArray(Charsets.UTF_8))
    return buildString(digest.size * 2) {
        for (b in digest) {
            val v = b.toInt() and 0xFF
            append(Character.forDigit(v ushr 4, 16))
            append(Character.forDigit(v and 0x0F, 16))
        }
    }
}
