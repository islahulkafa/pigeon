package app.pigeon.ui.sheets

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import app.pigeon.PeerItem
import app.pigeon.formatCount
import app.pigeon.ui.components.PigeonOutlinedField
import app.pigeon.ui.components.PigeonPrimaryButton
import app.pigeon.ui.components.PigeonSecondaryButton
import app.pigeon.ui.icons.PigeonIcons
import app.pigeon.ui.theme.PigeonPalette

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun SendToPeerSheet(
    peers: List<PeerItem>,
    initialClipboard: String,
    onPickFiles: () -> Unit,
    onPickFolder: () -> Unit,
    onSendText: (String) -> Unit,
    onDismiss: () -> Unit,
) {
    val palette = PigeonPalette.current
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    var composingText by remember { mutableStateOf(false) }
    var textDraft by remember { mutableStateOf(initialClipboard) }
    val titleText = if (peers.size <= 1) {
        "Send to ${peers.firstOrNull()?.name ?: "device"}"
    } else {
        "Send to ${formatCount(peers.size, "device")}"
    }
    val subText = if (peers.size <= 1) {
        val p = peers.firstOrNull()
        if (p != null) "${p.platform} - ${p.ip}:${p.port}" else ""
    } else {
        peers.joinToString(", ") { it.name }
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
                .navigationBarsPadding()
                .padding(horizontal = 20.dp)
                .padding(bottom = 20.dp),
        ) {
            Text(
                text = titleText,
                style = MaterialTheme.typography.titleMedium,
                color = palette.textPrimary,
            )
            Spacer(Modifier.height(4.dp))
            Text(
                text = subText,
                style = MaterialTheme.typography.bodySmall,
                color = palette.textSecondary,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Spacer(Modifier.height(16.dp))

            if (!composingText) {
                SendActionRow(
                    icon = PigeonIcons.FileText,
                    title = "Files",
                    onClick = {
                        onDismiss()
                        onPickFiles()
                    },
                )
                Spacer(Modifier.height(8.dp))
                SendActionRow(
                    icon = PigeonIcons.Folder,
                    title = "Folder",
                    onClick = {
                        onDismiss()
                        onPickFolder()
                    },
                )
                Spacer(Modifier.height(8.dp))
                SendActionRow(
                    icon = PigeonIcons.Send,
                    title = "Text",
                    onClick = { composingText = true },
                )
            } else {
                if (initialClipboard.isNotBlank()) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.End,
                    ) {
                        TextButton(onClick = { textDraft = initialClipboard }) {
                            Text("Paste clipboard", color = palette.accent)
                        }
                    }
                }
                PigeonOutlinedField(
                    value = textDraft,
                    onValueChange = { textDraft = it },
                    label = "Message or link",
                    singleLine = false,
                    minLines = 3,
                    maxLines = 6,
                    modifier = Modifier.fillMaxWidth(),
                )
                Spacer(Modifier.height(16.dp))
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    PigeonSecondaryButton(
                        text = "Back",
                        onClick = { composingText = false },
                        modifier = Modifier.weight(1f),
                    )
                    PigeonPrimaryButton(
                        text = "Send",
                        enabled = textDraft.isNotBlank(),
                        onClick = {
                            onSendText(textDraft.trim())
                            onDismiss()
                        },
                        modifier = Modifier.weight(1f),
                    )
                }
            }
        }
    }
}

@Composable
private fun SendActionRow(
    icon: ImageVector,
    title: String,
    onClick: () -> Unit,
) {
    val palette = PigeonPalette.current
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(10.dp))
            .background(palette.bgCanvas)
            .border(1.dp, palette.borderSubtle, RoundedCornerShape(10.dp))
            .clickable(onClick = onClick)
            .padding(horizontal = 14.dp, vertical = 14.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(
            modifier = Modifier
                .size(36.dp)
                .clip(RoundedCornerShape(8.dp))
                .background(palette.bgElevated),
            contentAlignment = Alignment.Center,
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = palette.accent,
                modifier = Modifier.size(18.dp),
            )
        }
        Spacer(Modifier.width(12.dp))
        Text(
            text = title,
            style = MaterialTheme.typography.titleSmall,
            color = palette.textPrimary,
        )
    }
}
