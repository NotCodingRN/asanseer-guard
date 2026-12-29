package com.asanseer.guard

import android.app.Application
import android.content.Context
import android.content.SharedPreferences
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter

class Failure(message: String) : Exception(message)

data class Person(val id: String, val name: String, val phone: String)
data class Event(val sk: String, val e: String, val ts: Long, val floor: Int, val why: String)
data class Model(val n: Int, val need: Int, val health: Int, val alert: Boolean, val why: String, val normal: List<Double>, val now: List<Double>)
data class Cabin(val at: Long, val floor: Int, val between: Boolean, val moving: Boolean, val doorOpen: Boolean, val motionSensor: Boolean, val sim: Int, val doors: List<Pair<Int, Int>>)
data class Lift(val me: Person, val admin: Boolean, val people: List<Person>, val now: Long, val online: Boolean, val cabin: Cabin?, val model: Model?, val floors: List<Int>, val events: List<Event>)
data class Trip(val ts: Long, val to: Int, val x: List<Double>)
data class Trips(val trips: List<Trip>, val range: List<List<Double>>?)
data class Bubble(val text: String, val mine: Boolean = false, val bad: Boolean = false)

fun <T> JSONArray.list(f: (Any) -> T) = (0 until length()).map { f(get(it)) }
private fun JSONArray.numbers() = list { (it as Number).toDouble() }
private fun person(o: JSONObject) = Person(o.getString("id"), o.getString("name"), o.optString("phone"))
fun event(o: JSONObject) = Event(o.optString("sk"), o.getString("e"), o.getLong("ts"), o.optInt("floor"), o.optString("why"))

private fun parseLift(text: String): Lift {
    val o = JSONObject(text)
    val s = o.optJSONObject("state")
    val m = o.optJSONObject("model")
    return Lift(person(o.getJSONObject("me")), o.getJSONObject("me").getBoolean("admin"), o.getJSONArray("people").list { person(it as JSONObject) },
        o.getLong("now"), o.getBoolean("online"),
        s?.let { Cabin(it.getLong("at"), it.optInt("floor"), it.optInt("between") == 1, it.optInt("moving") == 1, it.optInt("door") == 1, it.optInt("mpu") == 1, it.optInt("sim", -1),
            (it.optJSONArray("doors") ?: JSONArray()).list { d -> (d as JSONArray).getInt(0) to d.getInt(1) }) },
        m?.let { Model(it.getInt("n"), it.getInt("need"), it.getInt("health"), it.getBoolean("alert"), it.optString("why"), it.getJSONArray("normal").numbers(), it.getJSONArray("now").numbers()) },
        o.getJSONArray("floors").list { (it as Number).toInt() }, o.getJSONArray("events").list { event(it as JSONObject) })
}
private fun parseTrips(text: String): Trips {
    val o = JSONObject(text)
    return Trips(o.getJSONArray("trips").list { (it as JSONObject).run { Trip(getLong("ts"), getInt("to"), getJSONArray("x").numbers()) } },
        o.optJSONArray("range")?.list { (it as JSONArray).numbers() })
}

/** Everything the screens and the alert service share. */
object App {
    private lateinit var prefs: SharedPreferences
    lateinit var context: Context
    var token by mutableStateOf(""); private set
    var lift by mutableStateOf<Lift?>(null); private set
    var trips by mutableStateOf<Trips?>(null); private set
    var reachable by mutableStateOf(true); private set        // false = showing the last saved data
    var clock by mutableLongStateOf(0L); private set          // server time, so a wrong phone clock does not matter
    var alertsOn by mutableStateOf(false); private set
    val chat = mutableStateListOf<Bubble>()
    val turns = mutableListOf<Pair<String, String>>()
    private var receivedAt = 0L
    private var tripsFor = -1
    var switching = false                                     // own password is changing: the old token is about to stop working

