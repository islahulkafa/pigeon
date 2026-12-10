package app.pigeon

import android.Manifest
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.net.Uri
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import app.pigeon.ui.components.PigeonBottomNavBar
import app.pigeon.ui.icons.PigeonIcons
import app.pigeon.ui.screens.ActivityScreen
import app.pigeon.ui.screens.NearbyScreen
import app.pigeon.ui.screens.SettingsScreen
import app.pigeon.ui.sheets.AddByIpSheet
import app.pigeon.ui.sheets.IncomingTextSheet
import app.pigeon.ui.sheets.IncomingTransferSheet
import app.pigeon.ui.sheets.PairingVerificationSheet
import app.pigeon.ui.sheets.QrConnectSheet
import app.pigeon.ui.sheets.SendToPeerSheet
import app.pigeon.ui.theme.PigeonPalette
import app.pigeon.ui.theme.PigeonTheme
import app.pigeon.ui.theme.PigeonThemeMode
import app.pigeon.ui.theme.ThemePreferences
import kotlinx.coroutines.launch

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        ThemePreferences.init(this)
        PigeonBridge.ensureStarted(this)
        setContent {
            val themeMode by ThemePreferences.themeMode.collectAsState()
            val isDark = when (themeMode) {
                PigeonThemeMode.System -> isSystemInDarkTheme()
                PigeonThemeMode.Dark -> true
                PigeonThemeMode.Light -> false
            }
            LaunchedEffect(isDark) {
                val style = if (isDark) {
                    SystemBarStyle.dark(Color.TRANSPARENT)
                } else {
                    SystemBarStyle.light(Color.TRANSPARENT, Color.TRANSPARENT)
                }
                enableEdgeToEdge(statusBarStyle = style, navigationBarStyle = style)
            }
            PigeonTheme(themeMode = themeMode) {
                PigeonRootScreen(
                    themeMode = themeMode,
                    onSelectThemeMode = { mode -> ThemePreferences.setThemeMode(this, mode) },
                )
            }
        }
    }

    override fun onResume() {
        super.onResume()
        PigeonBridge.ensureStarted(this)
        PigeonBridge.setDiscoverable(true)
        PigeonBridge.refreshDiscovery()
    }

    override fun onStop() {
        super.onStop()
        if (!PigeonBridge.backgroundDiscoverable.value) {
            PigeonBridge.setDiscoverable(false)
        }
    }
}

