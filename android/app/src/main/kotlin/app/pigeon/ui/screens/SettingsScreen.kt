package app.pigeon.ui.screens

import androidx.compose.foundation.background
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
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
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
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import app.pigeon.PigeonUiSnapshot
import app.pigeon.formatFingerprintGroups
import app.pigeon.ui.components.PigeonPrimaryButton
import app.pigeon.ui.components.PigeonSurfaceCard
import app.pigeon.ui.components.SectionHeaderRow
import app.pigeon.ui.icons.PigeonIcons
import app.pigeon.ui.theme.MonoTextStyle
import app.pigeon.ui.theme.PigeonPalette
import app.pigeon.ui.theme.PigeonThemeMode

@Composable
fun SettingsScreen(
    snap: PigeonUiSnapshot,
    bgDiscoverable: Boolean,
    themeMode: PigeonThemeMode,
    onToggleBg: (Boolean) -> Unit,
    onSaveSettings: (String, Boolean) -> Unit,
    onSelectThemeMode: (PigeonThemeMode) -> Unit,
    onCopyFingerprint: (String) -> Unit,
    onRevokeTrusted: (String) -> Unit,
    modifier: Modifier = Modifier,
) {
    val palette = PigeonPalette.current
    var nameDraft by remember(snap.deviceName) { mutableStateOf(snap.deviceName) }
    var autoAccept by remember(snap.autoAcceptTrusted) { mutableStateOf(snap.autoAcceptTrusted) }
    val nameDirty = nameDraft.trim().isNotEmpty() && nameDraft.trim() != snap.deviceName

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
                Text(
                    text = "Device name",
                    style = MaterialTheme.typography.labelMedium,
                    color = palette.textSecondary,
                )
                Spacer(Modifier.height(8.dp))
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    OutlinedTextField(
                        value = nameDraft,
                        onValueChange = { nameDraft = it },
                        singleLine = true,
                        shape = RoundedCornerShape(8.dp),
                        colors = OutlinedTextFieldDefaults.colors(
                            focusedBorderColor = palette.accent,
                            unfocusedBorderColor = palette.borderStrong,
                            focusedTextColor = palette.textPrimary,
                            unfocusedTextColor = palette.textPrimary,
                            cursorColor = palette.accent,
                        ),
                        modifier = Modifier.weight(1f),
                    )
                    Spacer(Modifier.width(10.dp))
                    PigeonPrimaryButton(
                        text = "Save",
                        enabled = nameDirty,
                        onClick = { onSaveSettings(nameDraft.trim(), autoAccept) },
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
                        text = "SHA-256 fingerprint",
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
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            text = "Stay discoverable in background",
                            style = MaterialTheme.typography.bodyLarge,
                            color = palette.textPrimary,
                        )
                        Spacer(Modifier.height(2.dp))
                        Text(
                            text = "Runs a foreground service so devices can find this phone when minimized.",
                            style = MaterialTheme.typography.bodySmall,
                            color = palette.textSecondary,
                        )
                    }
                    Spacer(Modifier.width(12.dp))
                    Switch(
                        checked = bgDiscoverable,
                        onCheckedChange = onToggleBg,
                        colors = SwitchDefaults.colors(
                            checkedThumbColor = palette.textOnAccent,
                            checkedTrackColor = palette.accent,
                            uncheckedThumbColor = palette.textSecondary,
                            uncheckedTrackColor = palette.bgElevated,
                            uncheckedBorderColor = palette.borderStrong,
                        ),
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
                            text = "Auto-accept from paired devices",
                            style = MaterialTheme.typography.bodyLarge,
                            color = palette.textPrimary,
                        )
                        Spacer(Modifier.height(2.dp))
                        Text(
                            text = "Save incoming files from trusted devices without prompting.",
                            style = MaterialTheme.typography.bodySmall,
                            color = palette.textSecondary,
                        )
                    }
                    Spacer(Modifier.width(12.dp))
                    Switch(
                        checked = autoAccept,
                        onCheckedChange = { enabled ->
                            autoAccept = enabled
                            onSaveSettings(nameDraft.trim().ifEmpty { snap.deviceName }, enabled)
                        },
                        colors = SwitchDefaults.colors(
                            checkedThumbColor = palette.textOnAccent,
                            checkedTrackColor = palette.accent,
                            uncheckedThumbColor = palette.textSecondary,
                            uncheckedTrackColor = palette.bgElevated,
                            uncheckedBorderColor = palette.borderStrong,
                        ),
                    )
                }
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

        item(key = "trusted_card") {
            PigeonSurfaceCard(contentPadding = 0.dp) {
                if (snap.trustedDevices.isEmpty()) {
                    Text(
                        text = "No paired devices yet.",
                        style = MaterialTheme.typography.bodySmall,
                        color = palette.textMuted,
                        modifier = Modifier.padding(16.dp),
                    )
                } else {
                    snap.trustedDevices.forEachIndexed { index, dev ->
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
                        if (index < snap.trustedDevices.lastIndex) {
                            HorizontalDivider(
                                modifier = Modifier.padding(horizontal = 16.dp),
                                thickness = 1.dp,
                                color = palette.borderSubtle,
                            )
                        }
                    }
                }
            }
        }
    }
}