    fun start(c: Context) {
        context = c
        prefs = c.getSharedPreferences("asanseer", Context.MODE_PRIVATE)
        token = prefs.getString("token", "")!!
        alertsOn = prefs.getBoolean("alerts", false)
        receivedAt = prefs.getLong("receivedAt", 0)
        try {
            prefs.getString("lift", null)?.let { lift = parseLift(it); reachable = false }
            prefs.getString("trips", null)?.let { trips = parseTrips(it) }
        } catch (_: JSONException) { }                        // saved by another version: the next refresh replaces it
        tickClock()
        greet()
    }
    private fun seconds() = System.currentTimeMillis() / 1000
    private fun tickClock() { clock = (lift?.now ?: seconds()) + if (receivedAt > 0) (seconds() - receivedAt).coerceAtLeast(0) else 0 }
    private fun greet() { chat.clear(); turns.clear(); chat += Bubble("أهلاً، أنا الأسانسير! اسألني أنا فين أو أخباري إيه.\nHi, I am your elevator. Ask me where I am or how I am doing.") }

    suspend fun call(path: String, body: JSONObject? = null): String {
        val used = token
        val (code, text) = withContext(Dispatchers.IO) {
            try {
                val c = URL(BuildConfig.SERVER + path).openConnection() as HttpURLConnection
                c.connectTimeout = 10_000; c.readTimeout = 20_000
                if (used.isNotEmpty()) c.setRequestProperty("Authorization", "Bearer $used")
                if (body != null) {
                    c.requestMethod = "POST"; c.doOutput = true; c.setRequestProperty("Content-Type", "application/json")
                    c.outputStream.use { it.write(body.toString().toByteArray()) }
                }
                val code = c.responseCode
                code to ((if (code < 400) c.inputStream else c.errorStream)?.use { it.readBytes().decodeToString() } ?: "")
            } catch (_: IOException) { throw Failure("No connection. Check your internet and try again.") }
        }
        if (code < 400) return text
        if (code == 401 && path != "/api/login" && used == token && !switching) signOut("Please sign in again")
        val error = try { JSONObject(text).optString("error") } catch (_: JSONException) { "" }
        throw Failure(error.ifEmpty { "Something went wrong, try again" })
    }

    suspend fun signIn(id: String, password: String) {
        save(JSONObject(call("/api/login", JSONObject().put("id", id).put("password", password))).getString("token"))
        refresh()
    }
    fun save(newToken: String) { token = newToken; prefs.edit().putString("token", newToken).apply() }
    var signedOutWhy by mutableStateOf("")
    fun signOut(why: String = "") {
        if (alertsOn && why.isNotEmpty()) tellSignedOut(context)
        signedOutWhy = why
        prefs.edit().clear().apply()
        token = ""; lift = null; trips = null; tripsFor = -1; receivedAt = 0; reachable = true; alertsOn = false
        greet()
        AlertService.stop(context)
    }
    fun setAlerts(on: Boolean) {
        alertsOn = on
        prefs.edit().putBoolean("alerts", on).remove("seen").apply()
        if (on) AlertService.start(context) else AlertService.stop(context)
    }
    /** The alerts not shown before. The first call after turning alerts on only remembers the old ones. */
    fun unseen(all: List<Event>): List<Event> {
        val seen = prefs.getStringSet("seen", null)
        prefs.edit().putStringSet("seen", all.map { it.sk }.toSet()).apply()
        return if (seen == null) emptyList() else all.filter { it.sk !in seen }
    }

    suspend fun refresh() {
        val used = token
        if (used.isEmpty()) return
        try {
            val text = call("/api/state")
            if (used != token) return
            lift = parseLift(text); reachable = true; receivedAt = seconds()
            prefs.edit().putString("lift", text).putLong("receivedAt", receivedAt).apply()
            val n = lift?.model?.n ?: 0
            if (n != tripsFor) {
                val t = call("/api/trips")
                if (used != token) return
                trips = parseTrips(t); tripsFor = n
                prefs.edit().putString("trips", t).apply()
            }
        } catch (_: Failure) { reachable = false }
        tickClock()
    }

