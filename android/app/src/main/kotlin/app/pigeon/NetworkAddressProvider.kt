package app.pigeon

import java.net.Inet4Address
import java.net.NetworkInterface

data class LocalNetworkEndpoint(
    val label: String,
    val ip: String,
)

fun classifyInterfaceLabel(name: String): String? {
    val lower = name.lowercase()
    if (lower.startsWith("lo") || lower.startsWith("tun") || lower.startsWith("ppp") ||
        lower.startsWith("rmnet") || lower.startsWith("v4-rmnet") || lower.startsWith("ccmni") ||
        lower.startsWith("dummy")
    ) {
        return null
    }
    return when {
        lower.startsWith("rndis") || lower.startsWith("usb") || lower.startsWith("ncm") -> "USB"
        lower.startsWith("wlan") || lower.startsWith("swlan") || lower.startsWith("ap") -> "Wi-Fi"
        lower.startsWith("eth") || lower.startsWith("en") -> "LAN"
        else -> "LAN"
    }
}

fun formatFingerprintGroups(hex: String, maxChars: Int = 64): String {
    val clean = hex.trim().take(maxChars)
    if (clean.isEmpty()) return ""
    return clean.chunked(4).joinToString(" ")
}

object NetworkAddressProvider {
    fun activeIpv4Endpoints(): List<LocalNetworkEndpoint> {
        val result = mutableListOf<LocalNetworkEndpoint>()
        val seenIps = mutableSetOf<String>()
        val ifaces = runCatching { NetworkInterface.getNetworkInterfaces() }.getOrNull() ?: return emptyList()
        while (ifaces.hasMoreElements()) {
            val nif = ifaces.nextElement()
            val up = runCatching { nif.isUp && !nif.isLoopback && !nif.isPointToPoint }.getOrDefault(false)
            if (!up) continue
            val label = classifyInterfaceLabel(nif.name) ?: continue
            val addrs = nif.inetAddresses
            while (addrs.hasMoreElements()) {
                val addr = addrs.nextElement()
                if (addr is Inet4Address && !addr.isLoopbackAddress && !addr.isLinkLocalAddress) {
                    val host = addr.hostAddress ?: continue
                    if (seenIps.add(host)) {
                        result.add(LocalNetworkEndpoint(label = label, ip = host))
                    }
                }
            }
        }
        return result.sortedBy {
            when (it.label) {
                "USB" -> 0
                "Wi-Fi" -> 1
                else -> 2
            }
        }
    }
}
