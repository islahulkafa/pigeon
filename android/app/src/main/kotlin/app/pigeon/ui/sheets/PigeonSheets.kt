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
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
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
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.pigeon.PeerItem
import app.pigeon.PendingRequestItem
import app.pigeon.formatBytes
import app.pigeon.ui.components.PigeonPrimaryButton
import app.pigeon.ui.components.PigeonSecondaryButton
import app.pigeon.ui.icons.PigeonIcons
import app.pigeon.ui.theme.MonoTextStyle
import app.pigeon.ui.theme.PigeonPalette

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun IncomingTransferSheet(
    request: PendingRequestItem,
    onAccept: () -> Unit,
    onDecline: () -> Unit,
) {
    val palette = PigeonPalette.current
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    ModalBottomSheet(
        onDismissRequest = onDecline,
        sheetState = sheetState,
        containerColor = palette.bgSurface,
        contentColor = palette.textPrimary,
    ) {
        IncomingTransferSheetContent(
            request = request,
            onAccept = onAccept,
            onDecline = onDecline,
        )
    }
}

@Composable
fun IncomingTransferSheetContent(
    request: PendingRequestItem,
    onAccept: () -> Unit,
    onDecline: () -> Unit,
) {
    val palette = PigeonPalette.current
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .navigationBarsPadding()
            .padding(horizontal = 20.dp)
            .padding(bottom = 20.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(
                modifier = Modifier
                    .size(40.dp)
                    .clip(RoundedCornerShape(8.dp))
                    .background(palette.accentMuted),
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    imageVector = PigeonIcons.ArrowDownLeft,
                    contentDescription = null,
                    tint = palette.accent,
                    modifier = Modifier.size(20.dp),
                )
            }
            Spacer(Modifier.width(12.dp))
            Column {
                Text(
                    text = "Incoming from ${request.peerName}",
                    style = MaterialTheme.typography.titleMedium,
                    color = palette.textPrimary,
                )
                Text(
                    text = "${request.fileCount} file(s), ${formatBytes(request.totalBytes)}",
                    style = MonoTextStyle,
                    color = palette.textSecondary,
                )
            }
        }

        Spacer(Modifier.height(16.dp))

        LazyColumn(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(max = 220.dp)
                .clip(RoundedCornerShape(8.dp))
                .background(palette.bgCanvas)
                .border(1.dp, palette.borderSubtle, RoundedCornerShape(8.dp))
                .padding(horizontal = 12.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            items(request.files) { file ->
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = file.path,
                        style = MaterialTheme.typography.bodySmall,
                        color = palette.textPrimary,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f),
                    )
                    Spacer(Modifier.width(12.dp))
                    Text(
                        text = formatBytes(file.size),
                        style = MonoTextStyle,
                        color = palette.textSecondary,
                    )
                }
            }
        }

        Spacer(Modifier.height(20.dp))

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            PigeonSecondaryButton(
                text = "Decline",
                onClick = onDecline,
                modifier = Modifier.weight(1f),
            )
            PigeonPrimaryButton(
                text = "Accept",
                onClick = onAccept,
                modifier = Modifier.weight(1f),
            )
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun PairingVerificationSheet(
    request: PendingRequestItem,
    onConfirm: () -> Unit,
    onCancel: () -> Unit,
) {
    val palette = PigeonPalette.current
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    ModalBottomSheet(
        onDismissRequest = onCancel,
        sheetState = sheetState,
        containerColor = palette.bgSurface,
        contentColor = palette.textPrimary,
    ) {
        PairingVerificationSheetContent(
            request = request,
            onConfirm = onConfirm,
            onCancel = onCancel,
        )
    }
}

@Composable
fun PairingVerificationSheetContent(
    request: PendingRequestItem,
    onConfirm: () -> Unit,
    onCancel: () -> Unit,
) {
    val palette = PigeonPalette.current
    val code = request.pairingCode.padEnd(6, ' ').take(6)
    val leftGroup = code.substring(0, 3)
    val rightGroup = code.substring(3, 6)

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .navigationBarsPadding()
            .padding(horizontal = 20.dp)
            .padding(bottom = 20.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(
                modifier = Modifier
                    .size(40.dp)
                    .clip(RoundedCornerShape(8.dp))
                    .background(palette.accentMuted),
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    imageVector = PigeonIcons.ShieldCheck,
                    contentDescription = null,
                    tint = palette.accent,
                    modifier = Modifier.size(20.dp),
                )
            }
            Spacer(Modifier.width(12.dp))
            Column {
                Text(
                    text = "Pair with ${request.peerName}",
                    style = MaterialTheme.typography.titleMedium,
                    color = palette.textPrimary,
                )
                Text(
                    text = "Confirm this 6-digit code matches the other device.",
                    style = MaterialTheme.typography.bodySmall,
                    color = palette.textSecondary,
                )
            }
        }

        Spacer(Modifier.height(20.dp))

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(12.dp, Alignment.CenterHorizontally),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            CodeDigitGroup(digits = leftGroup)
            CodeDigitGroup(digits = rightGroup)
        }

        Spacer(Modifier.height(24.dp))

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            PigeonSecondaryButton(
                text = "Cancel",
                onClick = onCancel,
                modifier = Modifier.weight(1f),
            )
            PigeonPrimaryButton(
                text = "Confirm match",
                onClick = onConfirm,
                modifier = Modifier.weight(1f),
            )
        }
    }
}

