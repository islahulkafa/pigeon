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
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import app.pigeon.HistoryItem
import app.pigeon.PersistedAndroidSend
import app.pigeon.TransferItem
import app.pigeon.formatBytes
import app.pigeon.formatCount
import app.pigeon.formatEta
import app.pigeon.isHttpUrl
import app.pigeon.ui.components.LinearProgressTrack
import app.pigeon.ui.components.PigeonSurfaceCard
import app.pigeon.ui.components.SectionHeaderRow
import app.pigeon.ui.icons.PigeonIcons
import app.pigeon.ui.theme.MonoTextStyle
import app.pigeon.ui.theme.PigeonPalette

@Composable
fun ActivityScreen(
    transfers: List<TransferItem>,
    restoredSends: List<PersistedAndroidSend> = emptyList(),
    history: List<HistoryItem>,
    onCancelTransfer: (Long) -> Unit,
    onPauseTransfer: (Long) -> Unit = {},
    onResumeTransfer: (Long) -> Unit = {},
    onRetryTransfer: (Long) -> Unit = {},
    onResumeRestored: (PersistedAndroidSend) -> Unit = {},
    onDismissRestored: (Long) -> Unit = {},
    onClearHistory: () -> Unit,
    onOpenUri: (String) -> Unit,
    onCopyText: (String) -> Unit,
    onOpenUrl: (String) -> Unit,
    modifier: Modifier = Modifier,
) {
    val palette = PigeonPalette.current

    if (transfers.isEmpty() && restoredSends.isEmpty() && history.isEmpty()) {
        Box(
            modifier = modifier
                .fillMaxSize()
                .padding(24.dp),
            contentAlignment = Alignment.Center,
        ) {
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Box(
                    modifier = Modifier
                        .size(48.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .background(palette.bgElevated),
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(
                        imageVector = PigeonIcons.ActivityArrows,
                        contentDescription = null,
                        tint = palette.textSecondary,
                        modifier = Modifier.size(22.dp),
                    )
                }
                Spacer(Modifier.height(14.dp))
                Text(
                    text = "No transfers",
                    style = MaterialTheme.typography.titleMedium,
                    color = palette.textPrimary,
                )
            }
        }
        return
    }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = PaddingValues(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        if (restoredSends.isNotEmpty()) {
            item(key = "restored_header") {
                SectionHeaderRow(title = "Interrupted sends", trailing = "${restoredSends.size}")
            }
            items(restoredSends, key = { "restored_${it.id}" }) { item ->
                PigeonSurfaceCard(contentPadding = 14.dp) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text(
                                text = "Send to ${item.peerName}",
                                style = MaterialTheme.typography.titleSmall,
                                color = palette.textPrimary,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                            Spacer(Modifier.height(2.dp))
                            Text(
                                text = "${item.fileCount} files, ${formatBytes(item.totalBytes)}",
                                style = MaterialTheme.typography.bodySmall,
                                color = palette.textSecondary,
                            )
                        }
                        TextButton(onClick = { onResumeRestored(item) }) {
                            Text("Resume", color = palette.accent)
                        }
                        TextButton(onClick = { onDismissRestored(item.id) }) {
                            Text("Dismiss", color = palette.textSecondary)
                        }
                    }
                }
            }
        }

        if (transfers.isNotEmpty()) {
            item(key = "active_header") {
                SectionHeaderRow(title = "Active", trailing = "${transfers.size}")
            }
            items(transfers, key = { "tx_${it.id}" }) { tx ->
                ActiveTransferCard(
                    tx = tx,
                    onCancel = { onCancelTransfer(tx.id) },
                    onPause = { onPauseTransfer(tx.id) },
                    onResume = { onResumeTransfer(tx.id) },
                    onRetry = { onRetryTransfer(tx.id) },
                )
            }
        }

        if (history.isNotEmpty()) {
            item(key = "history_header") {
                if (transfers.isNotEmpty()) Spacer(Modifier.height(4.dp))
                SectionHeaderRow(
                    title = "Recent",
                    trailingAction = {
                        TextButton(onClick = onClearHistory) {
                            Text("Clear", color = palette.textSecondary)
                        }
                    },
                )
            }
            items(history, key = { "hist_${it.id}" }) { h ->
                PigeonSurfaceCard(contentPadding = 0.dp) {
                    HistoryRow(
                        item = h,
                        onOpenUri = onOpenUri,
                        onCopyText = onCopyText,
                        onOpenUrl = onOpenUrl,
                    )
                }
            }
        }
    }
}

