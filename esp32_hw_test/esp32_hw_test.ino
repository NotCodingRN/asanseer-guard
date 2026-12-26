// Asanseer Guard - ESP32 hardware test with its own Wi-Fi hotspot (no router or internet needed).
// 1. Connect a phone or laptop to Wi-Fi "AsanseerGuard" (password below).
// 2. Open http://192.168.4.1 : live readings, saved floors, events; record floors by name (-1, 0, 1 ...) or delete all.
// The Serial Monitor still works too (line ending "Newline"):
//   s<name>   = the board is at this floor now, record it (e.g. s-1, s0, s3)
//   l         = list saved floors      x = delete all floors
// Wiring: D32 <- STM32 A2, D33 -> STM32 A3, GND <-> GND (full drawing in docs/wiring).
#include <WiFi.h>
#include <WebServer.h>

const char* AP_SSID = "AsanseerGuard";
const char* AP_PASS = "asanseer123";   // shortcut: demo password is public in the repo, change it before installing in a building

WebServer web(80);
String buf, typed;
unsigned long lastLine = 0;
const char* KEYS[] = {"floor", "between", "door", "moving", "open_s", "p"};
long tele[6] = {-1, -1, -1, -1, -1, -1};     // latest telemetry, same order as KEYS
const int MAXF = 12;                          // same as the STM32
long floorN[MAXF], floorP[MAXF];              // saved floor names and pressures, as last listed by the STM32
int floorCount = 0;
const int LOGN = 30;                          // events kept for the web page
String logLines[LOGN];
int logHead = 0, logCount = 0;

long field(const String &s, const char *key) {         // value of "key":<number> in a JSON line, -1 if missing
  int i = s.indexOf(String("\"") + key + "\":");
  return i < 0 ? -1 : s.substring(i + strlen(key) + 3).toInt();
}

int parseList(const String &s, const char *key, long *dst) {   // numbers of "key":[a,b,...], returns how many
  int a = s.indexOf(String("\"") + key + "\":[");
  if (a < 0) return 0;
  a += strlen(key) + 4;
  int end = s.indexOf(']', a), k = 0;
  while (a >= 0 && a < end && k < MAXF) {
    dst[k++] = s.substring(a, end).toInt();
    a = s.indexOf(',', a);
    if (a >= 0) a++;
  }
  return k;
}

bool validName(const String &a) {     // "-99".."99", digits only after an optional minus (same rule as the STM32)
  int i = a.startsWith("-") ? 1 : 0;
  if ((int)a.length() <= i || (int)a.length() > i + 2) return false;
  for (unsigned k = i; k < a.length(); k++) if (!isDigit(a[k])) return false;
  return true;
}

void out(const char *fmt, ...) {                        // print an event to Serial and keep it for the web page
  char line[160];
  va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
  Serial.println(line);
  logLines[logHead] = String(millis() / 1000) + "s  " + line;
  logHead = (logHead + 1) % LOGN;
  if (logCount < LOGN) logCount++;
}

String jsonStr(const String &s) {                       // quote a string for JSON
  String r = "\"";
  for (unsigned int i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') r += '\\';
    if ((uint8_t)c >= 32) r += c;
  }
  return r + "\"";
}