@Composable
private fun CodeDigitGroup(digits: String) {
    val palette = PigeonPalette.current
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        digits.forEach { ch ->
            Box(
                modifier = Modifier
                    .size(width = 44.dp, height = 54.dp)
                    .clip(RoundedCornerShape(8.dp))
                    .background(palette.bgCanvas)
                    .border(1.dp, palette.borderStrong, RoundedCornerShape(8.dp)),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    text = ch.toString(),
                    fontFamily = FontFamily.Monospace,
                    fontSize = 24.sp,
                    fontWeight = FontWeight.Medium,
                    color = palette.textPrimary,
                )
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AddByIpSheet(
    onAdd: (ip: String, port: Int, name: String) -> String,
    onDismiss: () -> Unit,
) {
    val palette = PigeonPalette.current
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    var ip by remember { mutableStateOf("") }
    var port by remember { mutableStateOf("47821") }
    var name by remember { mutableStateOf("") }
    var err by remember { mutableStateOf("") }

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
                text = "Add device by IP",
                style = MaterialTheme.typography.titleMedium,
                color = palette.textPrimary,
            )
            Spacer(Modifier.height(4.dp))
            Text(
                text = "Connect directly when multicast discovery is unavailable.",
                style = MaterialTheme.typography.bodySmall,
                color = palette.textSecondary,
            )
            Spacer(Modifier.height(16.dp))

            val fieldColors = OutlinedTextFieldDefaults.colors(
                focusedBorderColor = palette.accent,
                unfocusedBorderColor = palette.borderStrong,
                focusedTextColor = palette.textPrimary,
                unfocusedTextColor = palette.textPrimary,
                cursorColor = palette.accent,
            )
            OutlinedTextField(
                value = ip,
                onValueChange = {
                    ip = it
                    err = ""
                },
                label = { Text("IP address") },
                singleLine = true,
                shape = RoundedCornerShape(8.dp),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri),
                colors = fieldColors,
                modifier = Modifier.fillMaxWidth(),
            )
            Spacer(Modifier.height(10.dp))
            OutlinedTextField(
                value = port,
                onValueChange = {
                    port = it
                    err = ""
                },
                label = { Text("TCP port") },
                singleLine = true,
                shape = RoundedCornerShape(8.dp),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                colors = fieldColors,
                modifier = Modifier.fillMaxWidth(),
            )
            Spacer(Modifier.height(10.dp))
            OutlinedTextField(
                value = name,
                onValueChange = { name = it },
                label = { Text("Name (optional)") },
                singleLine = true,
                shape = RoundedCornerShape(8.dp),
                colors = fieldColors,
                modifier = Modifier.fillMaxWidth(),
            )

            if (err.isNotEmpty()) {
                Spacer(Modifier.height(8.dp))
                Text(
                    text = err,
                    style = MaterialTheme.typography.bodySmall,
                    color = palette.statusError,
                )
            }

            Spacer(Modifier.height(20.dp))

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                PigeonSecondaryButton(
                    text = "Cancel",
                    onClick = onDismiss,
                    modifier = Modifier.weight(1f),
                )
                PigeonPrimaryButton(
                    text = "Add device",
                    onClick = {
                        val p = port.toIntOrNull() ?: 0
                        val res = onAdd(ip.trim(), p, name.trim())
                        if (res.isEmpty()) onDismiss() else err = res
                    },
                    modifier = Modifier.weight(1f),
                )
            }
        }
    }
}