    suspend fun ask(text: String) {
        chat += Bubble(text, mine = true); chat += Bubble("...")
        val used = token
        val before = JSONArray(turns.takeLast(3).map { JSONArray(listOf(it.first, it.second)) })
        val answer = try {
            val reply = JSONObject(call("/api/chat", JSONObject().put("text", text).put("before", before))).getString("reply")
            turns += text to reply
            Bubble(reply)
        } catch (e: Failure) { Bubble(e.message!!, bad = true) }
        if (used == token && chat.size > 1) chat[chat.lastIndex] = answer
    }
}

class GuardApp : Application() {
    override fun onCreate() { super.onCreate(); App.start(this) }
}

// ---------- words ----------
fun floorName(f: Int) = when { f == 0 -> "ground floor"; f == 1 -> "first floor"; f < 0 -> "basement ${-f}"; else -> "floor $f" }
fun shortFloor(f: Int) = when { f == 0 -> "Ground"; f == 1 -> "First"; else -> "$f" }
private fun floorAr(f: Int) = when { f == 0 -> "الدور الأرضي"; f == 1 -> "الدور الأول"; f < 0 -> "البدروم ${-f}"; else -> "الدور $f" }
fun why(w: String) = when (w) { "jolts" -> "stronger jolts than normal"; "slow" -> "trips are slower than normal"; else -> "more vibration than normal" }

data class Words(val en: String, val ar: String, val urgent: Boolean = false)
fun describe(e: Event): Words {
    val en = floorName(e.floor); val ar = floorAr(e.floor)
    return when (e.e) {
        "sos" -> Words("Emergency button pressed near $en", "حد داس زرار الطوارئ، الأسانسير جنب $ar", true)
        "stuck" -> Words("Cabin stuck between floors near $en", "الأسانسير واقف بين دورين جنب $ar", true)
        "shaft_open" -> Words("Danger: door open without the cabin on $en", "خطر: الباب مفتوح والأسانسير مش موجود في $ar", true)
        "door_open" -> Words("Door left open on $en", "باب الأسانسير مفتوح في $ar، اقفله لو سمحت", true)
        "door_closed" -> Words("Door closed on $en", "الباب اتقفل في $ar")
        "maint" -> Words("Book maintenance: ${why(e.why)}", "الاهتزاز أعلى من الطبيعي، محتاج صيانة")
        "offline" -> Words("Lift monitor went offline", "جهاز المتابعة فصل")
        "sensor_lost" -> Words("Cabin sensors stopped answering", "حساسات الكابينة وقفت")
        "sensor_back" -> Words("Cabin sensors are back", "حساسات الكابينة رجعت")
        "door_lost" -> Words("Door unit not reporting on $en", "حساس الباب فصل في $ar")
        "floor_set" -> Words("Recorded $en", "اتسجل $ar")
        "floors_cleared" -> Words("All floors deleted", "اتمسحت كل الأدوار")
        else -> Words(e.e, "")
    }
}
/** The newest alert that has not ended since. */
fun Lift.activeAlert(now: Long, live: Boolean): Event? = events.firstOrNull { e ->
    val age = now - e.ts
    describe(e).urgent && age <= 3600 &&
        !(e.e in listOf("door_open", "shaft_open") && events.any { it.e == "door_closed" && it.floor == e.floor && it.ts >= e.ts }) &&
        !(e.e == "stuck" && live && cabin != null && (!cabin.between || cabin.moving)) &&
        !(e.e == "sos" && age > 900)
}
private val WHEN = DateTimeFormatter.ofPattern("d MMM, HH:mm", java.util.Locale.UK)
fun at(ts: Long): String = Instant.ofEpochSecond(ts).atZone(ZoneId.systemDefault()).format(WHEN)
fun ago(s: Long, ts: Long) = when { s < 60 -> "just now"; s < 3600 -> "${s / 60} min ago"; s < 86400 -> "${s / 3600} h ago"; else -> at(ts) }
