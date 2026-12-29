package com.asanseer.guard

import android.Manifest
import android.annotation.SuppressLint
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.PowerManager
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.IOException
import java.time.LocalDate
import java.time.ZoneId

// ---------- shared pieces ----------
@Composable
fun Page(content: @Composable ColumnScope.() -> Unit) = Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp, 4.dp, 16.dp, 24.dp), Arrangement.spacedBy(12.dp), content = content)

@Composable
fun Block(title: String? = null, border: Color = Line, fill: Color = CardColor, content: @Composable ColumnScope.() -> Unit) = Card(Modifier.fillMaxWidth(), RoundedCornerShape(14.dp), CardDefaults.cardColors(fill), border = BorderStroke(1.dp, border)) {
    Column(Modifier.padding(16.dp), Arrangement.spacedBy(10.dp)) {
        if (title != null) Text(title, fontWeight = FontWeight.Bold, fontSize = 17.sp)
        content()
    }
}

@Composable
fun Line2(name: String, value: String, color: Color) = Row(Modifier.fillMaxWidth(), Arrangement.SpaceBetween) { Text(name); Text(value, color = color) }

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun <T> Choices(options: List<Pair<T, String>>, selected: T, pick: (T) -> Unit) = FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
    options.forEach { (v, label) -> FilterChip(v == selected, { pick(v) }, { Text(label) }) }
}

@Composable
fun Second(text: String, enabled: Boolean = true, click: () -> Unit) = OutlinedButton(click, Modifier.fillMaxWidth(), enabled, colors = ButtonDefaults.outlinedButtonColors(contentColor = Ink)) { Text(text) }

@Composable
fun Note(text: String) { if (text.isNotEmpty()) Text(text, Modifier.semantics { liveRegion = LiveRegionMode.Polite }, color = Muted, fontSize = 14.sp) }

@Composable
fun Confirm(question: String, yes: String, close: () -> Unit, action: () -> Unit) = AlertDialog(close, { TextButton({ close(); action() }) { Text(yes) } },
    dismissButton = { TextButton(close) { Text("Cancel") } }, text = { Text(question) })

