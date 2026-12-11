package app.pigeon.ui.sheets

import androidx.compose.foundation.background
import androidx.compose.foundation.border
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
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import app.pigeon.PendingRequestItem
import app.pigeon.formatBytes
import app.pigeon.formatCount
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
                    text = "${formatCount(request.fileCount, "file")}, ${formatBytes(request.totalBytes)}",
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
            items(request.files, key = { it.path }) { file ->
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
