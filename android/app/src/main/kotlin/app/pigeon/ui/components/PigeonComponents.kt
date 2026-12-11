package app.pigeon.ui.components

import android.graphics.Bitmap
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import app.pigeon.ui.icons.PigeonIcons
import app.pigeon.ui.theme.PigeonPalette
import com.google.zxing.BarcodeFormat
import com.google.zxing.EncodeHintType
import com.google.zxing.qrcode.QRCodeWriter
import com.google.zxing.qrcode.decoder.ErrorCorrectionLevel
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

@Composable
fun PigeonSurfaceCard(
    modifier: Modifier = Modifier,
    onClick: (() -> Unit)? = null,
    contentPadding: Dp = 16.dp,
    content: @Composable ColumnScope.() -> Unit,
) {
    val palette = PigeonPalette.current
    val shape = RoundedCornerShape(12.dp)
    Surface(
        modifier = modifier
            .fillMaxWidth()
            .then(
                if (onClick != null) {
                    Modifier.clip(shape).clickable(onClick = onClick)
                } else {
                    Modifier
                }
            ),
        shape = shape,
        color = palette.bgSurface,
        border = BorderStroke(1.dp, palette.borderSubtle),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
    ) {
        Column(
            modifier = Modifier.padding(contentPadding),
            content = content,
        )
    }
}

@Composable
fun SectionHeaderRow(
    title: String,
    modifier: Modifier = Modifier,
    trailing: String? = null,
    trailingAction: (@Composable () -> Unit)? = null,
) {
    val palette = PigeonPalette.current
    Row(
        modifier = modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = title,
            style = MaterialTheme.typography.titleSmall,
            color = palette.textSecondary,
        )
        if (trailingAction != null) {
            trailingAction()
        } else if (trailing != null) {
            Text(
                text = trailing,
                style = MaterialTheme.typography.labelMedium,
                color = palette.textMuted,
            )
        }
    }
}

@Composable
fun LiveStatusDot(
    active: Boolean,
    modifier: Modifier = Modifier,
) {
    val palette = PigeonPalette.current
    Box(
        modifier = modifier
            .size(7.dp)
            .clip(CircleShape)
            .background(if (active) palette.statusActive else palette.textMuted),
    )
}

@Composable
fun PigeonPrimaryButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
) {
    val palette = PigeonPalette.current
    Button(
        onClick = onClick,
        enabled = enabled,
        modifier = modifier.height(40.dp),
        shape = RoundedCornerShape(8.dp),
        contentPadding = PaddingValues(horizontal = 16.dp, vertical = 0.dp),
        colors = ButtonDefaults.buttonColors(
            containerColor = palette.accent,
            contentColor = palette.textOnAccent,
            disabledContainerColor = palette.bgElevated,
            disabledContentColor = palette.textMuted,
        ),
    ) {
        Text(text = text, style = MaterialTheme.typography.labelLarge)
    }
}

@Composable
fun PigeonSecondaryButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
) {
    val palette = PigeonPalette.current
    OutlinedButton(
        onClick = onClick,
        enabled = enabled,
        modifier = modifier.height(40.dp),
        shape = RoundedCornerShape(8.dp),
        contentPadding = PaddingValues(horizontal = 16.dp, vertical = 0.dp),
        border = BorderStroke(1.dp, palette.borderStrong),
        colors = ButtonDefaults.outlinedButtonColors(
            contentColor = palette.textPrimary,
            disabledContentColor = palette.textMuted,
        ),
    ) {
        Text(text = text, style = MaterialTheme.typography.labelLarge)
    }
}

