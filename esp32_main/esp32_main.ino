// Asanseer Guard - main ESP32.
// STM32 (Serial2, D32/D33) + landing door units (ESP-NOW) -> AWS IoT Core, SMS through the SIM800L, and its own dashboard.
// Dashboard without internet: join Wi-Fi "AsanseerGuard", open http://192.168.4.1
// SMS: emergencies only. The button always sends one, a stuck cabin only when the cloud cannot be reached.
// The SIM800L is checked once at start-up, then left alone until an emergency.
// Everything is optional except the STM32: no aws_certs.h = no cloud, SIM800L silent = no SMS, no router = hotspot only.
// Libraries: PubSubClient. Files next to this one: secrets.h (copy secrets.example.h) and aws_certs.h (made by aws/deploy.mjs).
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <WebServer.h>
#include <PubSubClient.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <time.h>
#include <Preferences.h>
#include "secrets.h"
#if __has_include("aws_certs.h")
#include "aws_certs.h"            // AWS_HOST, SITE, AWS_CA, AWS_CERT, AWS_KEY
#define HAS_CLOUD 1
#else
#define HAS_CLOUD 0
#endif

const char* AP_SSID = "AsanseerGuard";
const uint32_t DOOR_ALERT_S = 10;       // landing door open this long = alert (real product: 60)
const uint32_t SHAFT_S = 3;             // landing door open while the cabin is elsewhere this long = danger
const int LAST_FLOOR = 1;                // same as in stm32_node: a cabin reading above this is ignored for the danger alert
const uint32_t DOOR_LOST_S = 20;        // door units report every 5 s
const uint32_t TELE_EVERY_S = 10;       // cloud telemetry when nothing changes
const uint32_t SMS_GAP_S = 60;          // at most one SMS of each kind per minute

struct Text { char s[320]; };
struct Door { int floor; bool open, lost, alerted, shaft; unsigned long seen, openedAt, elsewhereAt; };
struct Sms { char s[140]; bool call; char to[4][18]; };       // up to 4 receivers
struct __attribute__((packed)) DoorMsg { uint32_t magic; int8_t floor; uint8_t open; };   // same in door_unit
const uint32_t MAGIC = 0xA56D0001;
QueueHandle_t eventQ, teleQ, cmdQ, smsQ, doorQ, noteQ;   // the slow jobs (TLS, SMS) run in their own tasks

WebServer web(80);
volatile bool cloudUp = false;
volatile int simReg = -1, simMv = 0, simCsq = 0;         // simReg: -1 module silent, 0 no network, 1 ready

// ---------- small helpers ----------
const int LOGN = 30;
String logLines[LOGN];
int logHead = 0, logCount = 0;
void out(const String &line) {          // main loop only; other tasks use note()
  Serial.println(line);
  logLines[logHead] = String(millis() / 1000) + "s  " + line;
  logHead = (logHead + 1) % LOGN;
  if (logCount < LOGN) logCount++;
}
void note(const char *s) { Text t; strlcpy(t.s, s, sizeof t.s); xQueueSend(noteQ, &t, 0); }

long field(const String &s, const char *key, long missing = -1) {
  int i = s.indexOf(String("\"") + key + "\":");
  return i < 0 ? missing : s.substring(i + strlen(key) + 3).toInt();
}
String text(const String &s, const char *key) {
  int i = s.indexOf(String("\"") + key + "\":\"");
  if (i < 0) return "";
  i += strlen(key) + 4;
  return s.substring(i, s.indexOf('"', i));
}
String stamped(String json) {           // add the time, so events buffered offline keep their real time
  time_t now = time(nullptr);
  if (now > 1700000000) json = json.substring(0, json.length() - 1) + ",\"ts\":" + String((uint32_t)now) + "}";
  return json;
}

