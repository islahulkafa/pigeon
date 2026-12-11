package app.pigeon.ui.sheets

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import app.pigeon.LocalNetworkEndpoint
import app.pigeon.PigeonBridge
import app.pigeon.formatBytes
import app.pigeon.formatCount
import app.pigeon.ui.components.PigeonPrimaryButton
import app.pigeon.ui.components.PigeonSwitch
import app.pigeon.ui.components.QrCodeCard
import app.pigeon.ui.components.SegmentedTabBar
import app.pigeon.ui.theme.MonoTextStyle
import app.pigeon.ui.theme.PigeonPalette

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun WebShareSheet(
    localEndpoints: List<LocalNetworkEndpoint>,
    onCopyLink: (String) -> Unit,
    onDismiss: () -> Unit,
) {
    val palette = PigeonPalette.current
    val context = LocalContext.current
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    val ws by PigeonBridge.webShareState.collectAsState()

    var activeTab by remember { mutableIntStateOf(0) } // 0 = Share, 1 = Receive
    var requirePin by remember { mutableStateOf(false) }
    var selectedUris by remember { mutableStateOf<List<android.net.Uri>>(emptyList()) }
    var selectedEpIdx by remember { mutableIntStateOf(0) }

    val pickFilesLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenMultipleDocuments(),
    ) { uris ->
        if (uris.isNotEmpty()) {
            selectedUris = uris
            PigeonBridge.startWebShareSend(context, uris, requirePin)
        }
    }

    DisposableEffect(Unit) {
        onDispose {
            PigeonBridge.stopWebShare()
        }
    }

    val safeIdx = selectedEpIdx.coerceIn(0, (localEndpoints.size - 1).coerceAtLeast(0))
    val activeEp = localEndpoints.getOrNull(safeIdx)
    val shareUrl = remember(ws.running, ws.port, ws.token, activeEp) {
        if (ws.running && ws.port > 0 && ws.token.isNotEmpty() && activeEp != null) {
            "http://${activeEp.ip}:${ws.port}/${ws.token}/"
        } else {
            ""
        }
    }

    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheetState,
        containerColor = palette.bgSurface,
        contentColor = palette.textPrimary,
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 20.dp)
                .padding(bottom = 28.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            SegmentedTabBar(
                labels = listOf("Send", "Receive"),
                selectedIndex = activeTab,
                onSelect = { idx ->
                    activeTab = idx
                    if (idx == 1) {
                        PigeonBridge.startWebShareReceive(requirePin)
                    } else if (selectedUris.isNotEmpty()) {
                        PigeonBridge.startWebShareSend(context, selectedUris, requirePin)
                    } else {
                        PigeonBridge.stopWebShare()
                    }
                },
            )

            Spacer(Modifier.height(14.dp))

            if (activeTab == 0) {
                OutlinedButton(
                    onClick = { pickFilesLauncher.launch(arrayOf("*/*")) },
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        text = if (selectedUris.isEmpty()) "Choose Files" else "${formatCount(selectedUris.size, "file")} selected",
                        color = palette.textPrimary,
                    )
                }
                Spacer(Modifier.height(8.dp))
            } else {
                Text(
                    text = "Upload from any browser on this network",
                    style = MaterialTheme.typography.bodySmall,
                    color = palette.textSecondary,
                )
                Spacer(Modifier.height(8.dp))
            }

            if (localEndpoints.isNotEmpty()) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .horizontalScroll(rememberScrollState()),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    localEndpoints.forEachIndexed { idx, ep ->
                        FilterChip(
                            selected = idx == safeIdx,
                            onClick = { selectedEpIdx = idx },
                            label = { Text("${ep.label} (${ep.ip})") },
                            colors = FilterChipDefaults.filterChipColors(
                                selectedContainerColor = palette.accent.copy(alpha = 0.14f),
                                selectedLabelColor = palette.accent,
                            ),
                        )
                    }
                }
            }

            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(vertical = 4.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
            ) {
                Column {
                    Text(
                        text = "Require PIN",
                        style = MaterialTheme.typography.bodyMedium,
                        color = palette.textPrimary,
                    )
                    if (requirePin && ws.running && ws.pin.isNotEmpty()) {
                        Text(
                            text = "PIN: ${ws.pin}",
                            style = MonoTextStyle,
                            color = palette.accent,
                        )
                    }
                }
                PigeonSwitch(
                    checked = requirePin,
                    onCheckedChange = { checked ->
                        requirePin = checked
                        if (activeTab == 1) {
                            PigeonBridge.startWebShareReceive(checked)
                        } else if (selectedUris.isNotEmpty()) {
                            PigeonBridge.startWebShareSend(context, selectedUris, checked)
                        }
                    },
                )
            }

            Spacer(Modifier.height(8.dp))

            if (shareUrl.isNotEmpty()) {
                QrCodeCard(payload = shareUrl, size = 210.dp)
                Spacer(Modifier.height(10.dp))
                Text(
                    text = shareUrl,
                    style = MonoTextStyle,
                    color = palette.textSecondary,
                )
                Spacer(Modifier.height(4.dp))
                val stats = if (activeTab == 0) {
                    "Served ${formatCount(ws.filesServed.toInt(), "file")}, ${formatBytes(ws.bytesTransferred)}"
                } else {
                    "Received ${formatCount(ws.filesReceived.toInt(), "file")}, ${formatBytes(ws.bytesTransferred)}"
                }
                Text(
                    text = stats,
                    style = MaterialTheme.typography.bodySmall,
                    color = palette.accent,
                )
                Spacer(Modifier.height(12.dp))
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    OutlinedButton(
                        onClick = onDismiss,
                        modifier = Modifier.weight(1f),
                    ) {
                        Text("Stop", color = palette.textPrimary)
                    }
                    PigeonPrimaryButton(
                        text = "Copy Link",
                        onClick = { onCopyLink(shareUrl) },
                        modifier = Modifier.weight(1f),
                    )
                }
            } else {
                Text(
                    text = if (activeTab == 0) "Select files to share" else "Starting...",
                    style = MaterialTheme.typography.bodySmall,
                    color = palette.textMuted,
                    modifier = Modifier.padding(vertical = 24.dp),
                )
            }
        }
    }
}
