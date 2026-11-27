package com.idimus.phonesync

import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.TextButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.text.DateFormat
import java.util.Date
import kotlin.math.cos
import kotlin.math.sin

private val Accent = Color(0xFF34D399)
private val AccentDeep = Color(0xFF10B981)
private val Idle = Color(0xFF5B6782)
private val Warn = Color(0xFFF59E0B)
private val TextMain = Color(0xFFE8EDF7)
private val Muted = Color(0xFF8B97B3)
private val Section = Color(0xFF6B7896)
private val CardFill = Color(0xDB1B2233)
private val CardBorder = Color(0x12FFFFFF)
private val FieldFill = Color(0xFF121828)
private val FieldBorder = Color(0xFF2A3450)

class MainActivity : ComponentActivity() {
    private var permissionsGranted by mutableStateOf(false)

    private val requestPermissions = registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        refreshPermissions()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        AppState.init(this)
        setContent {
            PhoneSyncScreen(permissionsGranted) { requestPermissions.launch(wantedPermissions()) }
        }
    }

    override fun onResume() {
        super.onResume()
        refreshPermissions()
    }

    private fun mediaPermissions() =
        if (Build.VERSION.SDK_INT >= 33) listOf(Manifest.permission.READ_MEDIA_IMAGES, Manifest.permission.READ_MEDIA_VIDEO)
        else listOf(Manifest.permission.READ_EXTERNAL_STORAGE)

    private fun wantedPermissions(): Array<String> {
        val all = mediaPermissions() + Manifest.permission.ACCESS_MEDIA_LOCATION +
            (if (Build.VERSION.SDK_INT >= 33) listOf(Manifest.permission.POST_NOTIFICATIONS) else emptyList())
        return all.toTypedArray()
    }

    private fun refreshPermissions() {
        permissionsGranted = mediaPermissions().all { checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED }
    }
}

