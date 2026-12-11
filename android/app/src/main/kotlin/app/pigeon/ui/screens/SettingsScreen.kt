package app.pigeon.ui.screens

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import app.pigeon.PartialCacheInfo
import app.pigeon.PigeonUiSnapshot
import app.pigeon.formatBytes
import app.pigeon.formatCount
import app.pigeon.formatFingerprintGroups
import app.pigeon.ui.components.PigeonOutlinedField
import app.pigeon.ui.components.PigeonPrimaryButton
import app.pigeon.ui.components.PigeonSurfaceCard
import app.pigeon.ui.components.PigeonSwitch
import app.pigeon.ui.components.SectionHeaderRow
import app.pigeon.ui.icons.PigeonIcons
import app.pigeon.ui.theme.MonoTextStyle
import app.pigeon.ui.theme.PigeonPalette
import app.pigeon.ui.theme.PigeonThemeMode
import java.util.Locale

@Composable
fun SettingsScreen(
    snap: PigeonUiSnapshot,
    bgDiscoverable: Boolean,
    themeMode: PigeonThemeMode,
    partialCacheInfo: PartialCacheInfo = PartialCacheInfo(),
    onToggleBg: (Boolean) -> Unit,
    onSaveSettings: (String, Boolean, Boolean, Long, Long) -> Unit,
    onSelectThemeMode: (PigeonThemeMode) -> Unit,
    onClearPartialCache: () -> Unit = {},
    onCopyFingerprint: (String) -> Unit,
    onRevokeTrusted: (String) -> Unit,
    modifier: Modifier = Modifier,
) {
    val palette = PigeonPalette.current
    var nameDraft by remember(snap.deviceName) { mutableStateOf(snap.deviceName) }
    var autoAccept by remember(snap.autoAcceptTrusted) { mutableStateOf(snap.autoAcceptTrusted) }
    var clipboardSync by remember(snap.clipboardSyncEnabled) { mutableStateOf(snap.clipboardSyncEnabled) }
    var sendLimitBps by remember(snap.sendSpeedLimitBps) { mutableStateOf(snap.sendSpeedLimitBps) }
    var recvLimitBps by remember(snap.receiveSpeedLimitBps) { mutableStateOf(snap.receiveSpeedLimitBps) }
    var customTargetIsSend by remember { mutableStateOf<Boolean?>(null) }
    var customInputText by remember { mutableStateOf("") }
    val nameDirty = nameDraft.trim().isNotEmpty() && nameDraft.trim() != snap.deviceName
    val presets = remember {
        listOf(
            0L to "Unlimited",
            5L * 1024L * 1024L to "5 MiB/s",
            10L * 1024L * 1024L to "10 MiB/s",
            25L * 1024L * 1024L to "25 MiB/s",
            50L * 1024L * 1024L to "50 MiB/s",
        )
    }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = PaddingValues(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        item(key = "identity_header") {
            SectionHeaderRow(title = "Identity")
        }

        item(key = "identity_card") {
            PigeonSurfaceCard(contentPadding = 16.dp) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    PigeonOutlinedField(
                        value = nameDraft,
                        onValueChange = { nameDraft = it },
                        label = "Device name",
                        modifier = Modifier.weight(1f),
                    )
                    Spacer(Modifier.width(10.dp))
                    PigeonPrimaryButton(
                        text = "Save",
                        enabled = nameDirty,
                        onClick = {
                            onSaveSettings(nameDraft.trim(), autoAccept, clipboardSync, sendLimitBps, recvLimitBps)
                        },
                    )
                }

                Spacer(Modifier.height(16.dp))
                HorizontalDivider(thickness = 1.dp, color = palette.borderSubtle)
                Spacer(Modifier.height(12.dp))

                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = "Fingerprint",
                        style = MaterialTheme.typography.labelMedium,
                        color = palette.textSecondary,
                    )
                    if (snap.fingerprint.isNotEmpty()) {
                        IconButton(
                            onClick = { onCopyFingerprint(snap.fingerprint) },
                            modifier = Modifier.size(32.dp),
                        ) {
                            Icon(
                                imageVector = PigeonIcons.Copy,
                                contentDescription = "Copy fingerprint",
                                tint = palette.textSecondary,
                                modifier = Modifier.size(16.dp),
                            )
                        }
                    }
                }
                Spacer(Modifier.height(4.dp))
                Text(
                    text = formatFingerprintGroups(snap.fingerprint).ifEmpty { "Unavailable" },
                    style = MonoTextStyle,
                    color = palette.textMuted,
                )
            }
        }

        item(key = "discovery_header") {
            Spacer(Modifier.height(4.dp))
            SectionHeaderRow(title = "Discovery and transfer")
        }

        item(key = "discovery_card") {
            PigeonSurfaceCard(contentPadding = 0.dp) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 12.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = "Background discovery",
                        style = MaterialTheme.typography.bodyLarge,
                        color = palette.textPrimary,
                        modifier = Modifier.weight(1f),
                    )
                    Spacer(Modifier.width(12.dp))
                    PigeonSwitch(
                        checked = bgDiscoverable,
                        onCheckedChange = onToggleBg,
                    )
                }

                HorizontalDivider(
                    modifier = Modifier.padding(horizontal = 16.dp),
                    thickness = 1.dp,
                    color = palette.borderSubtle,
                )

                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 12.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = "Auto-accept trusted",
                        style = MaterialTheme.typography.bodyLarge,
                        color = palette.textPrimary,
                        modifier = Modifier.weight(1f),
                    )
                    Spacer(Modifier.width(12.dp))
                    PigeonSwitch(
                        checked = autoAccept,
                        onCheckedChange = { enabled ->
                            autoAccept = enabled
                            onSaveSettings(
                                nameDraft.trim().ifEmpty { snap.deviceName },
                                enabled,
                                clipboardSync,
                                sendLimitBps,
                                recvLimitBps,
                            )
                        },
                    )
                }

                HorizontalDivider(
                    modifier = Modifier.padding(horizontal = 16.dp),
                    thickness = 1.dp,
                    color = palette.borderSubtle,
                )

                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 12.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = "Sync clipboard",
                        style = MaterialTheme.typography.bodyLarge,
                        color = palette.textPrimary,
                        modifier = Modifier.weight(1f),
                    )
                    Spacer(Modifier.width(12.dp))
                    PigeonSwitch(
                        checked = clipboardSync,
                        onCheckedChange = { enabled ->
                            clipboardSync = enabled
                            onSaveSettings(
                                nameDraft.trim().ifEmpty { snap.deviceName },
                                autoAccept,
                                enabled,
                                sendLimitBps,
                                recvLimitBps,
                            )
                        },
                    )
                }

                HorizontalDivider(
                    modifier = Modifier.padding(horizontal = 16.dp),
                    thickness = 1.dp,
                    color = palette.borderSubtle,
                )

                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 12.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            text = "Partial downloads",
                            style = MaterialTheme.typography.bodyLarge,
                            color = palette.textPrimary,
                        )
                        Spacer(Modifier.height(2.dp))
                        Text(
                            text = if (partialCacheInfo.fileCount == 0) {
                                "None"
                            } else {
                                "${formatBytes(partialCacheInfo.totalBytes)} (${formatCount(partialCacheInfo.fileCount, "file")})"
                            },
                            style = MaterialTheme.typography.bodySmall,
                            color = palette.textSecondary,
                        )
                    }
                    TextButton(
                        enabled = partialCacheInfo.fileCount > 0 || partialCacheInfo.totalBytes > 0L,
                        onClick = onClearPartialCache,
                    ) {
                        Text(
                            text = "Clear",
                            color = if (partialCacheInfo.fileCount > 0 || partialCacheInfo.totalBytes > 0L) {
                                palette.accent
                            } else {
                                palette.textMuted
                            },
                        )
                    }
                }
            }
        }

        item(key = "bandwidth_header") {
            Spacer(Modifier.height(4.dp))
            SectionHeaderRow(title = "Bandwidth limits")
        }

        item(key = "bandwidth_card") {
            PigeonSurfaceCard(contentPadding = 16.dp) {
                Text(
                    text = "Send speed limit",
                    style = MaterialTheme.typography.labelMedium,
                    color = palette.textSecondary,
                )
                Spacer(Modifier.height(8.dp))
                SpeedLimitGrid(
                    currentBps = sendLimitBps,
                    presets = presets,
                    onSelectPreset = { bps ->
                        sendLimitBps = bps
                        onSaveSettings(
                            nameDraft.trim().ifEmpty { snap.deviceName },
                            autoAccept,
                            clipboardSync,
                            bps,
                            recvLimitBps,
                        )
                    },
                    onOpenCustom = {
                        customTargetIsSend = true
                        customInputText = if (sendLimitBps > 0L) {
                            String.format("%.1f", sendLimitBps / (1024.0 * 1024.0))
                        } else {
                            ""
                        }
                    },
                )

                Spacer(Modifier.height(14.dp))
                HorizontalDivider(thickness = 1.dp, color = palette.borderSubtle)
                Spacer(Modifier.height(14.dp))

                Text(
                    text = "Receive speed limit",
                    style = MaterialTheme.typography.labelMedium,
                    color = palette.textSecondary,
                )
                Spacer(Modifier.height(8.dp))
                SpeedLimitGrid(
                    currentBps = recvLimitBps,
                    presets = presets,
                    onSelectPreset = { bps ->
                        recvLimitBps = bps
                        onSaveSettings(
                            nameDraft.trim().ifEmpty { snap.deviceName },
                            autoAccept,
                            clipboardSync,
                            sendLimitBps,
                            bps,
                        )
                    },
                    onOpenCustom = {
                        customTargetIsSend = false
                        customInputText = if (recvLimitBps > 0L) {
                            String.format("%.1f", recvLimitBps / (1024.0 * 1024.0))
                        } else {
                            ""
                        }
                    },
                )
            }
        }

        item(key = "appearance_header") {
            Spacer(Modifier.height(4.dp))
            SectionHeaderRow(title = "Appearance")
        }

        item(key = "appearance_card") {
            PigeonSurfaceCard(contentPadding = 12.dp) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(8.dp))
                        .background(palette.bgCanvas)
                        .padding(4.dp),
                    horizontalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    PigeonThemeMode.entries.forEach { mode ->
                        val selected = themeMode == mode
                        Box(
                            modifier = Modifier
                                .weight(1f)
                                .clip(RoundedCornerShape(6.dp))
                                .background(if (selected) palette.bgElevated else palette.bgCanvas)
                                .clickable { onSelectThemeMode(mode) }
                                .padding(vertical = 8.dp),
                            contentAlignment = Alignment.Center,
                        ) {
                            Text(
                                text = mode.label,
                                style = MaterialTheme.typography.labelLarge,
                                color = if (selected) palette.textPrimary else palette.textMuted,
                            )
                        }
                    }
                }
            }
        }

        item(key = "trusted_header") {
            Spacer(Modifier.height(4.dp))
            SectionHeaderRow(
                title = "Paired devices",
                trailing = "${snap.trustedDevices.size}",
            )
        }

        if (snap.trustedDevices.isEmpty()) {
            item(key = "trusted_empty") {
                PigeonSurfaceCard(contentPadding = 0.dp) {
                    Text(
                        text = "No paired devices",
                        style = MaterialTheme.typography.bodySmall,
                        color = palette.textMuted,
                        modifier = Modifier.padding(16.dp),
                    )
                }
            }
        } else {
            items(snap.trustedDevices, key = { "trusted_${it.fingerprint}" }) { dev ->
                PigeonSurfaceCard(contentPadding = 0.dp) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 16.dp, vertical = 12.dp),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text(
                                text = dev.name,
                                style = MaterialTheme.typography.bodyLarge,
                                fontWeight = FontWeight.Medium,
                                color = palette.textPrimary,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                            Text(
                                text = dev.fingerprint.take(16),
                                style = MonoTextStyle,
                                color = palette.textMuted,
                            )
                        }
                        TextButton(onClick = { onRevokeTrusted(dev.fingerprint) }) {
                            Text("Revoke", color = palette.statusError)
                        }
                    }
                }
            }
        }
    }

    val isSendDialog = customTargetIsSend
    if (isSendDialog != null) {
        AlertDialog(
            onDismissRequest = { customTargetIsSend = null },
            title = {
                Text(if (isSendDialog) "Custom send limit (MiB/s)" else "Custom receive limit (MiB/s)")
            },
            text = {
                PigeonOutlinedField(
                    value = customInputText,
                    onValueChange = { customInputText = it },
                    label = "MiB/s (0 = unlimited)",
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                    modifier = Modifier.fillMaxWidth(),
                )
            },
            confirmButton = {
                TextButton(
                    onClick = {
                        val mbps = customInputText.trim().toDoubleOrNull() ?: 0.0
                        val bps = if (mbps > 0.0) (mbps * 1024.0 * 1024.0).toLong() else 0L
                        if (isSendDialog) {
                            sendLimitBps = bps
                            onSaveSettings(
                                nameDraft.trim().ifEmpty { snap.deviceName },
                                autoAccept,
                                clipboardSync,
                                bps,
                                recvLimitBps,
                            )
                        } else {
                            recvLimitBps = bps
                            onSaveSettings(
                                nameDraft.trim().ifEmpty { snap.deviceName },
                                autoAccept,
                                clipboardSync,
                                sendLimitBps,
                                bps,
                            )
                        }
                        customTargetIsSend = null
                    },
                ) {
                    Text("Apply")
                }
            },
            dismissButton = {
                TextButton(onClick = { customTargetIsSend = null }) {
                    Text("Cancel")
                }
            },
        )
    }
}