fun isHttpUrl(text: String): Boolean {
    val trimmed = text.trim()
    if (trimmed.length < 8) return false
    val lower = trimmed.lowercase()
    if (!lower.startsWith("http://") && !lower.startsWith("https://")) return false
    return trimmed.none { it.isWhitespace() || it.code < 0x20 }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun IncomingTextSheet(
    request: PendingRequestItem,
    onCopy: () -> Unit,
    onCopyAndOpen: () -> Unit,
    onDecline: () -> Unit,
) {
    val palette = PigeonPalette.current
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    ModalBottomSheet(
        onDismissRequest = onDecline,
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
            Row(verticalAlignment = Alignment.CenterVertically) {
                Box(
                    modifier = Modifier
                        .size(40.dp)
                        .clip(RoundedCornerShape(8.dp))
                        .background(palette.accentMuted),
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(
                        imageVector = PigeonIcons.FileText,
                        contentDescription = null,
                        tint = palette.accent,
                        modifier = Modifier.size(20.dp),
                    )
                }
                Spacer(Modifier.width(12.dp))
                Column {
                    Text(
                        text = "Text from ${request.peerName}",
                        style = MaterialTheme.typography.titleMedium,
                        color = palette.textPrimary,
                    )
                    Text(
                        text = "${request.textContent.length} chars",
                        style = MonoTextStyle,
                        color = palette.textSecondary,
                    )
                }
            }

            Spacer(Modifier.height(16.dp))

            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 64.dp, max = 200.dp)
                    .clip(RoundedCornerShape(8.dp))
                    .background(palette.bgCanvas)
                    .border(1.dp, palette.borderSubtle, RoundedCornerShape(8.dp))
                    .padding(12.dp),
            ) {
                Text(
                    text = request.textContent,
                    style = MaterialTheme.typography.bodyMedium,
                    color = palette.textPrimary,
                    maxLines = 8,
                    overflow = TextOverflow.Ellipsis,
                )
            }

            Spacer(Modifier.height(20.dp))

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                PigeonSecondaryButton(
                    text = "Decline",
                    onClick = onDecline,
                    modifier = Modifier.weight(1f),
                )
                if (isHttpUrl(request.textContent)) {
                    PigeonSecondaryButton(
                        text = "Open link",
                        onClick = onCopyAndOpen,
                        modifier = Modifier.weight(1f),
                    )
                }
                PigeonPrimaryButton(
                    text = "Copy",
                    onClick = onCopy,
                    modifier = Modifier.weight(1f),
                )
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun SendToPeerSheet(
    peer: PeerItem,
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
                text = "Send to ${peer.name}",
                style = MaterialTheme.typography.titleMedium,
                color = palette.textPrimary,
            )
            Spacer(Modifier.height(4.dp))
            Text(
                text = "${peer.platform} - ${peer.ip}:${peer.port}",
                style = MonoTextStyle,
                color = palette.textSecondary,
            )
            Spacer(Modifier.height(16.dp))

            if (!composingText) {
                SendActionRow(
                    icon = PigeonIcons.FileText,
                    title = "Send files",
                    subtitle = "Choose one or more files",
                    onClick = {
                        onDismiss()
                        onPickFiles()
                    },
                )
                Spacer(Modifier.height(8.dp))
                SendActionRow(
                    icon = PigeonIcons.Folder,
                    title = "Send folder",
                    subtitle = "Preserve subfolders and structure",
                    onClick = {
                        onDismiss()
                        onPickFolder()
                    },
                )
                Spacer(Modifier.height(8.dp))
                SendActionRow(
                    icon = PigeonIcons.Send,
                    title = "Send text or clipboard",
                    subtitle = "Share a note, code snippet, or URL",
                    onClick = { composingText = true },
                )
            } else {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = "Message or link",
                        style = MaterialTheme.typography.labelMedium,
                        color = palette.textSecondary,
                    )
                    if (initialClipboard.isNotBlank()) {
                        TextButton(onClick = { textDraft = initialClipboard }) {
                            Text("Paste clipboard", color = palette.accent)
                        }
                    }
                }
                OutlinedTextField(
                    value = textDraft,
                    onValueChange = { textDraft = it },
                    placeholder = { Text("Enter text or URL") },
                    minLines = 3,
                    maxLines = 6,
                    shape = RoundedCornerShape(8.dp),
                    colors = OutlinedTextFieldDefaults.colors(
                        focusedBorderColor = palette.accent,
                        unfocusedBorderColor = palette.borderStrong,
                        focusedTextColor = palette.textPrimary,
                        unfocusedTextColor = palette.textPrimary,
                        cursorColor = palette.accent,
                    ),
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
    icon: androidx.compose.ui.graphics.vector.ImageVector,
    title: String,
    subtitle: String,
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
            .padding(horizontal = 14.dp, vertical = 12.dp),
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
        Column {
            Text(
                text = title,
                style = MaterialTheme.typography.titleSmall,
                color = palette.textPrimary,
            )
            Text(
                text = subtitle,
                style = MaterialTheme.typography.bodySmall,
                color = palette.textSecondary,
            )
        }
    }
}