// ---------- who gets the SMS ----------
// The app sends "P|0=+20...|1=+20...|A=+20..." (floors and house admin); it is kept in flash for when the internet is down.
Preferences prefs;
String phones;
void queueSms(const String &msg, bool urgent) {      // to every saved number
  Sms m = {}; int n = 0;
  strlcpy(m.s, msg.c_str(), sizeof m.s); m.call = urgent;
  for (int a = phones.indexOf('|'); a >= 0 && n < 4;) {
    int b = phones.indexOf('|', a + 1), eq = phones.indexOf('=', a);
    String number = phones.substring(eq + 1, b < 0 ? phones.length() : b);
    strlcpy(m.to[n++], number.c_str(), sizeof m.to[0]);
    a = b;
  }
  if (!n) { out("no phone number for this SMS"); return; }
  if (urgent) xQueueSendToFront(smsQ, &m, 0); else xQueueSend(smsQ, &m, 0);
}
void savePhones(const String &p) {
  for (unsigned i = 1; i < p.length(); i++) if (!isDigit(p[i]) && !strchr("|=+A-", p[i])) return;
  if (p == phones) return;
  phones = p; prefs.putString("phones", p); out("phone numbers updated from the app");
}

// ---------- cabin and doors ----------
String lastTele, floorsJson = "{}", buf;
unsigned long lastLine = 0;
bool stmLost = false;
Door doors[12];
int doorCount = 0;

bool stmFresh() { return lastTele.length() && millis() - lastLine < 3000; }

String doorsJson() {                    // [[floor, 0 closed / 1 open / 2 not reporting], ...]
  String j = "[";
  for (int i = 0; i < doorCount; i++)
    j += String(i ? ",[" : "[") + doors[i].floor + "," + (doors[i].lost ? 2 : doors[i].open ? 1 : 0) + "]";
  return j + "]";
}

void raise(const String &json) {        // send an event to the cloud, the log and (if needed) SMS
  String e = text(json, "e");
  long f = field(json, "floor", 0);
  Text t; strlcpy(t.s, stamped(json).c_str(), sizeof t.s);
  if (!uxQueueSpacesAvailable(eventQ)) { Text old; xQueueReceive(eventQ, &old, 0); }   // offline for long: drop the oldest
  xQueueSend(eventQ, &t, 0);
  out(">>> " + json);

  const char *names[] = {"sos", "stuck"};
  static unsigned long sentAt[2] = {};
  for (int i = 0; i < 2; i++) {
    if (e != names[i]) continue;
    if (i > 0 && cloudUp) return;       // the app gets it; SMS is the backup
    if (sentAt[i] && millis() - sentAt[i] < SMS_GAP_S * 1000) return;
    sentAt[i] = millis() | 1;
    const char *what[] = {"EMERGENCY button pressed, cabin near floor", "Cabin STUCK between floors, near floor"};
    queueSms(String("Asanseer Guard: ") + what[i] + " " + f, i == 0);
  }
}

void fromStm(const String &s) {
  if (!s.startsWith("{") || !s.endsWith("}")) { if (s.length()) out(s); return; }   // e.g. "BMP180 not found"
  String t = text(s, "t");
  if (t == "tele") {
    lastLine = millis();
    if (stmLost) { stmLost = false; raise("{\"t\":\"evt\",\"e\":\"sensor_back\"}"); }
    lastTele = s;
  }
  else if (t == "floors") {
    floorsJson = s;
    Text x; strlcpy(x.s, s.c_str(), sizeof x.s); xQueueSend(eventQ, &x, 0);
  } else if (t == "evt") raise(s);
}

void onDoorPacket(const esp_now_recv_info_t*, const uint8_t *data, int len) {   // runs in the Wi-Fi task
  DoorMsg m;
  if (len != sizeof m) return;
  memcpy(&m, data, sizeof m);
  if (m.magic == MAGIC && m.floor >= -99 && m.floor <= 99) xQueueSend(doorQ, &m, 0);
}

String doorEvent(const char *e, const Door &d) {
  return String("{\"t\":\"evt\",\"e\":\"") + e + "\",\"floor\":" + d.floor + ",\"open_s\":" + (d.open ? (millis() - d.openedAt) / 1000 : 0) + ",\"landing\":1}";
}

