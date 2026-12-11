package app.pigeon.ui.icons

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.path
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

private fun strokeIcon(
    name: String,
    block: ImageVector.Builder.() -> Unit,
): ImageVector = ImageVector.Builder(
    name = name,
    defaultWidth = 24.dp,
    defaultHeight = 24.dp,
    viewportWidth = 24f,
    viewportHeight = 24f,
).apply(block).build()

private fun ImageVector.Builder.strokePath(pathData: androidx.compose.ui.graphics.vector.PathBuilder.() -> Unit) {
    path(
        fill = null,
        stroke = SolidColor(Color.Black),
        strokeLineWidth = 1.6f,
        strokeLineCap = StrokeCap.Round,
        strokeLineJoin = StrokeJoin.Round,
        pathBuilder = pathData,
    )
}

object PigeonIcons {
    val RadarDevices: ImageVector by lazy {
        strokeIcon("RadarDevices") {
            strokePath {
                moveTo(2f, 5.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 3.5f, 4f)
                horizontalLineTo(14.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 16f, 5.5f)
                verticalLineTo(12.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 14.5f, 14f)
                horizontalLineTo(3.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 2f, 12.5f)
                close()
                moveTo(6f, 17.5f)
                horizontalLineTo(12f)
                moveTo(9f, 14f)
                verticalLineTo(17.5f)
                moveTo(15f, 10.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 16.5f, 9f)
                horizontalLineTo(20.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 22f, 10.5f)
                verticalLineTo(19.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 20.5f, 21f)
                horizontalLineTo(16.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 15f, 19.5f)
                close()
            }
        }
    }

    val ActivityArrows: ImageVector by lazy {
        strokeIcon("ActivityArrows") {
            strokePath {
                moveTo(4f, 8f)
                horizontalLineTo(20f)
                moveTo(16f, 4f)
                lineTo(20f, 8f)
                lineTo(16f, 12f)
                moveTo(20f, 16f)
                horizontalLineTo(4f)
                moveTo(8f, 12f)
                lineTo(4f, 16f)
                lineTo(8f, 20f)
            }
        }
    }

    val Sliders: ImageVector by lazy {
        strokeIcon("Sliders") {
            strokePath {
                moveTo(4f, 6f)
                horizontalLineTo(20f)
                moveTo(4f, 12f)
                horizontalLineTo(20f)
                moveTo(4f, 18f)
                horizontalLineTo(20f)
                moveTo(9f, 4f)
                verticalLineTo(8f)
                moveTo(15f, 10f)
                verticalLineTo(14f)
                moveTo(10f, 16f)
                verticalLineTo(20f)
            }
        }
    }

    val Send: ImageVector by lazy {
        strokeIcon("Send") {
            strokePath {
                moveTo(22f, 2f)
                lineTo(11f, 13f)
                moveTo(22f, 2f)
                lineTo(15f, 22f)
                lineTo(11f, 13f)
                lineTo(2f, 9f)
                close()
            }
        }
    }

    val Plus: ImageVector by lazy {
        strokeIcon("Plus") {
            strokePath {
                moveTo(12f, 5f)
                verticalLineTo(19f)
                moveTo(5f, 12f)
                horizontalLineTo(19f)
            }
        }
    }

    val Refresh: ImageVector by lazy {
        strokeIcon("Refresh") {
            strokePath {
                moveTo(20f, 11f)
                arcTo(8f, 8f, 0f, false, false, 5.5f, 6.5f)
                lineTo(3.5f, 8.5f)
                moveTo(3.5f, 4f)
                verticalLineTo(8.5f)
                horizontalLineTo(8f)
                moveTo(4f, 13f)
                arcTo(8f, 8f, 0f, false, false, 18.5f, 17.5f)
                lineTo(20.5f, 15.5f)
                moveTo(20.5f, 20f)
                verticalLineTo(15.5f)
                horizontalLineTo(16f)
            }
        }
    }

