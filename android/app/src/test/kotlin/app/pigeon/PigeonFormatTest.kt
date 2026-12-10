package app.pigeon

import app.pigeon.ui.screens.formatEta
import app.pigeon.ui.sheets.isHttpUrl
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class PigeonFormatTest {
    @Test
    fun formatBytesHandlesUnits() {
        assertEquals("0 B", formatBytes(0))
        assertEquals("512 B", formatBytes(512))
        assertEquals("1.0 KiB", formatBytes(1024))
        assertEquals("1.5 MiB", formatBytes(1536 * 1024))
        assertEquals("2.00 GiB", formatBytes(2L * 1024 * 1024 * 1024))
    }

    @Test
    fun classifyInterfaceLabelsFilterTunnelsAndIdentifyUsb() {
        assertEquals("USB", classifyInterfaceLabel("rndis0"))
        assertEquals("USB", classifyInterfaceLabel("usb0"))
        assertEquals("Wi-Fi", classifyInterfaceLabel("wlan0"))
        assertEquals("LAN", classifyInterfaceLabel("eth0"))
        assertNull(classifyInterfaceLabel("tun0"))
        assertNull(classifyInterfaceLabel("lo"))
        assertNull(classifyInterfaceLabel("rmnet_data0"))
    }

    @Test
    fun formatFingerprintGroupsChunksByFour() {
        assertEquals("5693 0429 2311 b12c", formatFingerprintGroups("569304292311b12c"))
        assertEquals("", formatFingerprintGroups(""))
    }

    @Test
    fun httpUrlAndRelativeFolderPathHelpersWork() {
        assertTrue(isHttpUrl("https://example.com/file"))
        assertTrue(isHttpUrl("  http://172.25.246.84:8080/test  "))
        assertFalse(isHttpUrl("not a url"))
        assertFalse(isHttpUrl("file:///sdcard/test"))

        assertEquals("Folder/sub/doc.pdf", buildRelativeFolderPath("Folder/sub", "doc.pdf"))
        assertEquals("doc.pdf", buildRelativeFolderPath("", "doc.pdf"))
    }

    @Test
    fun formatEtaAndResumeKeyHelpersWork() {
        assertEquals("", formatEta(-1))
        assertEquals("45s left", formatEta(45))
        assertEquals("2m 5s left", formatEta(125))
        assertEquals("1h 2m left", formatEta(3720))

        val k1 = computeResumeKey("ABCDEF0123456789", "docs/report.pdf", 4096L)
        val k2 = computeResumeKey("abcdef0123456789", "docs\\report.pdf", 4096L)
        assertEquals(32, k1.length)
        assertEquals(k1, k2)
    }

    @Test
    fun notificationProgressHelpersWork() {
        assertEquals(0, computeProgressPermille(0L, 0L))
        assertEquals(500, computeProgressPermille(50L, 100L))
        assertEquals(1000, computeProgressPermille(200L, 100L))

        val tx = TransferItem(
            id = 1L,
            direction = 0,
            peerName = "Windows",
            status = 1,
            currentFile = "big.zip",
            fileCount = 1,
            bytesTransferred = 512L * 1024L * 1024L,
            totalBytes = 1024L * 1024L * 1024L,
            speedBps = 20L * 1024L * 1024L,
            isText = false,
            textContent = "",
            primaryPath = "",
            error = "",
            etaSeconds = 25L,
            retryAttempt = 0,
            canRetry = false,
        )
        assertEquals("512.0 MiB / 1.00 GiB, 20.0 MiB/s, 25s left", formatTransferNotificationText(tx))
        assertEquals(
            "512.0 MiB / 1.00 GiB, Reconnecting (2/3)",
            formatTransferNotificationText(tx.copy(retryAttempt = 2)),
        )
    }

    @Test
    fun tileSubtitleFormatsStatesCleanly() {
        assertEquals("Off", formatTileSubtitle(false, 0, "172.25.246.129"))
        assertEquals("172.25.246.129", formatTileSubtitle(true, 0, "172.25.246.129"))
        assertEquals("Discoverable", formatTileSubtitle(true, 0, null))
        assertEquals("2 transferring", formatTileSubtitle(false, 2, "172.25.246.129"))
    }

    @Test
    fun connectUriRoundTripsAndValidates() {
        val fp = "0123456789abcdef".repeat(4)
        val uri = formatConnectUri("172.25.246.151", 47821, fp, "My Desktop & PC")
        val parsed = parseConnectUri(uri)
        assertEquals("172.25.246.151", parsed?.ip)
        assertEquals(47821, parsed?.port)
        assertEquals(fp, parsed?.fingerprintHex)
        assertEquals("My Desktop & PC", parsed?.deviceName)

        assertNull(parseConnectUri("https://192.168.1.1:47821"))
        assertNull(parseConnectUri("pigeon://192.168.1.1:0"))
        assertNull(parseConnectUri("pigeon://192.168.1.1:47821?fp=bad"))
    }
}
