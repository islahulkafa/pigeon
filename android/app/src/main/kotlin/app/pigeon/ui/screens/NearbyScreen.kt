package app.pigeon.ui.screens

import androidx.compose.foundation.BorderStroke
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
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import app.pigeon.LocalNetworkEndpoint
import app.pigeon.PeerItem
import app.pigeon.PigeonUiSnapshot
import app.pigeon.ui.components.LiveStatusDot
import app.pigeon.ui.components.PigeonPrimaryButton
import app.pigeon.ui.components.PigeonSecondaryButton
import app.pigeon.ui.components.PigeonSurfaceCard
import app.pigeon.ui.components.RouteEmptyDiagram
import app.pigeon.ui.components.SectionHeaderRow
import app.pigeon.ui.icons.PigeonIcons
import app.pigeon.ui.theme.MonoTextStyle
import app.pigeon.ui.theme.PigeonPalette

@Composable
fun NearbyScreen(
    snap: PigeonUiSnapshot,
    localEndpoints: List<LocalNetworkEndpoint>,
    pendingShareCount: Int,
    hasPendingShareText: Boolean,
    onClearPendingShare: () -> Unit,
    onCopyEndpoint: (String) -> Unit,
    onAddByIp: () -> Unit,
    onRefresh: () -> Unit,
    onSend: (PeerItem) -> Unit,
    onPair: (PeerItem) -> Unit,
    modifier: Modifier = Modifier,
) {
    val palette = PigeonPalette.current
    val primaryEp = localEndpoints.firstOrNull()
    val addressText = if (primaryEp != null && snap.tcpPort > 0) {
        "${primaryEp.label}  ${primaryEp.ip}:${snap.tcpPort}"
    } else if (snap.tcpPort > 0) {
        "Port ${snap.tcpPort}"
    } else {
        "Starting listener"
    }
    val copyPayload = if (primaryEp != null && snap.tcpPort > 0) {
        "${primaryEp.ip}:${snap.tcpPort}"
    } else {
        ""
    }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = PaddingValues(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        item(key = "beacon") {
            PigeonSurfaceCard(contentPadding = 16.dp) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            LiveStatusDot(active = snap.discoverable && snap.running)
                            Spacer(Modifier.width(8.dp))
                            Text(
                                text = snap.deviceName,
                                style = MaterialTheme.typography.titleMedium,
                                color = palette.textPrimary,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                        Spacer(Modifier.height(4.dp))
                        Text(
                            text = if (snap.discoverable) "Discoverable on local network" else "Hidden from discovery",
                            style = MaterialTheme.typography.bodySmall,
                            color = palette.textSecondary,
                        )
                    }
                    if (copyPayload.isNotEmpty()) {
                        IconButton(
                            onClick = { onCopyEndpoint(copyPayload) },
                            modifier = Modifier.size(36.dp),
                        ) {
                            Icon(
                                imageVector = PigeonIcons.Copy,
                                contentDescription = "Copy local address",
                                tint = palette.textSecondary,
                                modifier = Modifier.size(18.dp),
                            )
                        }
                    }
                }

                Spacer(Modifier.height(10.dp))
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(8.dp))
                        .background(palette.bgCanvas)
                        .then(
                            if (copyPayload.isNotEmpty()) {
                                Modifier.clickable { onCopyEndpoint(copyPayload) }
                            } else {
                                Modifier
                            }
                        )
                        .padding(horizontal = 12.dp, vertical = 8.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = addressText,
                        style = MonoTextStyle,
                        color = palette.textPrimary,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    if (localEndpoints.size > 1) {
                        Text(
                            text = "+${localEndpoints.size - 1} more",
                            style = MaterialTheme.typography.labelSmall,
                            color = palette.textMuted,
                        )
                    }
                }
            }
        }

        if (pendingShareCount > 0 || hasPendingShareText) {
            item(key = "share_banner") {
                Surface(
                    modifier = Modifier.fillMaxWidth(),
                    shape = RoundedCornerShape(12.dp),
                    color = palette.accentMuted,
                    border = BorderStroke(1.dp, palette.accent),
                ) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 16.dp, vertical = 10.dp),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = if (hasPendingShareText) {
                                "Text ready to send — choose a device"
                            } else {
                                "$pendingShareCount item(s) ready — choose a device"
                            },
                            style = MaterialTheme.typography.bodyMedium,
                            color = palette.textPrimary,
                            modifier = Modifier.weight(1f),
                        )
                        TextButton(onClick = onClearPendingShare) {
                            Text("Cancel", color = palette.accent)
                        }
                    }
                }
            }
        }

        item(key = "peers_header") {
            Spacer(Modifier.height(4.dp))
            SectionHeaderRow(
                title = "Nearby devices",
                trailing = if (snap.peers.isNotEmpty()) "${snap.peers.size}" else null,
            )
        }

        if (snap.peers.isEmpty()) {
            item(key = "empty_peers") {
                PigeonSurfaceCard(contentPadding = 24.dp) {
                    Column(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalAlignment = Alignment.CenterHorizontally,
                    ) {
                        RouteEmptyDiagram()
                        Spacer(Modifier.height(16.dp))
                        Text(
                            text = "Listening for nearby devices",
                            style = MaterialTheme.typography.titleMedium,
                            color = palette.textPrimary,
                        )
                        Spacer(Modifier.height(6.dp))
                        Text(
                            text = "Keep both devices on the same Wi-Fi or USB tethering network, or add by address.",
                            style = MaterialTheme.typography.bodySmall,
                            color = palette.textSecondary,
                        )
                        Spacer(Modifier.height(16.dp))
                        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                            PigeonSecondaryButton(text = "Add by IP", onClick = onAddByIp)
                            PigeonPrimaryButton(text = "Refresh", onClick = onRefresh)
                        }
                    }
                }
            }
        } else {
            items(snap.peers, key = { "${it.fingerprint}_${it.ip}:${it.port}" }) { peer ->
                PeerCard(
                    peer = peer,
                    hasPendingShare = pendingShareCount > 0 || hasPendingShareText,
                    onSend = { onSend(peer) },
                    onPair = { onPair(peer) },
                )
            }
        }
    }
}

