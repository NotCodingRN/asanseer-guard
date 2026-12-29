package com.asanseer.guard

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.IBinder
import android.os.PowerManager
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import org.json.JSONException
import org.json.JSONObject

private const val STATUS = "status"
private const val ALERTS = "alerts"
private const val EVERY_MS = 30_000L

private fun manager(c: Context) = c.getSystemService(NotificationManager::class.java)
private fun build(c: Context, channel: String, title: String, text: String) = NotificationCompat.Builder(c, channel)
    .setSmallIcon(R.drawable.ic_lift).setColor(0xFFFFB020.toInt()).setContentTitle(title).setContentText(text).setStyle(NotificationCompat.BigTextStyle().bigText(text))
    .setContentIntent(PendingIntent.getActivity(c, 0, Intent(c, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE))
private fun channels(c: Context) = manager(c).createNotificationChannels(listOf(
    NotificationChannel(ALERTS, "Lift alerts", NotificationManager.IMPORTANCE_HIGH).apply { enableVibration(true) },
    NotificationChannel(STATUS, "Alerts are running", NotificationManager.IMPORTANCE_LOW).apply { setShowBadge(false) }))

fun tellSignedOut(c: Context) {
    channels(c)
    manager(c).notify("signed-out", 0, build(c, ALERTS, "Asanseer Guard", "You were signed out. Sign in again to keep getting alerts.").setAutoCancel(true).build())
}

/** Asks for new alerts every 30 seconds while the app is closed.
 *  shortcut: polling keeps the phone's processor awake, move to Firebase push if battery use or the 30 s delay matters. */
class AlertService : Service() {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private var running = false
    private lateinit var lock: PowerManager.WakeLock

    override fun onBind(intent: Intent?): IBinder? = null
    override fun onCreate() {
        super.onCreate()
        channels(this)
        lock = getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "asanseer:alerts")
        lock.acquire()
    }
    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        ServiceCompat.startForeground(this, 1, status(true), ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
        if (App.token.isEmpty() || !App.alertsOn) { stopSelf(); return START_NOT_STICKY }
        if (!running) { running = true; scope.launch { watch() } }
        return START_STICKY
    }
    override fun onDestroy() { scope.cancel(); lock.release(); super.onDestroy() }

    private fun status(ok: Boolean): Notification = build(this, STATUS, if (ok) "Watching the lift" else "No connection", if (ok) "Alerts are on" else "Alerts cannot arrive until the internet is back")
        .setOngoing(true).setSilent(true).build()

    private suspend fun watch() {
        var failed = 0
        while (App.alertsOn && App.token.isNotEmpty()) {
            try {
                val all = JSONObject(App.call("/api/alerts")).getJSONArray("items").list { event(it as JSONObject) }
                App.unseen(all).forEach(::show)
                if (failed >= 3) manager(this).notify(1, status(true))
                failed = 0
            } catch (_: Failure) { if (++failed == 3) manager(this).notify(1, status(false)) }
            catch (_: JSONException) { failed++ }
            delay(EVERY_MS)
        }
        stopSelf()
    }
    private fun show(e: Event) {
        val w = describe(e)
        manager(this).notify(e.sk, 0, build(this, ALERTS, w.en, w.ar).setPriority(NotificationCompat.PRIORITY_HIGH).setDefaults(NotificationCompat.DEFAULT_ALL)
            .setCategory(if (w.urgent) NotificationCompat.CATEGORY_ALARM else NotificationCompat.CATEGORY_STATUS).setWhen(e.ts * 1000).setShowWhen(true).setAutoCancel(true).build())
    }

    companion object {
        fun start(c: Context) { try { c.startForegroundService(Intent(c, AlertService::class.java)) } catch (_: IllegalStateException) { } }   // not allowed now: starts when the app opens
        fun stop(c: Context) { c.stopService(Intent(c, AlertService::class.java)) }
    }
}

/** Alerts keep working after the phone restarts or the app updates. */
class StartReceiver : BroadcastReceiver() {
    override fun onReceive(c: Context, i: Intent) { if (App.alertsOn && App.token.isNotEmpty()) AlertService.start(c) }
}