@Composable
private fun PhoneSyncScreen(permissionsGranted: Boolean, onGrant: () -> Unit) {
    val context = LocalContext.current
    val pc by AppState.pc.collectAsStateWithLifecycle()
    val progress by AppState.progress.collectAsStateWithLifecycle()
    val lastSync by AppState.lastSync.collectAsStateWithLifecycle()
    val autoSync by AppState.autoSync.collectAsStateWithLifecycle()
    val pcConnected by AppState.pcConnected.collectAsStateWithLifecycle()

    Box(
        Modifier
            .fillMaxSize()
            .background(Brush.linearGradient(listOf(Color(0xFF0D121F), Color(0xFF12182B))))
            .background(Brush.radialGradient(listOf(Accent.copy(alpha = 0.12f), Color.Transparent), radius = 900f, center = Offset(540f, 700f)))
    ) {
        Column(
            Modifier
                .fillMaxSize()
                .safeDrawingPadding()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 20.dp, vertical = 16.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp),
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("PhoneSync", color = TextMain, fontSize = 28.sp, fontWeight = FontWeight.Bold)
                    Text("Camera roll to your PC", color = Muted, fontSize = 13.sp)
                }
                when {
                    !permissionsGranted -> StatusPill("Needs access", Warn)
                    progress.running -> StatusPill("Syncing", Accent)
                    pc != null -> StatusPill(pc!!.name, Accent)
                    else -> StatusPill("Not paired", Idle)
                }
            }

            val fraction = if (progress.running && progress.bytesTotal > 0) progress.bytesDone.toFloat() / progress.bytesTotal else -1f
            Box(Modifier.fillMaxWidth().padding(top = 8.dp), contentAlignment = Alignment.Center) {
                SyncOrb(
                    color = when {
                        progress.failed && !progress.running -> Warn
                        pc != null && permissionsGranted -> Accent
                        else -> Idle
                    },
                    spinning = progress.running,
                    progress = fraction,
                    big = when {
                        progress.running && progress.total > 0 -> "${progress.done + 1}/${progress.total}"
                        lastSync != null && pc != null -> lastSync!!.files.toString()
                        else -> ""
                    },
                    small = if (progress.running) "sending" else "last sync",
                )
            }

            Column(Modifier.fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally) {
                val (headline, detail) = when {
                    !permissionsGranted -> "Allow access to photos" to "PhoneSync reads your camera roll so it can send new shots to your PC."
                    pc == null -> "Pair with your PC" to "Open PhoneSync on Windows and choose \"Pair a phone over Wi-Fi\"."
                    progress.running -> progress.stage to progress.file
                    !pcConnected -> "Disconnected" to "Syncing with ${pc!!.name} is off. Tap Connected below to turn it back on."
                    progress.result != null -> (if (progress.failed) "Sync did not finish" else "Done") to progress.result!!
                    else -> "Ready" to "Tap Sync now when you are on the same network as ${pc!!.name}."
                }
                Text(headline, color = TextMain, fontSize = 22.sp, fontWeight = FontWeight.SemiBold, textAlign = TextAlign.Center)
                if (detail.isNotEmpty()) {
                    Spacer(Modifier.height(4.dp))
                    Text(detail, color = Muted, fontSize = 14.sp, textAlign = TextAlign.Center)
                }
                Spacer(Modifier.height(16.dp))
                when {
                    !permissionsGranted -> PrimaryButton("Grant access", onGrant)
                    pc == null -> {}
                    progress.running -> GhostButton("Cancel") { Sync.cancel(context) }
                    !pcConnected -> {}
                    else -> PrimaryButton("Sync now") { Sync.now(context) }
                }
            }

            if (permissionsGranted) {
                if (pc == null) PairCard() else ComputerCard(pc!!)

                if (pc != null) {
                    Card("AUTOMATIC SYNC") {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Column(Modifier.weight(1f)) {
                                Text("Sync in the background", color = TextMain, fontSize = 15.sp, fontWeight = FontWeight.Medium)
                                Text("About every 15 minutes on Wi-Fi, when PhoneSync runs on the PC.", color = Muted, fontSize = 12.sp)
                            }
                            Spacer(Modifier.width(12.dp))
                            Switch(
                                checked = autoSync,
                                onCheckedChange = { Sync.setAuto(context, it) },
                                colors = SwitchDefaults.colors(
                                    checkedThumbColor = Color(0xFF04241A), checkedTrackColor = AccentDeep,
                                    uncheckedThumbColor = Muted, uncheckedTrackColor = FieldFill, uncheckedBorderColor = FieldBorder,
                                ),
                            )
                        }
                    }
                }

                Card("LAST SYNC") {
                    val s = lastSync
                    if (s == null) Text("Never", color = Muted, fontSize = 14.sp)
                    else {
                        Text(formatDate(s.at), color = TextMain, fontSize = 18.sp, fontWeight = FontWeight.SemiBold)
                        Text("${s.files} files to ${s.computer}", color = Muted, fontSize = 13.sp)
                        if (s.folder.isNotEmpty()) Text(s.folder, color = Accent, fontSize = 12.sp, fontFamily = FontFamily.Monospace)
                    }
                }
            }

            Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
                Text("Quit", color = Muted, fontSize = 14.sp, modifier = Modifier
                    .clip(RoundedCornerShape(8.dp))
                    .clickable {
                        // Stops a sync in progress; the automatic sync setting is left as it is.
                        if (progress.running) Sync.cancel(context)
                        (context as? ComponentActivity)?.finishAndRemoveTask()
                    }
                    .padding(horizontal = 24.dp, vertical = 10.dp))
            }
        }
    }
}

