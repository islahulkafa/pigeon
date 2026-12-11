package app.pigeon.ui.sheets

import android.Manifest
import android.content.pm.PackageManager
import android.util.Size as AndroidSize
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageAnalysis
import androidx.camera.core.Preview
import androidx.camera.core.resolutionselector.ResolutionSelector
import androidx.camera.core.resolutionselector.ResolutionStrategy
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.camera.view.PreviewView
import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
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
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.LocalLifecycleOwner
import app.pigeon.LocalNetworkEndpoint
import app.pigeon.PigeonUiSnapshot
import app.pigeon.formatConnectUri
import app.pigeon.formatFingerprintGroups
import app.pigeon.ui.components.PigeonPrimaryButton
import app.pigeon.ui.components.QrCodeCard
import app.pigeon.ui.components.SegmentedTabBar
import app.pigeon.ui.theme.MonoTextStyle
import app.pigeon.ui.theme.PigeonPalette
import com.google.zxing.BinaryBitmap
import com.google.zxing.PlanarYUVLuminanceSource
import com.google.zxing.common.HybridBinarizer
import com.google.zxing.qrcode.QRCodeReader
import java.util.concurrent.Executors

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun QrConnectSheet(
    snap: PigeonUiSnapshot,
    localEndpoints: List<LocalNetworkEndpoint>,
    onScannedUri: (String) -> Unit,
    onPasteFromClipboard: () -> String,
    onCopyLink: (String) -> Unit,
    onDismiss: () -> Unit,
) {
    val palette = PigeonPalette.current
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    var activeTab by remember { mutableIntStateOf(0) } // 0 = Scan, 1 = My Code
    var errorMsg by remember { mutableStateOf<String?>(null) }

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
        ) {
            SegmentedTabBar(
                labels = listOf("Scan", "My Code"),
                selectedIndex = activeTab,
                onSelect = {
                    errorMsg = null
                    activeTab = it
                },
            )

            Spacer(Modifier.height(16.dp))

            if (activeTab == 0) {
                QrScannerTab(
                    onDetected = { uri ->
                        if (uri.startsWith("pigeon://")) {
                            onScannedUri(uri)
                        } else {
                            errorMsg = "Not a Pigeon QR code"
                        }
                    },
                    onPasteClick = {
                        val text = onPasteFromClipboard().trim()
                        if (text.startsWith("pigeon://")) {
                            onScannedUri(text)
                        } else {
                            errorMsg = "No link in clipboard"
                        }
                    },
                    errorMsg = errorMsg,
                )
            } else {
                MyQrCodeTab(
                    snap = snap,
                    localEndpoints = localEndpoints,
                    onCopyLink = onCopyLink,
                )
            }
        }
    }
}