void checkDoors() {
  DoorMsg m;
  while (xQueueReceive(doorQ, &m, 0)) {
    int i = 0;
    while (i < doorCount && doors[i].floor != m.floor) i++;
    if (i == doorCount) {
      if (doorCount == 12) continue;
      doors[doorCount++] = {m.floor};
      out(String("landing door unit found: floor ") + m.floor);
    }
    Door &d = doors[i];
    if (d.lost) out(String("landing door unit back: floor ") + d.floor);
    d.seen = millis(); d.lost = false;
    if (m.open && !d.open) { d.openedAt = millis(); d.elsewhereAt = 0; }
    if (!m.open && d.open) {
      if (d.alerted || d.shaft) raise(doorEvent("door_closed", d));
      d.alerted = d.shaft = false;
    }
    d.open = m.open;
  }
  bool here = stmFresh();
  long cabin = field(lastTele, "floor");
  bool away = field(lastTele, "between") == 1 || field(lastTele, "moving") == 1;
  for (int i = 0; i < doorCount; i++) {
    Door &d = doors[i];
    if (!d.lost && millis() - d.seen > DOOR_LOST_S * 1000) { d.lost = true; raise(doorEvent("door_lost", d)); }
    if (!d.open || d.lost) continue;
    if (here && cabin <= LAST_FLOOR && (away || cabin != d.floor)) {
      if (!d.elsewhereAt) d.elsewhereAt = millis() | 1;
      if (!d.shaft && millis() - d.elsewhereAt >= SHAFT_S * 1000) { d.shaft = true; raise(doorEvent("shaft_open", d)); }
    } else d.elsewhereAt = 0;
    if (!d.alerted && !d.shaft && millis() - d.openedAt >= DOOR_ALERT_S * 1000) { d.alerted = true; raise(doorEvent("door_open", d)); }
  }
}

void sendTele() {                       // to the cloud: at once when something changes, else every TELE_EVERY_S
  if (!stmFresh()) return;
  static String lastKey; static unsigned long at = 0;
  String key = String(field(lastTele, "floor")) + "/" + field(lastTele, "between") + field(lastTele, "door") + field(lastTele, "moving") + doorsJson();
  if (key == lastKey && millis() - at < TELE_EVERY_S * 1000) return;
  lastKey = key; at = millis();
  String j = lastTele.substring(0, lastTele.length() - 1) + ",\"doors\":" + doorsJson() + ",\"sim\":" + String((int)simReg) + "}";
  Text t; strlcpy(t.s, stamped(j).c_str(), sizeof t.s);
  xQueueOverwrite(teleQ, &t);
}

bool validCmd(const String &c) {        // S<-99..99>, L or X
  if (c == "L" || c == "X") return true;
  if (!c.startsWith("S")) return false;
  unsigned i = c.startsWith("S-") ? 2 : 1;
  if (c.length() <= i || c.length() > i + 2) return false;
  for (; i < c.length(); i++) if (!isDigit(c[i])) return false;
  return true;
}

// ---------- cloud task ----------
#if HAS_CLOUD
WiFiClientSecure tls;
PubSubClient mqtt(tls);
void onCloud(char*, byte *p, unsigned n) {
  Text t; n = min(n, (unsigned)sizeof t.s - 1);
  memcpy(t.s, p, n); t.s[n] = 0;
  xQueueSend(cmdQ, &t, 0);
}
#endif

void cloudTask(void*) {
  unsigned long triedAt = 0;
  bool started = false, told = false;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(20));
    if (WiFi.status() != WL_CONNECTED) {
      cloudUp = false;
      // a joining attempt moves the hotspot's channel, so do not try non-stop
      if (!started || millis() - triedAt > 60000) { started = true; told = false; triedAt = millis(); WiFi.begin(WIFI_SSID, WIFI_PASS); }
      if (!told && millis() - triedAt > 15000) {
        told = true;
        char s[120]; snprintf(s, sizeof s, "Wi-Fi: %s \"%s\", trying again every minute", WiFi.status() == WL_NO_SSID_AVAIL ? "cannot find (off, too far or 5 GHz only)" : "cannot join (check the password)", WIFI_SSID);
        note(s);
      }
      continue;
    }
#if HAS_CLOUD
    static String up = String("asg/") + SITE + "/up", down = String("asg/") + SITE + "/cmd";
    if (!mqtt.connected()) {
      cloudUp = false;
      static unsigned long at = 0;
      if (at && millis() - at < 5000) continue;
      tls.setCACert(AWS_CA); tls.setCertificate(AWS_CERT); tls.setPrivateKey(AWS_KEY); tls.setTimeout(10);
      mqtt.setServer(AWS_HOST, 8883); mqtt.setBufferSize(700); mqtt.setCallback(onCloud); mqtt.setKeepAlive(20);
      bool ok = mqtt.connect(SITE, nullptr, nullptr, up.c_str(), 1, false, "{\"t\":\"status\",\"online\":0}");
      at = millis();
      if (!ok) { char s[60]; snprintf(s, sizeof s, "cloud: not connected (%d)", mqtt.state()); note(s); continue; }
      mqtt.subscribe(down.c_str(), 1);
      mqtt.publish(up.c_str(), "{\"t\":\"status\",\"online\":1}");
      cloudUp = true; note("cloud: connected");
    }
    mqtt.loop();
    // shortcut: publishes are QoS 0, so an event sent in the seconds before a drop is noticed can be lost; use esp-mqtt QoS 1 if that matters
    Text t;
    if (xQueuePeek(eventQ, &t, 0) && mqtt.publish(up.c_str(), t.s)) xQueueReceive(eventQ, &t, 0);
    else if (xQueueReceive(teleQ, &t, 0)) mqtt.publish(up.c_str(), t.s);