@Composable
private fun ComputerCard(pc: PairedPc) {
    val connected by AppState.pcConnected.collectAsStateWithLifecycle()
    var menuOpen by remember { mutableStateOf(false) }
    var confirmForget by remember { mutableStateOf(false) }

    Card("COMPUTER") {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(pc.name, color = TextMain, fontSize = 16.sp, fontWeight = FontWeight.Medium)
                Text("${pc.host}:${pc.port}", color = Muted, fontSize = 12.sp, fontFamily = FontFamily.Monospace)
            }
            ToggleChip(if (connected) "Connected" else "Disconnected", connected) { AppState.setPcConnected(!connected) }
            Box {
                Text("⋮", color = Muted, fontSize = 22.sp, modifier = Modifier
                    .clip(CircleShape)
                    .clickable { menuOpen = true }
                    .padding(horizontal = 12.dp, vertical = 4.dp))
                DropdownMenu(menuOpen, { menuOpen = false }, containerColor = Color(0xFF1B2233)) {
                    DropdownMenuItem(text = { Text("Forget this PC", color = TextMain) }, onClick = {
                        menuOpen = false
                        confirmForget = true
                    })
                }
            }
        }
    }

    if (confirmForget) {
        AlertDialog(
            onDismissRequest = { confirmForget = false },
            containerColor = Color(0xFF1B2233),
            title = { Text("Forget ${pc.name}?", color = TextMain) },
            text = { Text("You will have to pair again to sync with this PC.", color = Muted) },
            confirmButton = { TextButton({ confirmForget = false; AppState.savePc(null) }) { Text("Forget", color = Warn) } },
            dismissButton = { TextButton({ confirmForget = false }) { Text("Cancel", color = TextMain) } },
        )
    }
}

@Composable
private fun ToggleChip(text: String, on: Boolean, onClick: () -> Unit) {
    Text(text, color = if (on) Color(0xFFA7F3D0) else Muted, fontSize = 13.sp, modifier = Modifier
        .clip(RoundedCornerShape(9.dp))
        .background(if (on) AccentDeep.copy(alpha = 0.18f) else Color(0xFF182034))
        .border(1.dp, if (on) AccentDeep else FieldBorder, RoundedCornerShape(9.dp))
        .clickable(onClick = onClick)
        .padding(horizontal = 12.dp, vertical = 8.dp))
}

@Composable
private fun PairCard() {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var searching by remember { mutableStateOf(false) }
    var found by remember { mutableStateOf<List<FoundPc>?>(null) }
    var selected by remember { mutableStateOf<FoundPc?>(null) }
    var address by remember { mutableStateOf("") }
    var code by remember { mutableStateOf("") }
    var error by remember { mutableStateOf<String?>(null) }
    var busy by remember { mutableStateOf(false) }

    fun search() {
        searching = true
        error = null
        scope.launch {
            found = withContext(Dispatchers.IO) { PcLink.discover() }
            searching = false
        }
    }

    fun pair(target: FoundPc) {
        busy = true
        error = null
        scope.launch {
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val client = PcClient(target.host, target.port, null, PhoneIdentity.id(context), PhoneIdentity.name(context))
                    client.pair(code.filter { it.isDigit() })
                }
            }
            busy = false
            result.onSuccess {
                AppState.savePc(PairedPc(it.getString("id"), it.optString("name", target.name), target.host, target.port, it.getString("token")))
            }.onFailure {
                error = if (it is PcError && it.status == 403) "Wrong or expired code" else "Could not reach the PC: ${it.message}"
            }
        }
    }

    Card("PAIR WITH A PC") {
        val target = selected
        if (target == null) {
            Text("Start PhoneSync on Windows, then find it on this network.", color = Muted, fontSize = 13.sp)
            Spacer(Modifier.height(12.dp))
            PrimaryButton(if (searching) "Searching..." else "Find PCs") { if (!searching) search() }
            found?.let { list ->
                Spacer(Modifier.height(12.dp))
                if (list.isEmpty()) Text("No PC answered. Check that both are on the same Wi-Fi, or type the address below.",
                    color = Warn, fontSize = 13.sp)
                list.forEach { pc ->
                    Row(Modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp)).clickable { selected = pc }.padding(vertical = 10.dp),
                        verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text(pc.name, color = TextMain, fontSize = 15.sp, fontWeight = FontWeight.Medium)
                            Text(pc.host, color = Muted, fontSize = 12.sp, fontFamily = FontFamily.Monospace)
                        }
                        Text("Pair", color = Accent, fontSize = 14.sp)
                    }
                }
            }
            Spacer(Modifier.height(14.dp))
            Text("Or by address (for VPN)", color = Muted, fontSize = 12.sp)
            Spacer(Modifier.height(6.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                Field(address, { address = it }, "192.168.0.22", KeyboardType.Uri, Modifier.weight(1f))
                Spacer(Modifier.width(8.dp))
                GhostButton("Next") {
                    val host = address.trim().substringBefore(':')
                    val port = address.trim().substringAfter(':', "").toIntOrNull() ?: PC_HTTP_PORT
                    if (host.isNotEmpty()) selected = FoundPc("", host, host, port)
                }
            }
        } else {
            Text("Enter the code shown by PhoneSync on ${target.name}.", color = Muted, fontSize = 13.sp)
            Spacer(Modifier.height(10.dp))
            Field(code, { code = it.filter(Char::isDigit).take(6) }, "000000", KeyboardType.Number, Modifier.fillMaxWidth(), big = true)
            Spacer(Modifier.height(12.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                PrimaryButton(if (busy) "Pairing..." else "Pair") { if (!busy && code.length == 6) pair(target) }
                Spacer(Modifier.width(12.dp))
                GhostButton("Back") {
                    selected = null
                    code = ""
                    error = null
                }
            }
        }
        error?.let {
            Spacer(Modifier.height(10.dp))
            Text(it, color = Warn, fontSize = 13.sp)
        }
    }
}