@Composable
private fun PeerCard(
    peer: PeerItem,
    hasPendingShare: Boolean,
    onSend: () -> Unit,
    onPair: () -> Unit,
) {
    val palette = PigeonPalette.current
    val isDesktop = peer.platform.equals("Windows", ignoreCase = true) ||
        peer.platform.equals("Desktop", ignoreCase = true) ||
        peer.platform.equals("macOS", ignoreCase = true) ||
        peer.platform.equals("Linux", ignoreCase = true)

    PigeonSurfaceCard(contentPadding = 16.dp) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(
                modifier = Modifier
                    .size(40.dp)
                    .clip(RoundedCornerShape(8.dp))
                    .background(palette.bgElevated),
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    imageVector = if (isDesktop) PigeonIcons.DesktopMonitor else PigeonIcons.Smartphone,
                    contentDescription = peer.platform,
                    tint = palette.textSecondary,
                    modifier = Modifier.size(20.dp),
                )
            }

            Spacer(Modifier.width(12.dp))

            Column(modifier = Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        text = peer.name,
                        style = MaterialTheme.typography.titleSmall,
                        fontWeight = FontWeight.SemiBold,
                        color = palette.textPrimary,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                    if (peer.trusted) {
                        Spacer(Modifier.width(6.dp))
                        Icon(
                            imageVector = PigeonIcons.ShieldCheck,
                            contentDescription = "Paired",
                            tint = palette.statusActive,
                            modifier = Modifier.size(14.dp),
                        )
                    }
                }
                Spacer(Modifier.height(2.dp))
                Text(
                    text = "${peer.platform} - ${peer.ip}:${peer.port}",
                    style = MonoTextStyle,
                    color = palette.textSecondary,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }

            Spacer(Modifier.width(12.dp))

            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                if (!peer.trusted && !hasPendingShare) {
                    PigeonSecondaryButton(text = "Pair", onClick = onPair)
                }
                PigeonPrimaryButton(
                    text = if (hasPendingShare) "Send here" else "Send",
                    onClick = onSend,
                )
            }
        }
    }
}