void handle(const String &s) {
  lastLine = millis();
  if (s.indexOf("\"t\":\"evt\"") > 0) {                  // events from the STM32
    long f = field(s, "floor");
    if (s.indexOf("floor_set") > 0)        out(">>> recorded floor %ld = %ld Pa", f, field(s, "p"));
    else if (s.indexOf("floors_cleared") > 0) out(">>> all floors deleted");
    else if (s.indexOf("door_open") > 0)   out(">>> ALERT: door left open on floor %ld for %ld s", f, field(s, "open_s"));
    else if (s.indexOf("door_closed") > 0) out(">>> door closed after %ld s", field(s, "open_s"));
    else if (s.indexOf("stuck") > 0)       out(">>> ALERT: cabin stuck between floors near %ld", f);
    else out("%s", s.c_str());
  } else if (s.indexOf("\"t\":\"floors\"") > 0) {        // saved floor table (sent after every change)
    floorCount = min(parseList(s, "n", floorN), parseList(s, "p", floorP));
    Serial.printf(">>> saved floors: %d\n", floorCount);
    for (int i = 0; i < floorCount; i++) Serial.printf("    floor %ld: %ld Pa\n", floorN[i], floorP[i]);
  } else if (s.indexOf("\"t\":\"tele\"") > 0) {           // once-a-second readings (shown live on the page, not logged)
    for (int i = 0; i < 6; i++) tele[i] = field(s, KEYS[i]);
    Serial.printf("floor %ld%s | door %s | %s | pressure %ld Pa\n",
                  tele[0], tele[1] == 1 ? " (between)" : "",
                  tele[2] == 1 ? "OPEN" : "closed",
                  tele[3] == 1 ? "MOVING" : "still", tele[5]);
  } else out("%s", s.c_str());                             // anything else (e.g. "BMP180 not found")
}