@Composable
private fun Field(value: String, onChange: (String) -> Unit, hint: String, type: KeyboardType, modifier: Modifier, big: Boolean = false) {
    val style = TextStyle(color = TextMain, fontSize = if (big) 28.sp else 15.sp, fontFamily = FontFamily.Monospace,
        textAlign = if (big) TextAlign.Center else TextAlign.Start, letterSpacing = if (big) 6.sp else 0.sp)
    Box(
        modifier
            .clip(RoundedCornerShape(9.dp))
            .background(FieldFill)
            .border(1.dp, FieldBorder, RoundedCornerShape(9.dp))
            .padding(horizontal = 12.dp, vertical = if (big) 12.dp else 10.dp)
    ) {
        if (value.isEmpty()) Text(hint, style = style.copy(color = Idle), modifier = Modifier.fillMaxWidth())
        BasicTextField(value, onChange, singleLine = true, textStyle = style, cursorBrush = SolidColor(Accent),
            keyboardOptions = KeyboardOptions(keyboardType = type), modifier = Modifier.fillMaxWidth())
    }
}

@Composable
private fun Card(title: String, content: @Composable () -> Unit) {
    Column(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(CardFill)
            .border(1.dp, CardBorder, RoundedCornerShape(16.dp))
            .padding(18.dp)
    ) {
        Text(title, color = Section, fontSize = 11.sp, fontWeight = FontWeight.Bold, letterSpacing = 1.6.sp)
        Spacer(Modifier.height(10.dp))
        content()
    }
}