@Composable
private fun ActiveTransferCard(
    tx: TransferItem,
    onCancel: () -> Unit,
    onPause: () -> Unit,
    onResume: () -> Unit,
    onRetry: () -> Unit,
) {
    val palette = PigeonPalette.current
    val progress = if (tx.totalBytes > 0L) {
        (tx.bytesTransferred.toFloat() / tx.totalBytes.toFloat()).coerceIn(0f, 1f)
    } else if (tx.status == 2) {
        1f
    } else {
        0f
    }
    val directionLabel = if (tx.direction == 0) "Sending to" else "Receiving from"

    PigeonSurfaceCard(contentPadding = 16.dp) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(
                modifier = Modifier
                    .size(32.dp)
                    .clip(RoundedCornerShape(8.dp))
                    .background(palette.bgElevated),
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    imageVector = if (tx.direction == 0) PigeonIcons.ArrowUpRight else PigeonIcons.ArrowDownLeft,
                    contentDescription = null,
                    tint = palette.accent,
                    modifier = Modifier.size(16.dp),
                )
            }
            Spacer(Modifier.width(12.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = "$directionLabel ${tx.peerName}",
                    style = MaterialTheme.typography.titleSmall,
                    fontWeight = FontWeight.SemiBold,
                    color = palette.textPrimary,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                if (tx.currentFile.isNotEmpty()) {
                    Text(
                        text = tx.currentFile,
                        style = MaterialTheme.typography.bodySmall,
                        color = palette.textSecondary,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
            Spacer(Modifier.width(8.dp))
            Text(
                text = if (tx.status == 1 && tx.retryAttempt > 0) {
                    "Reconnecting (${tx.retryAttempt}/3)"
                } else {
                    transferStatusText(tx.status)
                },
                style = MaterialTheme.typography.labelMedium,
                color = statusColor(tx.status),
            )
        }

        Spacer(Modifier.height(12.dp))
        LinearProgressTrack(progress = progress)
        Spacer(Modifier.height(8.dp))

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            val etaText = if (tx.status == 1 && tx.retryAttempt == 0) formatEta(tx.etaSeconds) else ""
            val speedSuffix = if (tx.status == 1 && tx.retryAttempt == 0 && tx.speedBps > 0) {
                if (etaText.isNotEmpty()) ", ${formatBytes(tx.speedBps)}/s, $etaText"
                else ", ${formatBytes(tx.speedBps)}/s"
            } else {
                ""
            }
            Text(
                text = "${formatBytes(tx.bytesTransferred)} / ${formatBytes(tx.totalBytes)}$speedSuffix",
                style = MonoTextStyle,
                color = palette.textSecondary,
                modifier = Modifier.weight(1f),
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
            )
            if (tx.status == 0 || tx.status == 1) {
                if (tx.canPause) {
                    Spacer(Modifier.width(8.dp))
                    TextButton(
                        onClick = onPause,
                        contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                    ) {
                        Text(
                            text = "Pause",
                            color = palette.statusWarning,
                            maxLines = 1,
                            softWrap = false,
                        )
                    }
                }
                Spacer(Modifier.width(4.dp))
                TextButton(
                    onClick = onCancel,
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                ) {
                    Text(
                        text = "Cancel",
                        color = palette.statusError,
                        maxLines = 1,
                        softWrap = false,
                    )
                }
            } else if (tx.status == 6) {
                if (tx.canResume) {
                    Spacer(Modifier.width(8.dp))
                    TextButton(
                        onClick = onResume,
                        contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                    ) {
                        Text(
                            text = "Resume",
                            color = palette.accent,
                            maxLines = 1,
                            softWrap = false,
                        )
                    }
                }
                Spacer(Modifier.width(4.dp))
                TextButton(
                    onClick = onCancel,
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                ) {
                    Text(
                        text = "Cancel",
                        color = palette.statusError,
                        maxLines = 1,
                        softWrap = false,
                    )
                }
            } else if (tx.status == 5 && tx.canRetry) {
                Spacer(Modifier.width(8.dp))
                TextButton(
                    onClick = onRetry,
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                ) {
                    Text(
                        text = "Retry",
                        color = palette.accent,
                        maxLines = 1,
                        softWrap = false,
                    )
                }
            }
        }

        if (tx.error.isNotEmpty()) {
            Spacer(Modifier.height(4.dp))
            Text(
                text = tx.error,
                style = MaterialTheme.typography.bodySmall,
                color = palette.statusError,
            )
        }
    }
}