#endif
  }
}

// ---------- SIM800L task ----------
String ask(const char *cmd, const char *want, uint32_t ms) {   // reply so far; stops at `want`, ERROR or the time limit
  while (Serial1.available()) Serial1.read();
  if (cmd) { Serial1.print(cmd); Serial1.print('\r'); }
  String r;
  for (unsigned long t = millis(); millis() - t < ms;) {
    while (Serial1.available()) r += (char)Serial1.read();
    if (r.indexOf(want) >= 0 || r.indexOf("ERROR") >= 0) break;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  return r;
}

void checkSim() {
  if (ask("AT", "OK", 1000).indexOf("OK") < 0) { simReg = -1; simMv = simCsq = 0; return; }
  ask("ATE0", "OK", 1000);
  String r = ask("AT+CREG?", "OK", 1000);
  simReg = r.indexOf(",1") > 0 || r.indexOf(",5") > 0;
  r = ask("AT+CSQ", "OK", 1000); int i = r.indexOf("+CSQ: ");
  simCsq = i < 0 ? 0 : r.substring(i + 6).toInt();
  r = ask("AT+CBC", "OK", 1000); i = r.lastIndexOf(',');
  simMv = i < 0 ? 0 : r.substring(i + 1).toInt();
}

bool sendSms(const char *to, const char *msg) {
  if (ask("AT+CMGF=1", "OK", 1000).indexOf("OK") < 0) return false;
  char cmd[40]; snprintf(cmd, sizeof cmd, "AT+CMGS=\"%s\"", to);
  if (ask(cmd, ">", 5000).indexOf(">") < 0) { Serial1.write(27); return false; }
  Serial1.print(msg); Serial1.write(26);                       // Ctrl+Z sends it
  bool sent = ask(nullptr, "+CMGS:", 60000).indexOf("+CMGS:") >= 0;
  vTaskDelay(pdMS_TO_TICKS(500));                              // the closing OK comes a moment later; the next ask() throws it away
  return sent;
}

void simTask(void*) {
  Serial1.begin(9600, SERIAL_8N1, 26, 27);
  Sms m;
  if (!xQueuePeek(smsQ, &m, pdMS_TO_TICKS(30000))) checkSim();   // once, after the module had time to find the network
  for (;;) {
    xQueueReceive(smsQ, &m, portMAX_DELAY);                      // sleeps here until an emergency
    const int N = 4;
    bool done[N] = {};
    for (int round = 0; round < 3; round++) {                  // three tries, 15 s apart
      checkSim();
      bool all = true;
      for (int i = 0; i < N; i++) {
        if (done[i] || !m.to[i][0]) continue;
        if (simReg == 1) done[i] = sendSms(m.to[i], m.s);
        all &= done[i];
        if (done[i]) note("SMS sent");
      }
      if (all) break;
      if (round < 2) vTaskDelay(pdMS_TO_TICKS(15000));
      else note(simReg == 1 ? "SMS not sent to everyone: sending failed" : simReg == 0 ? "SMS not sent: no mobile network" : "SMS not sent: SIM800L not answering");
    }
    if (m.call && CALL_ON_SOS && m.to[0][0] && simReg == 1) {
      char cmd[40]; snprintf(cmd, sizeof cmd, "ATD%s;", m.to[0]);
      ask(cmd, "OK", 5000); note("calling"); vTaskDelay(pdMS_TO_TICKS(25000)); ask("ATH", "OK", 2000);
    }
  }
}

// ---------- local dashboard ----------
const char PAGE[] PROGMEM = R"HTML(<!doctype html><html lang=en><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>Asanseer Guard</title><style>
body{margin:0;background:#0c1016;color:#eef1f4;font:16px system-ui,sans-serif}
main{max-width:560px;margin:0 auto;padding:16px;display:grid;gap:12px}
.c{background:#151c25;border:1px solid #2a3442;border-radius:14px;padding:14px}
.g{display:grid;grid-template-columns:repeat(3,1fr);text-align:center;gap:8px}
.l{color:#95a1b2;font-size:13px}.f{font:700 56px/1.1 monospace;color:#ffb020}.v{font-size:20px;font-weight:600;margin-top:6px}
.b{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin:10px 0}
input{background:#10161e;color:inherit;border:1px solid #2a3442;border-radius:10px;padding:10px;font:600 18px system-ui;min-width:0;text-align:center}
button{background:#ffb020;color:#17120a;border:0;border-radius:10px;padding:12px 0;font:600 16px system-ui}
button.o{background:none;color:#eef1f4;border:1px solid #2a3442}
table{width:100%;border-collapse:collapse}td{padding:5px 0;border-bottom:1px solid #2a3442}td+td{text-align:right}
pre{font:13px monospace;white-space:pre-wrap;max-height:260px;overflow:auto;margin:6px 0 0}
.bad{color:#ff5b4f}.ok{color:#38d996}</style></head><body><main>
<h2 style=margin:0>Asanseer Guard <span id=st class=l></span></h2>
<div class="c g"><div><div class=l>Floor</div><div class=f id=fl>-</div><div class=l id=bt></div></div>
<div><div class=l>Cabin door</div><div class=v id=dr>-</div></div>
<div><div class=l>Cabin</div><div class=v id=mv>-</div><div class=l id=vb></div></div></div>
<div class=c><div class=l>Landing doors</div><table id=dt></table></div>
<div class=c><table><tr><td>Internet and cloud<td id=cl>-<tr><td>SMS module<td id=sm>-</table></div>
<div class=c><div class=l>Record a floor: stop the cabin there, wait 5 s, type its name (-1, 0, 1 ...) and press Record</div>
<div class=b><input id=fn type=number step=1 min=-99 max=99 value=0 aria-label="Floor name"><button onclick="rec()">Record here</button></div>
<div class=b><button class=o onclick="cmd('L')">Reload list</button><button class=o onclick="confirm('Delete ALL saved floors? You will need to record them again.')&&cmd('X')">Delete all</button></div>
<table id=ft></table></div>
<div class=c><div class=l>Events (newest first)</div><pre id=log></pre></div>
</main><script>
const $=id=>document.getElementById(id);let saved=[];
function cmd(c){fetch('/cmd?c='+encodeURIComponent(c),{method:'POST'})}
function set(id,t,c){$(id).textContent=t;$(id).className=(id=='dr'||id=='mv'?'v ':'')+(c||'')}
function rec(){const v=$('fn').value.trim();
 if(!/^-?\d{1,2}$/.test(v))return alert('Floor name must be a whole number from -99 to 99');
 if(saved.includes(+v)&&!confirm('Floor '+v+' is already saved. Replace it with this position?'))return;
 cmd('S'+(+v));$('fn').value=+v+1}
async function tick(){try{
 const d=await(await fetch('/data')).json(),t=d.tele||{},live=d.age>=0&&d.age<3000,fl=d.floors.n||[];
 $('st').textContent=live?'live':'no data from STM32';$('st').className='l '+(live?'ok':'bad');
 $('fl').textContent=t.floor??'-';$('bt').textContent=t.between?'between floors':'';
 set('dr',t.door?'Open '+t.open_s+' s':'Closed',t.door?'bad':'ok');set('mv',t.moving?'Moving':'Still');
 $('vb').textContent=t.mpu?'vibration '+t.v+' mg':'no motion sensor';
 $('dt').innerHTML=d.doors.map(x=>'<tr><td>Floor '+x[0]+'<td class='+['ok','bad','l'][x[1]]+'>'+['Closed','OPEN','Not reporting'][x[1]]).join('')||'<tr><td class=l>No door units heard yet';
 set('cl',d.cloud?'Connected':d.wifi?'Wi-Fi only':'Offline',d.cloud?'ok':'bad');
 set('sm',d.sim<0?'Not answering':(d.sim?'Ready':'No network')+', signal '+d.csq+', '+d.mv+' mV',d.sim==1?'ok':'bad');
 saved=fl;$('ft').innerHTML=fl.map((n,i)=>'<tr><td>Floor '+n+'<td>'+d.floors.p[i]+' Pa').reverse().join('')||'<tr><td>No floors saved yet';
 $('log').textContent=d.log.join('\n');
}catch(e){$('st').textContent='ESP32 not reachable';$('st').className='l bad'}}
setInterval(tick,1000);tick();cmd('L');
</script></body></html>)HTML";

String quoted(const String &s) {
  String r = "\"";
  for (unsigned i = 0; i < s.length(); i++) { char c = s[i]; if (c == '"' || c == '\\') r += '\\'; if ((uint8_t)c >= 32) r += c; }
  return r + "\"";
}

void handleData() {
  String j = "{\"age\":" + String(lastLine ? (long)(millis() - lastLine) : -1L) + ",\"tele\":" + (lastTele.length() ? lastTele : String("null"))
           + ",\"floors\":" + floorsJson + ",\"doors\":" + doorsJson() + ",\"cloud\":" + String((int)cloudUp)
           + ",\"wifi\":" + String((int)(WiFi.status() == WL_CONNECTED)) + ",\"sim\":" + String((int)simReg)
           + ",\"csq\":" + String((int)simCsq) + ",\"mv\":" + String((int)simMv) + ",\"log\":[";
  for (int i = 0; i < logCount; i++) j += String(i ? "," : "") + quoted(logLines[(logHead - 1 - i + LOGN) % LOGN]);
  web.send(200, "application/json", j + "]}");
}

// ---------- start ----------
void setup() {
  Serial.begin(115200);
  Serial2.setRxBufferSize(1024);
  Serial2.begin(115200, SERIAL_8N1, 32, 33);       // RX = D32, TX = D33
  eventQ = xQueueCreate(40, sizeof(Text)); teleQ = xQueueCreate(1, sizeof(Text)); cmdQ = xQueueCreate(4, sizeof(Text));
  noteQ = xQueueCreate(8, sizeof(Text)); smsQ = xQueueCreate(6, sizeof(Sms)); doorQ = xQueueCreate(16, sizeof(DoorMsg));
  prefs.begin("main"); phones = prefs.getString("phones", SMS_DEFAULT);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setAutoReconnect(false);                    // cloudTask decides when to retry
  WiFi.setSleep(false);                            // power saving would miss door packets
  WiFi.softAP(AP_SSID, AP_PASS);
  if (esp_now_init() == ESP_OK) esp_now_register_recv_cb(onDoorPacket);
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  web.on("/", [] { web.send_P(200, "text/html", PAGE); });
  web.on("/data", handleData);
  web.on("/cmd", HTTP_POST, [] {
    String c = web.arg("c"); c.toUpperCase();
    if (!validCmd(c)) { web.send(400, "text/plain", "bad command"); return; }
    Serial2.println(c); web.send(200, "text/plain", "ok");
  });
  web.begin();
  xTaskCreatePinnedToCore(cloudTask, "cloud", 12288, nullptr, 1, nullptr, 0);
  xTaskCreatePinnedToCore(simTask, "sim", 6144, nullptr, 1, nullptr, 0);
  Serial.printf("\n=== Asanseer Guard ===\nWi-Fi \"%s\", then http://%s\n", AP_SSID, WiFi.softAPIP().toString().c_str());
  if (!HAS_CLOUD) out("no aws_certs.h: running without the cloud");
  Serial2.println("L");
}

void loop() {
  web.handleClient();
  while (Serial2.available()) {
    char c = Serial2.read();
    if (c == '\n') { buf.trim(); fromStm(buf); buf = ""; }
    else if (buf.length() < 300) buf += c;
  }
  if (!stmLost && lastLine && millis() - lastLine > 10000) { stmLost = true; raise("{\"t\":\"evt\",\"e\":\"sensor_lost\"}"); }
  checkDoors();
  sendTele();
  Text t;
  while (xQueueReceive(noteQ, &t, 0)) out(t.s);
  while (xQueueReceive(cmdQ, &t, 0)) {
    String c = t.s;
    if (c.startsWith("P")) savePhones(c);
    else if (validCmd(c)) { Serial2.println(c); out("command from the app: " + c); }
  }
  delay(2);
}
