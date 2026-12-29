package com.asanseer.guard

import android.graphics.Color.TRANSPARENT
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

val Bg = Color(0xFF0C1016); val CardColor = Color(0xFF151C25); val Line = Color(0xFF2A3442); val Ink = Color(0xFFEEF1F4); val Muted = Color(0xFF95A1B2)
val Amber = Color(0xFFFFB020); val Bad = Color(0xFFFF6B60); val Good = Color(0xFF38D996)

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge(SystemBarStyle.dark(TRANSPARENT), SystemBarStyle.dark(TRANSPARENT))
        lifecycleScope.launch { repeatOnLifecycle(Lifecycle.State.STARTED) { while (true) { App.refresh(); delay(3000) } } }
        setContent {
            MaterialTheme(darkColorScheme(primary = Amber, onPrimary = Color(0xFF1A1200), background = Bg, onBackground = Ink, surface = Bg, onSurface = Ink, onSurfaceVariant = Muted,
                surfaceContainer = CardColor, surfaceContainerHigh = CardColor, surfaceContainerHighest = Line, outline = Color(0xFF66758A), outlineVariant = Line, error = Bad, secondaryContainer = Color(0xFF3A2C0C), onSecondaryContainer = Amber)) {
                Surface(Modifier.fillMaxSize()) { if (App.token.isEmpty()) SignIn() else Home() }
            }
        }
    }
    override fun onStart() { super.onStart(); if (App.alertsOn) AlertService.start(this) }
}

private enum class Tab(val label: String, val icon: Int) {
    Lift("Lift", R.drawable.ic_lift), Chat("Chat", R.drawable.ic_chat), Alerts("Alerts", R.drawable.ic_alerts), Usage("Usage", R.drawable.ic_usage), Settings("Settings", R.drawable.ic_settings)
}

@Composable
private fun Home() {
    var tab by rememberSaveable { mutableStateOf(Tab.Lift) }
    BackHandler(tab != Tab.Lift) { tab = Tab.Lift }
    Scaffold(
        topBar = {
            Row(Modifier.fillMaxWidth().statusBarsPadding().padding(16.dp, 12.dp), Arrangement.SpaceBetween, Alignment.CenterVertically) {
                Text("Asanseer Guard", fontSize = 20.sp, fontWeight = FontWeight.Bold)
                val live = App.reachable && App.lift?.online == true
                Text(if (!App.reachable) "No connection" else if (live) "Live" else "Lift offline", color = if (live) Good else Bad, fontSize = 14.sp, fontWeight = FontWeight.Medium)
            }
        },
        bottomBar = {
            NavigationBar(containerColor = CardColor) {
                Tab.entries.forEach { t ->
                    NavigationBarItem(tab == t, { tab = t }, { Icon(painterResource(t.icon), null) }, label = { Text(t.label, fontSize = 12.sp) },
                        colors = NavigationBarItemDefaults.colors(selectedIconColor = Amber, selectedTextColor = Amber, unselectedIconColor = Muted, unselectedTextColor = Muted))
                }
            }
        },
    ) { pad ->
        Box(Modifier.padding(pad).consumeWindowInsets(pad).imePadding().fillMaxSize(), Alignment.TopCenter) {
            val lift = App.lift
            Column(Modifier.widthIn(max = 600.dp).fillMaxSize()) {
                when {
                    lift == null -> Box(Modifier.fillMaxSize(), Alignment.Center) { if (App.reachable) CircularProgressIndicator() else Text("No connection. Trying again...", color = Muted) }
                    tab == Tab.Lift -> LiftScreen(lift)
                    tab == Tab.Chat -> ChatScreen()
                    tab == Tab.Alerts -> AlertsScreen(lift)
                    tab == Tab.Usage -> UsageScreen(lift.admin)
                    else -> SettingsScreen(lift)
                }
            }
        }
    }
}

@Composable
private fun SignIn() {
    var who by rememberSaveable { mutableStateOf("0") }
    var password by remember { mutableStateOf("") }
    var error by remember { mutableStateOf("") }
    var busy by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()
    fun go() {
        if (busy || password.isEmpty()) return
        busy = true; error = ""; App.signedOutWhy = ""
        scope.launch { try { App.signIn(who, password) } catch (e: Failure) { error = e.message!! }; busy = false }
    }
    Column(Modifier.fillMaxSize().safeDrawingPadding().verticalScroll(rememberScrollState()).padding(24.dp), Arrangement.Center, Alignment.CenterHorizontally) {
        Column(Modifier.widthIn(max = 420.dp).fillMaxWidth(), Arrangement.spacedBy(14.dp)) {
            Icon(painterResource(R.drawable.ic_lift), null, Modifier.size(56.dp), Amber)
            Text("Asanseer Guard", fontSize = 28.sp, fontWeight = FontWeight.Bold)
            Text("Who are you?", color = Muted)
            Choices(listOf("0" to "Ground", "1" to "First", "admin" to "Admin"), who) { who = it }
            OutlinedTextField(password, { password = it.take(100) }, Modifier.fillMaxWidth(), label = { Text("Password") }, singleLine = true, visualTransformation = PasswordVisualTransformation(),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password, imeAction = ImeAction.Go), keyboardActions = KeyboardActions { go() })
            val message = error.ifEmpty { App.signedOutWhy }
            if (message.isNotEmpty()) Text(message, color = Bad)
            Button({ go() }, Modifier.fillMaxWidth().height(52.dp), enabled = !busy && password.isNotEmpty()) { Text(if (busy) "Signing in..." else "Sign in", fontSize = 16.sp) }
        }
    }
}