// ---------- lift ----------
@Composable
fun LiftScreen(d: Lift) = Page {
    val c = d.cabin; val live = d.online && App.reachable; val now = App.clock
    val scope = rememberCoroutineScope()
    d.activeAlert(now, live)?.let { e ->
        Block(border = Bad, fill = Color(0xFF2A1416)) {
            Text(describe(e).en, Modifier.semantics { liveRegion = LiveRegionMode.Assertive }, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            Text(describe(e).ar, Modifier.fillMaxWidth(), style = TextStyle(textDirection = TextDirection.Rtl, fontSize = 16.sp, color = Ink))
        }
    }
    if (!App.alertsOn) Block { AlertsSwitch("Get told when the emergency button is pressed, the cabin is stuck or a door is left open.") }
    Block {
        Row(horizontalArrangement = Arrangement.spacedBy(20.dp), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.background(Color(0xFF07090C), RoundedCornerShape(10.dp)).border(1.dp, Line, RoundedCornerShape(10.dp)).widthIn(min = 116.dp).padding(14.dp, 6.dp), Alignment.Center) {
                Text(if (c == null) "–" else if (c.floor == 0) "G" else if (c.floor < 0) "B${-c.floor}" else "${c.floor}", color = Amber, fontSize = 72.sp, fontWeight = FontWeight.Bold, fontFamily = FontFamily.Monospace)
            }
            Column {
                Text(if (c == null) "No data yet" else if (!live) "Last known position" else if (c.moving) "Moving" else if (c.between) "Between floors" else "Stopped", fontSize = 20.sp, fontWeight = FontWeight.Bold)
                if (c != null) Text(if (c.doorOpen) "Cabin door open" else "Cabin door closed", color = if (c.doorOpen) Bad else Good)
                Text(if (c == null) "Waiting for the device to connect" else "Updated " + ago(now - c.at, c.at), color = Muted, fontSize = 14.sp)
            }
        }
    }
    Block("Landing doors") {
        if (c == null || c.doors.isEmpty()) Text("No door units connected yet", color = Muted)
        else c.doors.sortedByDescending { it.first }.forEach { (f, o) ->
            Line2(floorName(f).replaceFirstChar { it.uppercase() } + if (!d.admin && d.me.id == "$f") " (yours)" else "", listOf("Closed", "Open", "Not reporting").getOrElse(o) { "Not reporting" }, listOf(Good, Bad, Muted).getOrElse(o) { Muted })
        }
    }
    Block("Maintenance") {
        val m = d.model
        if (m == null) Text("Starts learning after the first trip", color = Muted)
        else if (m.n < m.need) {
            Text("Learning what is normal", fontWeight = FontWeight.Bold)
            LinearProgressIndicator({ m.n / m.need.toFloat() }, Modifier.fillMaxWidth())
            Text("${m.n} of ${m.need} trips", color = Muted, fontSize = 14.sp)
        } else {
            Text(if (m.alert) "Book maintenance: ${why(m.why)}" else "Running normally", color = if (m.alert) Bad else Good, fontWeight = FontWeight.Bold)
            LinearProgressIndicator({ m.health / 100f }, Modifier.fillMaxWidth(), color = if (m.health <= 50) Bad else Good, trackColor = Line, drawStopIndicator = {})
            Text("Health ${m.health}%. Vibration ${m.now[0]} mg, normally ${m.normal[0]} mg. Jolts ${m.now[1]} mg, normally ${m.normal[1]} mg.", color = Muted, fontSize = 14.sp)
        }
        App.trips?.let { if (it.trips.isNotEmpty()) TripGraph(it) }
        if (d.admin && m != null) {
            var sure by remember { mutableStateOf(false) }; var note by remember { mutableStateOf("") }
            Second("Lift was repaired: learn again") { sure = true }
            Note(note)
            if (sure) Confirm("Forget what is normal and learn again from the next trips?", "Learn again", { sure = false }) {
                scope.launch { note = try { App.call("/api/retrain", JSONObject()); App.refresh(); "" } catch (e: Failure) { e.message!! } }
            }
        }
    }
    if (d.admin) Block("System") {
        Line2("Lift monitor", if (live) "Online" else "Offline", if (live) Good else Bad)
        Line2("Motion sensor", if (c?.motionSensor == true) "Working" else "Not answering", if (c?.motionSensor == true) Good else Bad)
        Line2("SMS backup", when (c?.sim) { 1 -> "Ready"; 0 -> "No mobile network"; else -> "Not answering" }, if (c?.sim == 1) Good else Bad)
    }
}

// ---------- chat ----------
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun ChatScreen() = Column(Modifier.fillMaxSize().padding(horizontal = 16.dp)) {
    val scope = rememberCoroutineScope(); val list = rememberLazyListState()
    var text by remember { mutableStateOf("") }
    val busy = App.chat.lastOrNull()?.text == "..."
    val send = { t: String -> if (t.isNotBlank() && !busy) { text = ""; scope.launch { App.ask(t.trim()) } } }
    LaunchedEffect(App.chat.size, App.chat.lastOrNull()) { list.animateScrollToItem(App.chat.size) }
    Text("Asanseer answers from the live sensors and can be wrong. Emergency: use the button in the cabin, or call 180 (rescue) or 123 (ambulance).", color = Muted, fontSize = 13.sp)
    LazyColumn(Modifier.weight(1f).fillMaxWidth(), list, PaddingValues(vertical = 12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        items(App.chat) { b ->
            Box(Modifier.fillMaxWidth(), if (b.mine) Alignment.CenterEnd else Alignment.CenterStart) {
                Text(b.text, Modifier.widthIn(max = 310.dp).background(if (b.mine) Amber else CardColor, RoundedCornerShape(14.dp)).border(1.dp, if (b.mine) Amber else Line, RoundedCornerShape(14.dp)).padding(14.dp, 10.dp),
                    style = TextStyle(textDirection = TextDirection.Content, fontSize = 16.sp, lineHeight = 23.sp, color = if (b.mine) Color(0xFF1A1200) else if (b.bad) Bad else Ink))
            }
        }
        item {
            if (App.chat.size == 1) FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                listOf("إنت فين دلوقتي؟", "محتاج صيانة؟", "Is any door open?", "What happened today?").forEach { q -> SuggestionChip({ send(q) }, { Text(q) }) }
            }
        }
    }
    Row(Modifier.fillMaxWidth().padding(bottom = 10.dp), Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
        OutlinedTextField(text, { text = it.take(300) }, Modifier.weight(1f), placeholder = { Text("Ask Asanseer / اسأل الأسانسير", maxLines = 1) }, maxLines = 4, textStyle = TextStyle(textDirection = TextDirection.Content, fontSize = 16.sp),
            keyboardOptions = KeyboardOptions(imeAction = ImeAction.Send), keyboardActions = KeyboardActions { send(text) })
        Button({ send(text) }, Modifier.height(54.dp), enabled = text.isNotBlank() && !busy) { Text("Send") }
    }
}

