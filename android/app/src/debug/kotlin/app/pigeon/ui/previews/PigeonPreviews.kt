package app.pigeon.ui.previews

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.tooling.preview.Preview
import app.pigeon.HistoryItem
import app.pigeon.LocalNetworkEndpoint
import app.pigeon.PeerItem
import app.pigeon.PendingFileItem
import app.pigeon.PendingRequestItem
import app.pigeon.PigeonUiSnapshot
import app.pigeon.TransferItem
import app.pigeon.TrustedItem
import app.pigeon.ui.screens.ActivityScreen
import app.pigeon.ui.screens.NearbyScreen
import app.pigeon.ui.screens.SettingsScreen
import app.pigeon.ui.sheets.IncomingTransferSheetContent
import app.pigeon.ui.sheets.PairingVerificationSheetContent
import app.pigeon.ui.theme.PigeonPalette
import app.pigeon.ui.theme.PigeonTheme
import app.pigeon.ui.theme.PigeonThemeMode

private val SampleSnapshot = PigeonUiSnapshot(
    deviceName = "Pixel 9 Pro",
    fingerprint = "569304292311b12caf093305bebb5dad2523f934c9cf4b88d6a525e86c57f853",
    tcpPort = 45615,
    discoverable = true,
    autoAcceptTrusted = true,
    running = true,
    peers = listOf(
        PeerItem("a1b2", "DESKTOP-7713CFE", "Windows", "172.25.246.84", 51519, manual = false, trusted = true),
        PeerItem("c3d4", "Workstation-Lab", "Windows", "192.168.1.44", 47821, manual = false, trusted = false),
    ),
    transfers = listOf(
        TransferItem(1L, 0, "DESKTOP-7713CFE", 1, "archive_2026_12.tar.zst", 3, 48_000_000L, 120_000_000L, 18_400_000L, false, "", "", ""),
    ),
    history = listOf(
        HistoryItem(2L, 1, "DESKTOP-7713CFE", 4, 12_480_000L, 2, false, "", "", ""),
        HistoryItem(3L, 0, "Workstation-Lab", 1, 840_000L, 3, false, "", "", "Declined"),
    ),
    trustedDevices = listOf(
        TrustedItem("a1b2c3d4e5f6071899aabbccddeeff0011223344", "DESKTOP-7713CFE"),
    ),
)

@Preview(showBackground = true)
@Composable
fun NearbyPopulatedDarkPreview() {
    PigeonTheme(themeMode = PigeonThemeMode.Dark) {
        Box(modifier = Modifier.background(PigeonPalette.current.bgCanvas)) {
            NearbyScreen(
                snap = SampleSnapshot,
                localEndpoints = listOf(LocalNetworkEndpoint("USB", "172.25.246.129")),
                pendingShareCount = 0,
                hasPendingShareText = false,
                onClearPendingShare = {},
                onCopyEndpoint = {},
                onAddByIp = {},
                onRefresh = {},
                onSend = {},
                onPair = {},
            )
        }
    }
}

@Preview(showBackground = true)
@Composable
fun NearbyEmptyLightPreview() {
    PigeonTheme(themeMode = PigeonThemeMode.Light) {
        Box(modifier = Modifier.background(PigeonPalette.current.bgCanvas)) {
            NearbyScreen(
                snap = SampleSnapshot.copy(peers = emptyList()),
                localEndpoints = listOf(LocalNetworkEndpoint("Wi-Fi", "192.168.1.192")),
                pendingShareCount = 0,
                hasPendingShareText = false,
                onClearPendingShare = {},
                onCopyEndpoint = {},
                onAddByIp = {},
                onRefresh = {},
                onSend = {},
                onPair = {},
            )
        }
    }
}

@Preview(showBackground = true)
@Composable
fun ActivityDarkPreview() {
    PigeonTheme(themeMode = PigeonThemeMode.Dark) {
        Box(modifier = Modifier.background(PigeonPalette.current.bgCanvas)) {
            ActivityScreen(
                transfers = SampleSnapshot.transfers,
                history = SampleSnapshot.history,
                onCancelTransfer = {},
                onRetryTransfer = {},
                onClearHistory = {},
                onOpenUri = {},
                onCopyText = {},
                onOpenUrl = {},
            )
        }
    }
}

@Preview(showBackground = true)
@Composable
fun SettingsDarkPreview() {
    PigeonTheme(themeMode = PigeonThemeMode.Dark) {
        Box(modifier = Modifier.background(PigeonPalette.current.bgCanvas)) {
            SettingsScreen(
                snap = SampleSnapshot,
                bgDiscoverable = false,
                themeMode = PigeonThemeMode.Dark,
                onToggleBg = {},
                onSaveSettings = { _, _, _, _, _ -> },
                onSelectThemeMode = {},
                onCopyFingerprint = {},
                onRevokeTrusted = {},
            )
        }
    }
}

@Preview(showBackground = true)
@Composable
fun PairingSheetDarkPreview() {
    PigeonTheme(themeMode = PigeonThemeMode.Dark) {
        Box(modifier = Modifier.background(PigeonPalette.current.bgSurface)) {
            PairingVerificationSheetContent(
                request = PendingRequestItem(
                    requestId = 1L,
                    isPair = true,
                    isText = false,
                    trusted = false,
                    peerName = "DESKTOP-7713CFE",
                    fingerprint = "a1b2",
                    pairingCode = "482917",
                    textContent = "",
                    fileCount = 0,
                    totalBytes = 0L,
                    files = emptyList(),
                ),
                onConfirm = {},
                onCancel = {},
            )
        }
    }
}

@Preview(showBackground = true)
@Composable
fun IncomingSheetDarkPreview() {
    PigeonTheme(themeMode = PigeonThemeMode.Dark) {
        Box(modifier = Modifier.background(PigeonPalette.current.bgSurface)) {
            IncomingTransferSheetContent(
                request = PendingRequestItem(
                    requestId = 2L,
                    isPair = false,
                    isText = false,
                    trusted = false,
                    peerName = "DESKTOP-7713CFE",
                    fingerprint = "a1b2",
                    pairingCode = "",
                    textContent = "",
                    fileCount = 2,
                    totalBytes = 14_820_000L,
                    files = listOf(
                        PendingFileItem("photos/DSC_0142.jpg", 4_200_000L),
                        PendingFileItem("docs/report_q4.pdf", 10_620_000L),
                    ),
                ),
                onAccept = {},
                onDecline = {},
            )
        }
    }
}