@Composable
private fun StatusPill(text: String, color: Color) {
    Row(
        Modifier
            .clip(CircleShape)
            .background(color.copy(alpha = 0.12f))
            .border(1.dp, color.copy(alpha = 0.35f), CircleShape)
            .padding(horizontal = 12.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(Modifier.size(8.dp).clip(CircleShape).background(color))
        Spacer(Modifier.width(8.dp))
        Text(text, color = TextMain, fontSize = 13.sp, maxLines = 1)
    }
}

@Composable
private fun PrimaryButton(text: String, onClick: () -> Unit) {
    Box(
        Modifier
            .clip(CircleShape)
            .background(Brush.linearGradient(listOf(Color(0xFF6EE7B7), AccentDeep)))
            .clickable(onClick = onClick)
            .padding(horizontal = 32.dp, vertical = 14.dp),
        contentAlignment = Alignment.Center,
    ) {
        Text(text, color = Color(0xFF04241A), fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
    }
}

@Composable
private fun GhostButton(text: String, onClick: () -> Unit) {
    Text(text, color = TextMain, fontSize = 13.sp, modifier = Modifier
        .clip(RoundedCornerShape(9.dp))
        .background(Color(0xFF182034))
        .border(1.dp, FieldBorder, RoundedCornerShape(9.dp))
        .clickable(onClick = onClick)
        .padding(horizontal = 14.dp, vertical = 10.dp))
}

@Composable
private fun SyncOrb(color: Color, spinning: Boolean, progress: Float, big: String, small: String) {
    val transition = rememberInfiniteTransition(label = "spin")
    val spin by transition.animateFloat(0f, 360f, infiniteRepeatable(tween(1400, easing = LinearEasing), RepeatMode.Restart), label = "angle")
    val angle = if (spinning) spin else 0f

    Box(Modifier.size(230.dp), contentAlignment = Alignment.Center) {
        Canvas(Modifier.fillMaxSize()) {
            val c = center
            val outer = size.minDimension / 2f
            drawCircle(Brush.radialGradient(listOf(color.copy(alpha = 0.24f), Color.Transparent), c, outer), outer, c)
            val disc = outer * 0.78f
            drawCircle(Brush.verticalGradient(listOf(Color(0xFF222B42), Color(0xFF151B2C)), c.y - disc, c.y + disc), disc, c)
            drawCircle(Color(0x16FFFFFF), disc, c, style = Stroke(1.2.dp.toPx()))
            if (progress >= 0f) {
                val rr = outer * 0.9f
                val tl = Offset(c.x - rr, c.y - rr)
                drawCircle(Color(0x12FFFFFF), rr, c, style = Stroke(4.dp.toPx()))
                drawArc(color, -90f, 360f * progress.coerceIn(0f, 1f), false, tl, Size(2 * rr, 2 * rr),
                    style = Stroke(4.dp.toPx(), cap = StrokeCap.Round))
            }
            val r = disc * 0.72f
            val w = size.minDimension * 0.035f
            rotate(-angle, c) {
                arrowArc(c, r, 20f, 140f, w, color)
                arrowArc(c, r, 200f, 140f, w, color)
            }
        }
        if (big.isNotEmpty()) {
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Text(big, color = TextMain, fontSize = 36.sp, fontWeight = FontWeight.SemiBold)
                Text(small.uppercase(), color = Muted, fontSize = 12.sp, letterSpacing = 1.4.sp)
            }
        }
    }
}

// Same geometry as the Windows SyncOrb: angles counter-clockwise from 3 o'clock.
private fun DrawScope.arrowArc(c: Offset, r: Float, startDeg: Float, spanDeg: Float, width: Float, color: Color) {
    val box = Size(2 * r, 2 * r)
    val topLeft = Offset(c.x - r, c.y - r)
    val steps = 6
    for (i in 0 until steps) {
        val alpha = 0.15f + 0.85f * (i + 1) / steps
        // drawArc measures clockwise, so negate to keep the counter-clockwise convention.
        drawArc(color.copy(alpha = alpha), -(startDeg + spanDeg * i / steps), -spanDeg / steps - 0.5f, false,
            topLeft, box, style = Stroke(width, cap = if (i == 0) StrokeCap.Round else StrokeCap.Butt))
    }
    val a = Math.toRadians((startDeg + spanDeg).toDouble())
    val end = Offset(c.x + r * cos(a).toFloat(), c.y - r * sin(a).toFloat())
    val tangent = Offset(-sin(a).toFloat(), -cos(a).toFloat())
    val normal = Offset(cos(a).toFloat(), -sin(a).toFloat())
    val h = width * 1.6f
    val head = Path().apply {
        moveTo(end.x + tangent.x * h * 1.1f, end.y + tangent.y * h * 1.1f)
        lineTo(end.x + normal.x * h, end.y + normal.y * h)
        lineTo(end.x - normal.x * h, end.y - normal.y * h)
        close()
    }
    drawPath(head, color)
}

private fun formatDate(millis: Long): String =
    DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT).format(Date(millis))