    val Copy: ImageVector by lazy {
        strokeIcon("Copy") {
            strokePath {
                moveTo(9f, 10.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 10.5f, 9f)
                horizontalLineTo(19.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 21f, 10.5f)
                verticalLineTo(19.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 19.5f, 21f)
                horizontalLineTo(10.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 9f, 19.5f)
                close()
                moveTo(5f, 15f)
                horizontalLineTo(4.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 3f, 13.5f)
                verticalLineTo(4.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 4.5f, 3f)
                horizontalLineTo(13.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 15f, 4.5f)
                verticalLineTo(5f)
            }
        }
    }

    val Close: ImageVector by lazy {
        strokeIcon("Close") {
            strokePath {
                moveTo(6f, 6f)
                lineTo(18f, 18f)
                moveTo(18f, 6f)
                lineTo(6f, 18f)
            }
        }
    }

    val Trash: ImageVector by lazy {
        strokeIcon("Trash") {
            strokePath {
                moveTo(4f, 6f)
                horizontalLineTo(20f)
                moveTo(9f, 6f)
                verticalLineTo(4f)
                horizontalLineTo(15f)
                verticalLineTo(6f)
                moveTo(6f, 6f)
                verticalLineTo(19.5f)
                arcTo(1.5f, 1.5f, 0f, false, false, 7.5f, 21f)
                horizontalLineTo(16.5f)
                arcTo(1.5f, 1.5f, 0f, false, false, 18f, 19.5f)
                verticalLineTo(6f)
                moveTo(10f, 10f)
                verticalLineTo(17f)
                moveTo(14f, 10f)
                verticalLineTo(17f)
            }
        }
    }

    val ShieldCheck: ImageVector by lazy {
        strokeIcon("ShieldCheck") {
            strokePath {
                moveTo(12f, 2.5f)
                lineTo(20f, 6f)
                verticalLineTo(12f)
                quadTo(20f, 18f, 12f, 21.5f)
                quadTo(4f, 18f, 4f, 12f)
                verticalLineTo(6f)
                close()
                moveTo(9f, 12f)
                lineTo(11.2f, 14.2f)
                lineTo(15.5f, 9.5f)
            }
        }
    }

    val DesktopMonitor: ImageVector by lazy {
        strokeIcon("DesktopMonitor") {
            strokePath {
                moveTo(3f, 5.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 4.5f, 4f)
                horizontalLineTo(19.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 21f, 5.5f)
                verticalLineTo(15.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 19.5f, 17f)
                horizontalLineTo(4.5f)
                arcTo(1.5f, 1.5f, 0f, false, true, 3f, 15.5f)
                close()
                moveTo(8f, 20.5f)
                horizontalLineTo(16f)
                moveTo(12f, 17f)
                verticalLineTo(20.5f)
            }
        }
    }

    val Smartphone: ImageVector by lazy {
        strokeIcon("Smartphone") {
            strokePath {
                moveTo(6.5f, 4f)
                arcTo(1.5f, 1.5f, 0f, false, true, 8f, 2.5f)
                horizontalLineTo(16f)
                arcTo(1.5f, 1.5f, 0f, false, true, 17.5f, 4f)
                verticalLineTo(20f)
                arcTo(1.5f, 1.5f, 0f, false, true, 16f, 21.5f)
                horizontalLineTo(8f)
                arcTo(1.5f, 1.5f, 0f, false, true, 6.5f, 20f)
                close()
                moveTo(10.5f, 18.5f)
                horizontalLineTo(13.5f)
            }
        }
    }

    val ArrowUpRight: ImageVector by lazy {
        strokeIcon("ArrowUpRight") {
            strokePath {
                moveTo(7f, 17f)
                lineTo(17f, 7f)
                moveTo(9f, 7f)
                horizontalLineTo(17f)
                verticalLineTo(15f)
            }
        }
    }

    val ArrowDownLeft: ImageVector by lazy {
        strokeIcon("ArrowDownLeft") {
            strokePath {
                moveTo(17f, 7f)
                lineTo(7f, 17f)
                moveTo(15f, 17f)
                horizontalLineTo(7f)
                verticalLineTo(9f)
            }
        }
    }