@Composable
fun RouteEmptyDiagram(
    modifier: Modifier = Modifier,
) {
    val palette = PigeonPalette.current
    Canvas(
        modifier = modifier
            .width(180.dp)
            .height(56.dp),
    ) {
        val strokePx = 1.6.dp.toPx()
        val stroke = Stroke(width = strokePx)
        val phoneW = 24.dp.toPx()
        val phoneH = 40.dp.toPx()
        val phoneY = (size.height - phoneH) / 2f
        val leftX = 10.dp.toPx()

        drawRoundRect(
            color = palette.borderStrong,
            topLeft = Offset(leftX, phoneY),
            size = Size(phoneW, phoneH),
            cornerRadius = CornerRadius(4.dp.toPx(), 4.dp.toPx()),
            style = stroke,
        )
        drawLine(
            color = palette.textMuted,
            start = Offset(leftX + 8.dp.toPx(), phoneY + phoneH - 5.dp.toPx()),
            end = Offset(leftX + phoneW - 8.dp.toPx(), phoneY + phoneH - 5.dp.toPx()),
            strokeWidth = strokePx,
        )

        val monW = 36.dp.toPx()
        val monH = 26.dp.toPx()
        val rightX = size.width - monW - 10.dp.toPx()
        val monY = (size.height - monH - 6.dp.toPx()) / 2f
        drawRoundRect(
            color = palette.borderStrong,
            topLeft = Offset(rightX, monY),
            size = Size(monW, monH),
            cornerRadius = CornerRadius(4.dp.toPx(), 4.dp.toPx()),
            style = stroke,
        )
        drawLine(
            color = palette.borderStrong,
            start = Offset(rightX + monW / 2f, monY + monH),
            end = Offset(rightX + monW / 2f, monY + monH + 6.dp.toPx()),
            strokeWidth = strokePx,
        )
        drawLine(
            color = palette.borderStrong,
            start = Offset(rightX + 9.dp.toPx(), monY + monH + 6.dp.toPx()),
            end = Offset(rightX + monW - 9.dp.toPx(), monY + monH + 6.dp.toPx()),
            strokeWidth = strokePx,
        )

        val lineY = size.height / 2f
        val startX = leftX + phoneW + 10.dp.toPx()
        val endX = rightX - 10.dp.toPx()
        drawLine(
            color = palette.borderStrong,
            start = Offset(startX, lineY),
            end = Offset(endX, lineY),
            strokeWidth = 1.5.dp.toPx(),
            pathEffect = PathEffect.dashPathEffect(floatArrayOf(5.dp.toPx(), 4.dp.toPx()), 0f),
        )
        drawCircle(color = palette.statusActive, radius = 3.dp.toPx(), center = Offset(startX, lineY))
        drawCircle(color = palette.accent, radius = 3.dp.toPx(), center = Offset(endX, lineY))
    }
}

data class PigeonNavDestination(
    val index: Int,
    val label: String,
    val icon: ImageVector,
    val badgeCount: Int = 0,
)

@Composable
fun PigeonBottomNavBar(
    selectedTab: Int,
    activeTransferCount: Int,
    onSelectTab: (Int) -> Unit,
    modifier: Modifier = Modifier,
) {
    val palette = PigeonPalette.current
    val items = listOf(
        PigeonNavDestination(0, "Nearby", PigeonIcons.RadarDevices),
        PigeonNavDestination(1, "Activity", PigeonIcons.ActivityArrows, badgeCount = activeTransferCount),
        PigeonNavDestination(2, "Settings", PigeonIcons.Sliders),
    )

    Column(
        modifier = modifier
            .fillMaxWidth()
            .background(palette.bgSurface)
            .navigationBarsPadding(),
    ) {
        HorizontalDivider(thickness = 1.dp, color = palette.borderSubtle)
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .height(64.dp)
                .padding(horizontal = 12.dp),
            horizontalArrangement = Arrangement.SpaceEvenly,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            items.forEach { item ->
                val selected = selectedTab == item.index
                val pillColor = if (selected) palette.accentMuted else palette.bgSurface
                val contentColor = if (selected) palette.accent else palette.textSecondary

                Column(
                    modifier = Modifier
                        .weight(1f)
                        .clip(RoundedCornerShape(10.dp))
                        .clickable { onSelectTab(item.index) }
                        .padding(vertical = 6.dp),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.Center,
                ) {
                    Box(
                        modifier = Modifier
                            .clip(RoundedCornerShape(8.dp))
                            .background(pillColor)
                            .padding(horizontal = 16.dp, vertical = 4.dp),
                        contentAlignment = Alignment.Center,
                    ) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Icon(
                                imageVector = item.icon,
                                contentDescription = item.label,
                                tint = contentColor,
                                modifier = Modifier.size(20.dp),
                            )
                            if (item.badgeCount > 0) {
                                Spacer(Modifier.width(4.dp))
                                Text(
                                    text = item.badgeCount.toString(),
                                    style = MaterialTheme.typography.labelSmall,
                                    color = palette.accent,
                                    fontWeight = FontWeight.SemiBold,
                                )
                            }
                        }
                    }
                    Spacer(Modifier.height(2.dp))
                    Text(
                        text = item.label,
                        style = MaterialTheme.typography.labelSmall,
                        color = if (selected) palette.textPrimary else palette.textMuted,
                    )
                }
            }
        }
    }
}

@Composable
fun LinearProgressTrack(
    progress: Float,
    modifier: Modifier = Modifier,
) {
    val palette = PigeonPalette.current
    val clamped = progress.coerceIn(0f, 1f)
    Box(
        modifier = modifier
            .fillMaxWidth()
            .height(6.dp)
            .clip(RoundedCornerShape(3.dp))
            .background(palette.bgElevated),
    ) {
        Box(
            modifier = Modifier
                .fillMaxWidth(clamped)
                .height(6.dp)
                .clip(RoundedCornerShape(3.dp))
                .background(palette.accent),
        )
    }
}