// ---------- alerts ----------
@Composable
fun AlertsScreen(d: Lift) = Page {
    Block("Alerts and events") {
        if (d.events.isEmpty()) Text("Nothing has happened yet", color = Muted)
        d.events.forEachIndexed { i, e ->
            if (i > 0) HorizontalDivider(color = Line)
            val w = describe(e)
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Column(Modifier.weight(1f)) {
                    Text(w.en, color = if (w.urgent) Bad else Ink)
                    if (w.ar.isNotEmpty()) Text(w.ar, Modifier.fillMaxWidth(), style = TextStyle(textDirection = TextDirection.Rtl, color = Muted, fontSize = 14.sp))
                }
                Text(ago(App.clock - e.ts, e.ts), color = Muted, fontSize = 13.sp)
            }
        }
    }
}

// ---------- usage ----------
@Composable
fun UsageScreen(admin: Boolean) = Page {
    var days by remember { mutableIntStateOf(30) }
    var items by remember { mutableStateOf<List<JSONObject>?>(null) }
    var error by remember { mutableStateOf("") }
    LaunchedEffect(days) {
        items = null
        try { items = JSONObject(App.call("/api/stats?days=$days")).getJSONArray("items").list { it as JSONObject }; error = "" } catch (e: Failure) { error = e.message!! }
    }
    Choices(listOf(7 to "7 days", 30 to "30 days", 90 to "90 days"), days) { days = it }
    if (error.isNotEmpty()) Text(error, color = Bad)
    items?.let { all ->
        fun sum(k: String) = all.sumOf { it.optInt(k) }
        val trips = sum("trips"); val hours = (0..23).map { sum("h$it") }
        val today = LocalDate.now(ZoneId.of("Africa/Cairo")); val dates = (days - 1 downTo 0).map { today.minusDays(it.toLong()).toString() }
        val perDay = all.associate { it.getString("sk").removePrefix("day#") to it.optInt("trips") }
        Block {
            Row(Modifier.fillMaxWidth(), Arrangement.SpaceBetween) {
                listOf("$trips" to "trips", "${if (trips > 0) Math.round(sum("secs") / trips.toFloat()) else 0} s" to "average trip", (if (trips > 0) "%02d:00".format(hours.indexOf(hours.max())) else "–") to "busiest hour").forEach { (n, what) ->
                    Column { Text(n, fontSize = 24.sp, fontWeight = FontWeight.Bold); Text(what, color = Muted, fontSize = 14.sp) }
                }
            }
        }
        Block("Trips per day") { Bars(dates.map { perDay[it] ?: 0 }, "Trips per day", listOf(dates.first(), dates.last())) }
        Block("Busiest hours") { Bars(hours, "Trips per hour of the day", listOf("00:00", "06:00", "12:00", "18:00", "23:00")) }
        Block("Trips to each floor") {
            val floors = all.flatMap { it.keys().asSequence().filter { k -> Regex("f-?\\d+").matches(k) }.toList() }.distinct().map { it.drop(1).toInt() to sum(it) }.sortedByDescending { it.first }
            if (floors.isEmpty()) Text("No trips in this period", color = Muted)
            floors.forEach { (f, n) ->
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(shortFloor(f), Modifier.width(64.dp))
                    Box(Modifier.weight(1f)) { Box(Modifier.fillMaxWidth(n / floors.maxOf { it.second }.coerceAtLeast(1).toFloat()).height(16.dp).background(Amber, RoundedCornerShape(4.dp))) }
                    Text("$n", Modifier.padding(start = 10.dp))
                }
            }
        }
    }
    if (admin) {
        val context = LocalContext.current; val scope = rememberCoroutineScope(); var note by remember { mutableStateOf("") }
        val save = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/csv")) { uri ->
            if (uri != null) scope.launch {
                note = try {
                    val csv = App.call("/api/export.csv?days=$days")
                    withContext(Dispatchers.IO) { context.contentResolver.openOutputStream(uri, "wt")?.use { it.write(csv.toByteArray()) } ?: throw IOException() }
                    "Saved."
                } catch (e: Failure) { e.message!! } catch (_: IOException) { "The file could not be saved." }
            }
        }
        Second("Export as CSV") { save.launch("asanseer-usage.csv") }
        Note(note)
    }
}