// ---------- web page ----------
const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>Asanseer Guard</title><style>
body{margin:0;background:#0c1016;color:#eef1f4;font:16px system-ui,sans-serif}
main{max-width:560px;margin:0 auto;padding:16px;display:grid;gap:12px}
.c{background:#151c25;border:1px solid #2a3442;border-radius:14px;padding:14px}
.g{display:grid;grid-template-columns:repeat(3,1fr);text-align:center;gap:8px}
.l{color:#95a1b2;font-size:12px;text-transform:uppercase;letter-spacing:.08em}
.f{font:700 56px/1.1 monospace;color:#ffb020}.v{font-size:20px;font-weight:600;margin-top:6px}
.b{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin:10px 0}
input{background:#10161e;color:inherit;border:1px solid #2a3442;border-radius:10px;padding:10px;font:600 18px system-ui;min-width:0;text-align:center}
button{background:#ffb020;color:#17120a;border:0;border-radius:10px;padding:12px 0;font:600 16px system-ui}
button.o{background:none;color:#eef1f4;border:1px solid #2a3442}
table{width:100%;border-collapse:collapse}td{padding:5px 0;border-bottom:1px solid #2a3442}
pre{font:13px monospace;white-space:pre-wrap;max-height:260px;overflow:auto;margin:6px 0 0}
.bad{color:#ff5b4f}.ok{color:#38d996}</style></head><body><main>
<h2 style=margin:0>Asanseer Guard <span id=st class=l></span></h2>
<div class="c g"><div><div class=l>Floor</div><div class=f id=fl>-</div><div class=l id=bt></div></div>
<div><div class=l>Door</div><div class=v id=dr>-</div></div>
<div><div class=l>Cabin</div><div class=v id=mv>-</div><div class=l style=margin-top:12px>Pressure</div><div id=p>-</div></div></div>
<div class=c><div class=l>Record a floor: stop the cabin at the floor, wait 3 s, type its name (-1, 0, 1 ...) and press Record</div>
<div class=b><input id=fn type=number step=1 min=-99 max=99 value=0 aria-label="Floor name"><button onclick="rec()">Record here</button></div>
<div class=b><button class=o onclick="cmd('L')">Reload list</button><button class=o onclick="confirm('Delete ALL saved floors? You will need to record them again.')&&cmd('X')">Delete all</button></div>
<table id=ft></table></div>
<div class=c><div class=l>Events (newest first)</div><pre id=log></pre></div>
</main><script>
const $=id=>document.getElementById(id);
let saved=[];
function cmd(c){fetch('/cmd?c='+encodeURIComponent(c),{method:'POST'})}
function rec(){const v=$('fn').value.trim();
 if(!/^-?\d{1,2}$/.test(v))return alert('Floor name must be a whole number from -99 to 99');
 if(saved.some(f=>f[0]==v)&&!confirm('Floor '+v+' is already saved. Replace it with this position?'))return;
 cmd('S'+(+v));$('fn').value=+v+1}
async function tick(){try{
 const d=await(await fetch('/data')).json(),live=d.age>=0&&d.age<3000;
 $('st').textContent=live?'live':'no data from STM32';$('st').className='l '+(live?'ok':'bad');
 $('fl').textContent=d.age<0?'-':d.floor;
 $('bt').textContent=d.between==1?'between floors':'';
 $('dr').textContent=d.door==1?'Open '+d.open_s+' s':'Closed';$('dr').className='v '+(d.door==1?'bad':'ok');
 $('mv').textContent=d.moving==1?'Moving':'Still';
 $('p').textContent=d.p>0?d.p+' Pa':'-';
 saved=d.floors;
 $('ft').innerHTML=saved.length?saved.slice().reverse().map(f=>'<tr><td>Floor '+f[0]+'<td style=text-align:right>'+f[1]+' Pa').join('')
  :'<tr><td>No floors saved: the floor is estimated from height until you record some';
 $('log').textContent=d.log.join('\n');
}catch(e){$('st').textContent='ESP32 not reachable';$('st').className='l bad'}}
setInterval(tick,1000);tick();cmd('L');
</script></body></html>)HTML";

void handleData() {
  String j = "{\"age\":" + String(lastLine ? (long)(millis() - lastLine) : -1L);
  for (int i = 0; i < 6; i++) j += String(",\"") + KEYS[i] + "\":" + tele[i];
  j += ",\"floors\":[";                                     // [[name,pressure],...]
  for (int i = 0; i < floorCount; i++) j += String(i ? ",[" : "[") + floorN[i] + "," + floorP[i] + "]";
  j += "],\"log\":[";
  for (int i = 0; i < logCount; i++) j += String(i ? "," : "") + jsonStr(logLines[(logHead - 1 - i + LOGN) % LOGN]);
  web.send(200, "application/json", j + "]}");
}

void handleCmd() {
  String c = web.arg("c"); c.toUpperCase();
  bool ok = c == "L" || c == "X" || (c.startsWith("S") && validName(c.substring(1)));
  if (!ok) { web.send(400, "text/plain", "bad command"); return; }   // only pass known commands to the STM32
  Serial2.println(c);
  out("(sent %s from web page)", c.c_str());
  web.send(200, "text/plain", "ok");
}

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, 32, 33);  // RX = D32, TX = D33 (see docs/wiring)
  WiFi.softAP(AP_SSID, AP_PASS);
  web.on("/", [] { web.send_P(200, "text/html", PAGE); });
  web.on("/data", handleData);
  web.on("/cmd", HTTP_POST, handleCmd);
  web.begin();
  delay(500);
  Serial.println("\n=== Asanseer Guard hardware test ===");
  Serial.printf("Wi-Fi \"%s\" (password %s), then open http://%s\n", AP_SSID, AP_PASS, WiFi.softAPIP().toString().c_str());
  Serial.println("Or type s0..s4 at each floor to save it, l to list, x to clear (line ending: Newline)");
}

void loop() {
  web.handleClient();
  while (Serial2.available()) {
    char c = Serial2.read();
    if (c == '\n') { buf.trim(); if (buf.length()) handle(buf); buf = ""; }
    else if (buf.length() < 300) buf += c;
  }
  while (Serial.available()) {                             // forward each typed line to the STM32
    char c = Serial.read();
    if (c == '\n' || c == '\r') { typed.trim(); if (typed.length()) { Serial2.println(typed); Serial.printf("(sent %s)\n", typed.c_str()); } typed = ""; }
    else if (typed.length() < 16) typed += c;
  }
  static unsigned long warned = 0;
  if (millis() - lastLine > 3000 && millis() - warned > 3000) { warned = millis(); Serial.println("(no data from STM32 - check A2->D32 and GND)"); }
}