@Composable
fun PigeonSwitch(
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
    modifier: Modifier = Modifier,
) {
    val palette = PigeonPalette.current
    Switch(
        checked = checked,
        onCheckedChange = onCheckedChange,
        modifier = modifier,
        colors = SwitchDefaults.colors(
            checkedThumbColor = palette.textOnAccent,
            checkedTrackColor = palette.accent,
            uncheckedThumbColor = palette.textSecondary,
            uncheckedTrackColor = palette.bgElevated,
            uncheckedBorderColor = palette.borderStrong,
        ),
    )
}

@Composable
fun PigeonOutlinedField(
    value: String,
    onValueChange: (String) -> Unit,
    label: String,
    modifier: Modifier = Modifier,
    singleLine: Boolean = true,
    minLines: Int = 1,
    maxLines: Int = if (singleLine) 1 else Int.MAX_VALUE,
    keyboardOptions: KeyboardOptions = KeyboardOptions.Default,
) {
    val palette = PigeonPalette.current
    OutlinedTextField(
        value = value,
        onValueChange = onValueChange,
        label = { Text(label) },
        singleLine = singleLine,
        minLines = minLines,
        maxLines = maxLines,
        shape = RoundedCornerShape(8.dp),
        keyboardOptions = keyboardOptions,
        colors = OutlinedTextFieldDefaults.colors(
            focusedBorderColor = palette.accent,
            unfocusedBorderColor = palette.borderStrong,
            focusedTextColor = palette.textPrimary,
            unfocusedTextColor = palette.textPrimary,
            focusedLabelColor = palette.accent,
            unfocusedLabelColor = palette.textSecondary,
            cursorColor = palette.accent,
        ),
        modifier = modifier,
    )
}

@Composable
fun SegmentedTabBar(
    labels: List<String>,
    selectedIndex: Int,
    onSelect: (Int) -> Unit,
    modifier: Modifier = Modifier,
) {
    val palette = PigeonPalette.current
    Row(
        modifier = modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(10.dp))
            .background(palette.bgElevated)
            .border(1.dp, palette.borderSubtle, RoundedCornerShape(10.dp))
            .padding(3.dp),
    ) {
        labels.forEachIndexed { index, label ->
            val selected = selectedIndex == index
            Box(
                modifier = Modifier
                    .weight(1f)
                    .clip(RoundedCornerShape(7.dp))
                    .background(if (selected) palette.bgSurface else Color.Transparent)
                    .clickable { onSelect(index) }
                    .padding(vertical = 8.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    text = label,
                    style = MaterialTheme.typography.labelLarge,
                    color = if (selected) palette.textPrimary else palette.textSecondary,
                )
            }
        }
    }
}

@Composable
fun QrCodeCard(
    payload: String,
    size: Dp = 204.dp,
    modifier: Modifier = Modifier,
) {
    val bitmap by produceState<ImageBitmap?>(initialValue = null, payload) {
        value = withContext(Dispatchers.Default) {
            encodeQrImageBitmap(payload)
        }
    }
    Surface(
        modifier = modifier.size(size),
        shape = RoundedCornerShape(12.dp),
        color = Color.White,
        border = BorderStroke(1.dp, PigeonPalette.current.borderSubtle),
    ) {
        Box(
            modifier = Modifier
                .fillMaxSize()
                .padding(12.dp),
            contentAlignment = Alignment.Center,
        ) {
            bitmap?.let { img ->
                Image(
                    bitmap = img,
                    contentDescription = "QR code",
                    contentScale = ContentScale.FillBounds,
                    filterQuality = FilterQuality.None,
                    modifier = Modifier.fillMaxSize(),
                )
            }
        }
    }
}

private fun encodeQrImageBitmap(text: String): ImageBitmap? {
    if (text.isEmpty()) return null
    return runCatching {
        val hints = mapOf(
            EncodeHintType.ERROR_CORRECTION to ErrorCorrectionLevel.M,
            EncodeHintType.MARGIN to 0,
        )
        val matrix = QRCodeWriter().encode(text, BarcodeFormat.QR_CODE, 0, 0, hints)
        val w = matrix.width
        val h = matrix.height
        val pixels = IntArray(w * h)
        for (y in 0 until h) {
            val rowOffset = y * w
            for (x in 0 until w) {
                pixels[rowOffset + x] = if (matrix.get(x, y)) android.graphics.Color.BLACK else android.graphics.Color.WHITE
            }
        }
        Bitmap.createBitmap(pixels, w, h, Bitmap.Config.ARGB_8888).asImageBitmap()
    }.getOrNull()
}