// ---------- settings ----------
@SuppressLint("BatteryLife")
@Composable
fun AlertsSwitch(what: String) {
    val context = LocalContext.current
    var note by remember { mutableStateOf("") }
    val turnOn = {
        App.setAlerts(true); note = ""
        if (!context.getSystemService(PowerManager::class.java).isIgnoringBatteryOptimizations(context.packageName))
            try { context.startActivity(Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:" + context.packageName))) } catch (_: Exception) { }   // some phones have no such screen
    }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> if (ok) turnOn() else note = "Allow notifications for Asanseer Guard in your phone settings, then try again." }
    val change = { on: Boolean ->
        if (!on) App.setAlerts(false)
        else if (Build.VERSION.SDK_INT >= 33 && context.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) ask.launch(Manifest.permission.POST_NOTIFICATIONS)
        else turnOn()
    }
    Row(Modifier.toggleable(App.alertsOn, role = Role.Switch, onValueChange = change), Arrangement.spacedBy(12.dp), Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) { Text("Phone alerts", fontWeight = FontWeight.Bold, fontSize = 17.sp); Text(what, color = Muted, fontSize = 14.sp) }
        Switch(App.alertsOn, null)
    }
    Note(note)
}

@Composable
private fun Field(value: String, label: String, secret: Boolean = false, phone: Boolean = false, change: (String) -> Unit) = OutlinedTextField(value, change, Modifier.fillMaxWidth(), label = { Text(label) }, singleLine = true,
    visualTransformation = if (secret) PasswordVisualTransformation() else androidx.compose.ui.text.input.VisualTransformation.None,
    keyboardOptions = KeyboardOptions(keyboardType = if (secret) KeyboardType.Password else if (phone) KeyboardType.Phone else KeyboardType.Text))

private const val SAVED = "Saved. The lift monitor gets the new number as soon as it is online."
private fun local(phone: String) = phone.replace(Regex("^\\+20"), "0")