@Composable
private fun PigeonRootScreen(
    themeMode: PigeonThemeMode,
    onSelectThemeMode: (PigeonThemeMode) -> Unit,
) {
    val context = LocalContext.current
    val palette = PigeonPalette.current
    val scope = rememberCoroutineScope()
    val snackbarHostState = remember { SnackbarHostState() }

    val snap by PigeonBridge.snapshot.collectAsState()
    val pendingShareUris by PigeonBridge.pendingShareUris.collectAsState()
    val pendingShareText by PigeonBridge.pendingShareText.collectAsState()
    val bgDiscoverable by PigeonBridge.backgroundDiscoverable.collectAsState()

    var selectedTab by remember { mutableIntStateOf(0) }
    var targetPeerForPicker by remember { mutableStateOf<PeerItem?>(null) }
    var sendSheetPeer by remember { mutableStateOf<PeerItem?>(null) }
    var showAddByIp by remember { mutableStateOf(false) }
    var showQrSheet by remember { mutableStateOf(false) }
    var lastAutoCopySeq by remember { mutableLongStateOf(0L) }
    var localEndpoints by remember { mutableStateOf(NetworkAddressProvider.activeIpv4Endpoints()) }

    val notifPermLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestPermission()
    ) {}

    LaunchedEffect(Unit) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            notifPermLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
        }
    }

    LaunchedEffect(snap.peers.size, snap.tcpPort) {
        localEndpoints = NetworkAddressProvider.activeIpv4Endpoints()
    }

    val filePicker = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenMultipleDocuments()
    ) { uris ->
        val peer = targetPeerForPicker
        if (peer != null && uris.isNotEmpty()) {
            PigeonBridge.sendUris(context, peer, uris)
            selectedTab = 1
        }
        targetPeerForPicker = null
    }

    val folderPicker = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenDocumentTree()
    ) { treeUri ->
        val peer = targetPeerForPicker
        if (peer != null && treeUri != null) {
            selectedTab = 1
            PigeonBridge.sendFolderTree(context, peer, treeUri) { ok ->
                if (!ok) {
                    scope.launch { snackbarHostState.showSnackbar("Selected folder has no readable files") }
                }
            }
        }
        targetPeerForPicker = null
    }

    val activeTransferCount = snap.transfers.count { it.status == 0 || it.status == 1 }

    fun copyToClipboard(label: String, value: String, feedback: String) {
        val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
        cm?.setPrimaryClip(ClipData.newPlainText(label, value))
        scope.launch {
            snackbarHostState.showSnackbar(feedback)
        }
    }

    fun readClipboardText(): String {
        val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
        val clip = cm?.primaryClip ?: return ""
        if (clip.itemCount <= 0) return ""
        return clip.getItemAt(0).coerceToText(context)?.toString().orEmpty()
    }

    fun openContentUri(uriString: String) {
        val uri = runCatching { Uri.parse(uriString) }.getOrNull() ?: return
        val viewIntent = Intent(Intent.ACTION_VIEW).apply {
            setDataAndType(uri, context.contentResolver.getType(uri) ?: "*/*")
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
        val opened = runCatching { context.startActivity(viewIntent) }.isSuccess
        if (!opened) {
            scope.launch { snackbarHostState.showSnackbar("No app found to open this file") }
        }
    }

    fun openWebUrl(url: String) {
        val clean = url.trim()
        val intent = Intent(Intent.ACTION_VIEW, Uri.parse(clean))
        runCatching { context.startActivity(intent) }
    }

    LaunchedEffect(snap.autoCopySeq) {
        if (snap.autoCopySeq > lastAutoCopySeq) {
            lastAutoCopySeq = snap.autoCopySeq
            if (snap.autoCopyText.isNotEmpty()) {
                copyToClipboard("Pigeon Text", snap.autoCopyText, "Copied received text to clipboard")
            }
        }
    }

    Scaffold(
        containerColor = palette.bgCanvas,
        snackbarHost = { SnackbarHost(snackbarHostState) },
        topBar = {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .statusBarsPadding(),
            ) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(start = 16.dp, end = 8.dp, top = 10.dp, bottom = 10.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = when (selectedTab) {
                            0 -> "Pigeon"
                            1 -> "Activity"
                            else -> "Settings"
                        },
                        style = MaterialTheme.typography.titleLarge,
                        color = palette.textPrimary,
                        modifier = Modifier.weight(1f),
                    )
                    if (selectedTab == 0) {
                        IconButton(
                            onClick = {
                                localEndpoints = NetworkAddressProvider.activeIpv4Endpoints()
                                showQrSheet = true
                            },
                            modifier = Modifier.size(40.dp),
                        ) {
                            Icon(
                                imageVector = PigeonIcons.QrCode,
                                contentDescription = "QR Connect",
                                tint = palette.textSecondary,
                                modifier = Modifier.size(20.dp),
                            )
                        }
                        IconButton(
                            onClick = { showAddByIp = true },
                            modifier = Modifier.size(40.dp),
                        ) {
                            Icon(
                                imageVector = PigeonIcons.Plus,
                                contentDescription = "Add device by IP",
                                tint = palette.textSecondary,
                                modifier = Modifier.size(20.dp),
                            )
                        }
                        IconButton(
                            onClick = {
                                localEndpoints = NetworkAddressProvider.activeIpv4Endpoints()
                                PigeonBridge.refreshDiscovery()
                            },
                            modifier = Modifier.size(40.dp),
                        ) {
                            Icon(
                                imageVector = PigeonIcons.Refresh,
                                contentDescription = "Refresh nearby devices",
                                tint = palette.textSecondary,
                                modifier = Modifier.size(20.dp),
                            )
                        }
                    }
                }
                HorizontalDivider(thickness = 1.dp, color = palette.borderSubtle)
            }
        },
        bottomBar = {
            PigeonBottomNavBar(
                selectedTab = selectedTab,
                activeTransferCount = activeTransferCount,
                onSelectTab = { selectedTab = it },
            )
        },
    ) { innerPadding ->
        when (selectedTab) {
            0 -> NearbyScreen(
                snap = snap,
                localEndpoints = localEndpoints,
                pendingShareCount = pendingShareUris.size,
                hasPendingShareText = !pendingShareText.isNullOrBlank(),
                onClearPendingShare = {
                    PigeonBridge.clearPendingShareUris()
                    PigeonBridge.clearPendingShareText()
                },
                onCopyEndpoint = { addr -> copyToClipboard("Pigeon Address", addr, "Address copied") },
                onAddByIp = { showAddByIp = true },
                onRefresh = {
                    localEndpoints = NetworkAddressProvider.activeIpv4Endpoints()
                    PigeonBridge.refreshDiscovery()
                },
                onSend = { peer ->
                    val sharedText = pendingShareText
                    when {
                        !sharedText.isNullOrBlank() -> {
                            PigeonBridge.sendText(peer, sharedText)
                            PigeonBridge.clearPendingShareText()
                            selectedTab = 1
                        }
                        pendingShareUris.isNotEmpty() -> {
                            PigeonBridge.sendUris(context, peer, pendingShareUris)
                            PigeonBridge.clearPendingShareUris()
                            selectedTab = 1
                        }
                        else -> {
                            sendSheetPeer = peer
                        }
                    }
                },
                onPair = { peer -> PigeonBridge.requestPair(peer) },
                modifier = Modifier.padding(innerPadding),
            )

            1 -> ActivityScreen(
                transfers = snap.transfers,
                history = snap.history,
                onCancelTransfer = { id -> PigeonBridge.cancelTransfer(id) },
                onPauseTransfer = { id -> PigeonBridge.pauseTransfer(id) },
                onResumeTransfer = { id -> PigeonBridge.resumeTransfer(id) },
                onRetryTransfer = { id -> PigeonBridge.retryTransfer(context, id) },
                onClearHistory = { PigeonBridge.clearHistory() },
                onOpenUri = ::openContentUri,
                onCopyText = { txt -> copyToClipboard("Pigeon Text", txt, "Text copied") },
                onOpenUrl = ::openWebUrl,
                modifier = Modifier.padding(innerPadding),
            )

            else -> SettingsScreen(
                snap = snap,
                bgDiscoverable = bgDiscoverable,
                themeMode = themeMode,
                onToggleBg = { enabled ->
                    if (enabled) ReceiveService.start(context) else ReceiveService.stop(context)
                },
                onSaveSettings = { name, autoAccept ->
                    PigeonBridge.updateSettings(name, autoAccept)
                    scope.launch { snackbarHostState.showSnackbar("Settings saved") }
                },
                onSelectThemeMode = onSelectThemeMode,
                onCopyFingerprint = { fp -> copyToClipboard("Pigeon Fingerprint", fp, "Fingerprint copied") },
                onRevokeTrusted = { fp -> PigeonBridge.removeTrusted(fp) },
                modifier = Modifier.padding(innerPadding),
            )
        }
    }

    val activeReq = snap.pendingRequests.firstOrNull { it.isPair || it.isText || !it.trusted }
    if (activeReq != null) {
        when {
            activeReq.isPair -> {
                PairingVerificationSheet(
                    request = activeReq,
                    onConfirm = { PigeonBridge.respondPair(activeReq.requestId, true) },
                    onCancel = { PigeonBridge.respondPair(activeReq.requestId, false) },
                )
            }
            activeReq.isText -> {
                IncomingTextSheet(
                    request = activeReq,
                    onCopy = {
                        copyToClipboard("Pigeon Text", activeReq.textContent, "Text copied")
                        PigeonBridge.respondTransfer(context, activeReq, true)
                    },
                    onCopyAndOpen = {
                        copyToClipboard("Pigeon Text", activeReq.textContent, "Text copied")
                        PigeonBridge.respondTransfer(context, activeReq, true)
                        openWebUrl(activeReq.textContent)
                    },
                    onDecline = { PigeonBridge.respondTransfer(context, activeReq, false) },
                )
            }
            else -> {
                IncomingTransferSheet(
                    request = activeReq,
                    onAccept = {
                        PigeonBridge.respondTransfer(context, activeReq, true)
                        selectedTab = 1
                    },
                    onDecline = { PigeonBridge.respondTransfer(context, activeReq, false) },
                )
            }
        }
    }

    val sheetPeer = sendSheetPeer
    if (sheetPeer != null) {
        SendToPeerSheet(
            peer = sheetPeer,
            initialClipboard = remember(sheetPeer) { readClipboardText() },
            onPickFiles = {
                targetPeerForPicker = sheetPeer
                filePicker.launch(arrayOf("*/*"))
            },
            onPickFolder = {
                targetPeerForPicker = sheetPeer
                folderPicker.launch(null)
            },
            onSendText = { txt ->
                PigeonBridge.sendText(sheetPeer, txt)
                selectedTab = 1
            },
            onDismiss = { sendSheetPeer = null },
        )
    }

    if (showAddByIp) {
        AddByIpSheet(
            onAdd = { ip, port, name -> PigeonBridge.addPeerByIp(ip, port, name) },
            onDismiss = { showAddByIp = false },
        )
    }

    if (showQrSheet) {
        QrConnectSheet(
            snap = snap,
            localEndpoints = localEndpoints,
            onScannedUri = { uri ->
                val res = PigeonBridge.connectAndPairFromUri(uri)
                showQrSheet = false
                res.onSuccess { peerName ->
                    scope.launch {
                        snackbarHostState.showSnackbar("Pair request sent to $peerName")
                    }
                }.onFailure { err ->
                    scope.launch {
                        snackbarHostState.showSnackbar(err.message ?: "Failed to connect")
                    }
                }
            },
            onPasteFromClipboard = ::readClipboardText,
            onCopyLink = { uri -> copyToClipboard("Pigeon Connect Link", uri, "Connect link copied") },
            onDismiss = { showQrSheet = false },
        )
    }
}