@Composable
private fun SpeedLimitGrid(
    currentBps: Long,
    presets: List<Pair<Long, String>>,
    onSelectPreset: (Long) -> Unit,
    onOpenCustom: () -> Unit,
) {
    val palette = PigeonPalette.current
    val isCustom = currentBps > 0L && presets.none { it.first == currentBps }
    val customLabel = if (isCustom) {
        "${String.format(Locale.US, "%.1f", currentBps / (1024.0 * 1024.0))} MiB/s"
    } else {
        "Custom"
    }
    val allItems = presets.map { (bps, label) ->
        Triple(label, currentBps == bps) { onSelectPreset(bps) }
    } + Triple(customLabel, isCustom, onOpenCustom)

    Column(
        modifier = Modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        allItems.chunked(3).forEach { rowItems ->
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                rowItems.forEach { (label, selected, onClick) ->
                    Box(
                        modifier = Modifier
                            .weight(1f)
                            .clip(RoundedCornerShape(8.dp))
                            .background(
                                if (selected) palette.accent.copy(alpha = 0.16f) else palette.bgCanvas,
                            )
                            .border(
                                BorderStroke(
                                    1.dp,
                                    if (selected) palette.accent else palette.borderSubtle,
                                ),
                                RoundedCornerShape(8.dp),
                            )
                            .clickable(onClick = onClick)
                            .padding(vertical = 9.dp, horizontal = 4.dp),
                        contentAlignment = Alignment.Center,
                    ) {
                        Text(
                            text = label,
                            style = MaterialTheme.typography.labelMedium,
                            color = if (selected) palette.accent else palette.textPrimary,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
        }
    }
}
