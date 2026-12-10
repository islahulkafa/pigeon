package app.pigeon

import java.net.URLDecoder
import java.net.URLEncoder

data class ParsedConnectUri(
    val ip: String,
    val port: Int,
    val fingerprintHex: String?,
    val deviceName: String,
)

fun formatConnectUri(
    ip: String,
    port: Int,
    fingerprintHex: String,
    deviceName: String,
): String {
    val cleanIp = ip.trim()
    val host = if (cleanIp.contains(':') && !cleanIp.startsWith("[")) "[$cleanIp]" else cleanIp
    val base = "pigeon://$host:$port?fp=${fingerprintHex.lowercase()}"
    if (deviceName.isBlank()) return base
    val encoded = URLEncoder.encode(deviceName, Charsets.UTF_8.name()).replace("+", "%20")
    return "$base&name=$encoded"
}

fun parseConnectUri(raw: String): ParsedConnectUri? {
    val trimmed = raw.trim()
    if (!trimmed.startsWith("pigeon://")) return null
    val rest = trimmed.removePrefix("pigeon://")
    val qIdx = rest.indexOf('?')
    val authorityRaw = if (qIdx >= 0) rest.substring(0, qIdx) else rest
    val query = if (qIdx >= 0) rest.substring(qIdx + 1) else ""
    val authority = authorityRaw.substringBefore('/')

    val host: String
    val portStr: String
    if (authority.startsWith("[")) {
        val rb = authority.indexOf(']')
        if (rb < 0 || rb + 1 >= authority.length || authority[rb + 1] != ':') return null
        host = authority.substring(1, rb)
        portStr = authority.substring(rb + 2)
    } else {
        val colon = authority.lastIndexOf(':')
        if (colon <= 0) return null
        host = authority.substring(0, colon)
        portStr = authority.substring(colon + 1)
    }

    if (host.isBlank()) return null
    val port = portStr.toIntOrNull() ?: return null
    if (port !in 1..65535) return null

    var fp: String? = null
    var name = ""
    if (query.isNotEmpty()) {
        for (pair in query.split('&')) {
            val eq = pair.indexOf('=')
            if (eq <= 0) continue
            val k = pair.substring(0, eq)
            val v = pair.substring(eq + 1)
            when (k) {
                "fp" -> if (v.isNotEmpty()) {
                    if (v.length != 64 || !v.all { it in '0'..'9' || it in 'a'..'f' || it in 'A'..'F' }) {
                        return null
                    }
                    fp = v.lowercase()
                }
                "name" -> {
                    name = runCatching { URLDecoder.decode(v, Charsets.UTF_8.name()) }.getOrDefault(v)
                }
            }
        }
    }

    return ParsedConnectUri(
        ip = host,
        port = port,
        fingerprintHex = fp,
        deviceName = name,
    )
}