@Composable
private fun QrScannerTab(
    onDetected: (String) -> Unit,
    onPasteClick: () -> Unit,
    errorMsg: String?,
) {
    val palette = PigeonPalette.current
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current

    var hasCameraPermission by remember {
        mutableStateOf(
            ContextCompat.checkSelfPermission(context, Manifest.permission.CAMERA) ==
                PackageManager.PERMISSION_GRANTED
        )
    }
    var scanLocked by remember { mutableStateOf(false) }

    val permLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestPermission()
    ) { granted ->
        hasCameraPermission = granted
    }

    LaunchedEffect(Unit) {
        if (!hasCameraPermission) {
            permLauncher.launch(Manifest.permission.CAMERA)
        }
    }

    if (hasCameraPermission) {
        val analysisExecutor = remember { Executors.newSingleThreadExecutor() }
        val previewView = remember { PreviewView(context) }

        DisposableEffect(lifecycleOwner) {
            val cameraProviderFuture = ProcessCameraProvider.getInstance(context)
            val mainExecutor = ContextCompat.getMainExecutor(context)
            var providerRef: ProcessCameraProvider? = null
            val reader = QRCodeReader()

            cameraProviderFuture.addListener(
                {
                    val provider = runCatching { cameraProviderFuture.get() }.getOrNull() ?: return@addListener
                    providerRef = provider
                    val preview = Preview.Builder().build().also {
                        it.surfaceProvider = previewView.surfaceProvider
                    }
                    var yBuffer = ByteArray(0)
                    val resolutionSelector = ResolutionSelector.Builder()
                        .setResolutionStrategy(
                            ResolutionStrategy(
                                AndroidSize(640, 480),
                                ResolutionStrategy.FALLBACK_RULE_CLOSEST_HIGHER_THEN_LOWER,
                            )
                        )
                        .build()
                    val analysis = ImageAnalysis.Builder()
                        .setResolutionSelector(resolutionSelector)
                        .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
                        .build()
                    analysis.setAnalyzer(analysisExecutor) { image ->
                        try {
                            if (scanLocked) return@setAnalyzer
                            val plane = image.planes.firstOrNull() ?: return@setAnalyzer
                            val buf = plane.buffer
                            val remaining = buf.remaining()
                            if (yBuffer.size < remaining) {
                                yBuffer = ByteArray(remaining)
                            }
                            buf.get(yBuffer, 0, remaining)
                            val source = PlanarYUVLuminanceSource(
                                yBuffer,
                                plane.rowStride,
                                image.height,
                                0,
                                0,
                                image.width,
                                image.height,
                                false,
                            )
                            val bitmap = BinaryBitmap(HybridBinarizer(source))
                            val decoded = runCatching { reader.decode(bitmap) }.getOrNull()
                            reader.reset()
                            val text = decoded?.text
                            if (!text.isNullOrBlank()) {
                                scanLocked = true
                                mainExecutor.execute {
                                    onDetected(text)
                                }
                            }
                        } finally {
                            image.close()
                        }
                    }

                    runCatching {
                        provider.unbindAll()
                        provider.bindToLifecycle(
                            lifecycleOwner,
                            CameraSelector.DEFAULT_BACK_CAMERA,
                            preview,
                            analysis,
                        )
                    }
                },
                mainExecutor,
            )

            onDispose {
                runCatching { providerRef?.unbindAll() }
                analysisExecutor.shutdown()
            }
        }

        Box(
            modifier = Modifier
                .fillMaxWidth()
                .aspectRatio(1f)
                .clip(RoundedCornerShape(14.dp))
                .background(palette.bgCanvas),
            contentAlignment = Alignment.Center,
        ) {
            AndroidView(
                factory = { previewView },
                modifier = Modifier.fillMaxSize(),
            )
            Text(
                text = "Point camera at QR code",
                style = MaterialTheme.typography.labelMedium,
                color = Color.White,
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .padding(12.dp)
                    .clip(RoundedCornerShape(8.dp))
                    .background(Color.Black.copy(alpha = 0.55f))
                    .padding(horizontal = 12.dp, vertical = 6.dp),
            )
        }
    } else {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(12.dp))
                .background(palette.bgElevated)
                .padding(20.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            Text(
                text = "Camera access needed to scan QR codes",
                style = MaterialTheme.typography.bodyMedium,
                color = palette.textPrimary,
            )
            Spacer(Modifier.height(12.dp))
            PigeonPrimaryButton(
                text = "Allow Camera",
                onClick = { permLauncher.launch(Manifest.permission.CAMERA) },
            )
        }
    }

    if (!errorMsg.isNullOrEmpty()) {
        Spacer(Modifier.height(10.dp))
        Text(
            text = errorMsg,
            style = MaterialTheme.typography.bodySmall,
            color = palette.statusError,
        )
    }

    Spacer(Modifier.height(12.dp))
    OutlinedButton(
        onClick = onPasteClick,
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(8.dp),
    ) {
        Text("Paste Link", color = palette.textPrimary)
    }
}

@Composable
private fun MyQrCodeTab(
    snap: PigeonUiSnapshot,
    localEndpoints: List<LocalNetworkEndpoint>,
    onCopyLink: (String) -> Unit,
) {
    val palette = PigeonPalette.current
    var selectedIdx by remember(localEndpoints.size) { mutableIntStateOf(0) }
    val endpoints = if (localEndpoints.isNotEmpty()) {
        localEndpoints
    } else {
        listOf(LocalNetworkEndpoint("Local", "127.0.0.1"))
    }
    val chosen = endpoints[selectedIdx.coerceIn(0, endpoints.lastIndex)]
    val uri = remember(chosen, snap.tcpPort, snap.fingerprint, snap.deviceName) {
        formatConnectUri(chosen.ip, snap.tcpPort, snap.fingerprint, snap.deviceName)
    }

    Column(
        modifier = Modifier.fillMaxWidth(),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        if (endpoints.size > 1) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .horizontalScroll(rememberScrollState()),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                endpoints.forEachIndexed { idx, ep ->
                    FilterChip(
                        selected = idx == selectedIdx,
                        onClick = { selectedIdx = idx },
                        label = { Text("${ep.label} ${ep.ip}") },
                        colors = FilterChipDefaults.filterChipColors(
                            selectedContainerColor = palette.accent.copy(alpha = 0.16f),
                            selectedLabelColor = palette.accent,
                        ),
                    )
                }
            }
            Spacer(Modifier.height(10.dp))
        }

        QrCodeCard(payload = uri, size = 232.dp)

        Spacer(Modifier.height(12.dp))
        Text(
            text = "${chosen.ip}:${snap.tcpPort}",
            style = MonoTextStyle,
            color = palette.textPrimary,
        )
        if (snap.fingerprint.isNotEmpty()) {
            Spacer(Modifier.height(4.dp))
            Text(
                text = formatFingerprintGroups(snap.fingerprint, 16),
                style = MonoTextStyle,
                color = palette.textSecondary,
            )
        }
        Spacer(Modifier.height(14.dp))
        PigeonPrimaryButton(
            text = "Copy Link",
            onClick = { onCopyLink(uri) },
            modifier = Modifier.fillMaxWidth(),
        )
    }
}