@Composable
private fun HistoryRow(
    item: HistoryItem,
    onOpenUri: (String) -> Unit,
    onCopyText: (String) -> Unit,
    onOpenUrl: (String) -> Unit,
) {
    val palette = PigeonPalette.current
    val directionLabel = if (item.direction == 0) "Sent to" else "Received from"
    val canOpenFile = !item.isText && item.status == 2 && item.primaryPath.startsWith("content://")
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .then(
                if (canOpenFile) {
                    Modifier.clickable { onOpenUri(item.primaryPath) }
                } else if (item.isText && item.status == 2 && item.textContent.isNotEmpty()) {
                    Modifier.clickable { onCopyText(item.textContent) }
                } else {
                    Modifier
                }
            )
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Icon(
            imageVector = if (item.direction == 0) PigeonIcons.ArrowUpRight else PigeonIcons.ArrowDownLeft,
            contentDescription = null,
            tint = palette.textSecondary,
            modifier = Modifier.size(18.dp),
        )
        Spacer(Modifier.width(12.dp))
        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = "$directionLabel ${item.peerName}",
                style = MaterialTheme.typography.bodyMedium,
                fontWeight = FontWeight.Medium,
                color = palette.textPrimary,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Spacer(Modifier.height(2.dp))
            if (item.isText && item.textContent.isNotEmpty()) {
                Text(
                    text = item.textContent,
                    style = MaterialTheme.typography.bodySmall,
                    color = palette.textSecondary,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
            } else {
                Text(
                    text = "${formatCount(item.fileCount, "file")}, ${formatBytes(item.totalBytes)}",
                    style = MonoTextStyle,
                    color = palette.textSecondary,
                )
            }
        }
        Spacer(Modifier.width(8.dp))
        if (item.isText && item.status == 2 && item.textContent.isNotEmpty()) {
            if (isHttpUrl(item.textContent)) {
                TextButton(onClick = { onOpenUrl(item.textContent) }) {
                    Text("Open", color = palette.accent)
                }
            }
            TextButton(onClick = { onCopyText(item.textContent) }) {
                Text("Copy", color = palette.accent)
            }
        } else {
            Text(
                text = if (canOpenFile) "Open" else transferStatusText(item.status),
                style = MaterialTheme.typography.labelMedium,
                color = if (canOpenFile) palette.accent else statusColor(item.status),
            )
        }
    }
}

@Composable
private fun statusColor(status: Int) = when (status) {
    1 -> PigeonPalette.current.accent
    2 -> PigeonPalette.current.statusActive
    3, 6 -> PigeonPalette.current.statusWarning
    4 -> PigeonPalette.current.textMuted
    else -> if (status == 0) PigeonPalette.current.textSecondary else PigeonPalette.current.statusError
}

fun transferStatusText(status: Int): String = when (status) {
    0 -> "Waiting"
    1 -> "Transferring"
    2 -> "Completed"
    3 -> "Declined"
    4 -> "Cancelled"
    6 -> "Paused"
    else -> "Failed"
}