@Composable
fun SettingsScreen(d: Lift) = Page {
    val scope = rememberCoroutineScope()
    Block(if (d.admin) "Your details (admin)" else "Your details") {
        var name by remember { mutableStateOf(d.me.name) }; var phone by remember { mutableStateOf(local(d.me.phone)) }; var note by remember { mutableStateOf("") }
        Field(name, "Name") { name = it.take(40) }
        Field(phone, "Phone number for SMS alerts", phone = true) { phone = it }
        Button({ scope.launch { note = try { App.call("/api/profile", JSONObject().put("name", name).put("phone", phone)); SAVED } catch (e: Failure) { e.message!! } } }, Modifier.fillMaxWidth()) { Text("Save") }
        Note(note)
    }
    Block { AlertsSwitch(if (d.admin) "Every alert, including when the lift needs maintenance." else "Emergencies, a stuck cabin, and a door left open on your floor.") }
    if (d.admin) {
        Block("Residents") { d.people.filter { it.id != "admin" }.forEach { p -> key(p.id) { Resident(p) } } }
        FloorPositions(d)
    }
    Block("Change password") {
        var old by remember { mutableStateOf("") }; var new by remember { mutableStateOf("") }; var note by remember { mutableStateOf("") }
        Field(old, "Current password", secret = true) { old = it }
        Field(new, "New password (8 characters or more)", secret = true) { new = it.take(100) }
        Second("Change password", old.isNotEmpty() && new.length >= 8) {
            scope.launch {
                App.switching = true
                note = try {
                    App.save(JSONObject(App.call("/api/password", JSONObject().put("current", old).put("password", new))).getString("token"))
                    old = ""; new = ""; "Password changed. Other phones were signed out."
                } catch (e: Failure) { e.message!! } finally { App.switching = false }
            }
        }
        Note(note)
    }
    Second("Sign out") { App.signOut() }
    Text("Version ${BuildConfig.VERSION_NAME}", color = Muted, fontSize = 13.sp)
}

@Composable
private fun Resident(p: Person) {
    val scope = rememberCoroutineScope()
    var open by remember { mutableStateOf(false) }; var name by remember { mutableStateOf(p.name) }; var phone by remember { mutableStateOf(local(p.phone)) }
    var password by remember { mutableStateOf("") }; var note by remember { mutableStateOf("") }
    Row(Modifier.fillMaxWidth().clickable { open = !open }.padding(vertical = 8.dp), Arrangement.SpaceBetween) { Text(p.name); Text(shortFloor(p.id.toInt()) + if (open) "  ▴" else "  ▾", color = Muted) }
    if (!open) return
    Field(name, "Name") { name = it.take(40) }
    Field(phone, "Phone number for SMS alerts", phone = true) { phone = it }
    Field(password, "New password (leave empty to keep)", secret = true) { password = it.take(100) }
    Button({
        scope.launch {
            note = try {
                App.call("/api/profile", JSONObject().put("id", p.id).put("name", name).put("phone", phone))
                if (password.isEmpty()) SAVED
                else { App.call("/api/password", JSONObject().put("id", p.id).put("password", password)); password = ""; "Saved. They need to sign in with the new password." }
            } catch (e: Failure) { e.message!! }
        }
    }, Modifier.fillMaxWidth(), enabled = password.isEmpty() || password.length >= 8) { Text("Save ${shortFloor(p.id.toInt()).lowercase()}") }
    Note(note)
}

@Composable
private fun FloorPositions(d: Lift) = Block("Floor positions") {
    val scope = rememberCoroutineScope()
    var note by remember { mutableStateOf("") }; var replace by remember { mutableStateOf<Int?>(null) }; var clear by remember { mutableStateOf(false) }
    fun send(c: String, ok: String) { scope.launch { note = try { App.call("/api/cmd", JSONObject().put("c", c)); ok } catch (e: Failure) { e.message!! } } }
    fun record(f: Int) = send("S$f", "Sent. \"Recorded ${floorName(f)}\" appears under Alerts when it is done.")
    Text("Saved: ${d.floors.joinToString().ifEmpty { "none" }}. Stop the cabin at a floor, wait 5 seconds, then record it.", color = Muted, fontSize = 14.sp)
    listOf(0, 1).forEach { f ->
        Second("Record ${floorName(f)}") { if (!d.online || !App.reachable) note = "The lift monitor is offline." else if (f in d.floors) replace = f else record(f) }
    }
    Second("Delete saved floors") { if (!d.online || !App.reachable) note = "The lift monitor is offline." else clear = true }
    Note(note)
    replace?.let { f -> Confirm("The ${floorName(f)} is already saved. Replace it with this position?", "Replace", { replace = null }) { record(f) } }
    if (clear) Confirm("Delete all saved floors? You will need to record them again.", "Delete", { clear = false }) { send("X", "Sent.") }
}