    val Folder: ImageVector by lazy {
        strokeIcon("Folder") {
            strokePath {
                moveTo(3f, 6f)
                verticalLineTo(19f)
                quadTo(3f, 20.5f, 4.5f, 20.5f)
                horizontalLineTo(19.5f)
                quadTo(21f, 20.5f, 21f, 19f)
                verticalLineTo(8.5f)
                quadTo(21f, 7f, 19.5f, 7f)
                horizontalLineTo(11.5f)
                lineTo(9.5f, 4.5f)
                horizontalLineTo(4.5f)
                quadTo(3f, 4.5f, 3f, 6f)
                close()
            }
        }
    }

    val FileText: ImageVector by lazy {
        strokeIcon("FileText") {
            strokePath {
                moveTo(6f, 2.5f)
                horizontalLineTo(14.5f)
                lineTo(19f, 7f)
                verticalLineTo(21f)
                horizontalLineTo(6f)
                close()
                moveTo(9f, 12f)
                horizontalLineTo(16f)
                moveTo(9f, 16f)
                horizontalLineTo(14f)
            }
        }
    }

    val QrCode: ImageVector by lazy {
        strokeIcon("QrCode") {
            strokePath {
                moveTo(3.5f, 3.5f)
                horizontalLineTo(10f)
                verticalLineTo(10f)
                horizontalLineTo(3.5f)
                close()
                moveTo(14f, 3.5f)
                horizontalLineTo(20.5f)
                verticalLineTo(10f)
                horizontalLineTo(14f)
                close()
                moveTo(3.5f, 14f)
                horizontalLineTo(10f)
                verticalLineTo(20.5f)
                horizontalLineTo(3.5f)
                close()
                moveTo(14f, 14f)
                horizontalLineTo(17.5f)
                moveTo(14f, 17.5f)
                verticalLineTo(20.5f)
                moveTo(17.5f, 17.5f)
                horizontalLineTo(20.5f)
                verticalLineTo(20.5f)
            }
        }
    }

    val Globe: ImageVector by lazy {
        strokeIcon("Globe") {
            strokePath {
                moveTo(12f, 3f)
                arcTo(9f, 9f, 0f, true, true, 12f, 21f)
                arcTo(9f, 9f, 0f, true, true, 12f, 3f)
                moveTo(12f, 3f)
                arcTo(4.2f, 9f, 0f, true, true, 12f, 21f)
                arcTo(4.2f, 9f, 0f, true, true, 12f, 3f)
                moveTo(3.3f, 9.5f)
                horizontalLineTo(20.7f)
                moveTo(3.3f, 14.5f)
                horizontalLineTo(20.7f)
            }
        }
    }
}

@Composable
fun PigeonMark(
    modifier: Modifier = Modifier,
    size: Dp = 20.dp,
    monochromeColor: Color? = null,
) {
    Canvas(modifier = modifier.size(size)) {
        val sx = this.size.width / 24f
        val sy = this.size.height / 24f

        val p1 = Path().apply {
            moveTo(1f * sx, 21.5f * sy)
            lineTo(11.2f * sx, 2f * sy)
            lineTo(14.8f * sx, 11.5f * sy)
            close()
        }
        val p2 = Path().apply {
            moveTo(23f * sx, 3.5f * sy)
            lineTo(14.8f * sx, 11.5f * sy)
            lineTo(12.2f * sx, 20.8f * sy)
            close()
        }
        val p3 = Path().apply {
            moveTo(12.2f * sx, 20.8f * sy)
            lineTo(8f * sx, 16.8f * sy)
            lineTo(14.8f * sx, 11.5f * sy)
            close()
        }
        drawPath(p1, color = monochromeColor ?: Color(0xFF1B5E8A))
        drawPath(p2, color = monochromeColor ?: Color(0xFF328CC1))
        drawPath(p3, color = monochromeColor ?: Color(0xFF2A72DA))
    }
}
