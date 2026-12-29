// Asanseer Guard - tests only the SIM800L. Upload to the main ESP32; put esp32_main back afterwards.
// Wiring: SIM800L TXD -> D26, SIM800L RXD <- 1k <- D27 (plus 10k from RXD to GND), GND <-> GND.
// Power the SIM800L from its own 3.7-4.2 V supply that can give 2 A. NOT from the ESP32's 3V3 or 5V pin.
// Serial Monitor: 115200, line ending "Newline". Type "help" for the commands.
#include <esp_system.h>
#define SIM Serial1

String typed;
bool wasAlive = false, autoOn = false;
int drops = 0;
unsigned long callAt = 0;                     // last call, 0 = none

String clean(const String &s) {               // readable characters only, so noise cannot flood the monitor
  String r;
  for (unsigned i = 0; i < s.length() && r.length() < 300; i++) {
    char c = s[i];
    if (c >= 32 && c < 127) r += c;
    else if (c == '\n' && r.length() && !r.endsWith(" ")) r += ' ';
  }
  r.trim();
  return r;
}

String ask(const String &cmd, const char *want, unsigned long ms) {   // reply so far; stops at `want`, ERROR or the time limit
  while (SIM.available()) SIM.read();
  if (cmd.length()) { SIM.print(cmd); SIM.print('\r'); }
  String r;
  for (unsigned long t = millis(); millis() - t < ms;) {
    while (SIM.available() && r.length() < 500) r += (char)SIM.read();
    if (r.indexOf(want) >= 0 || r.indexOf("ERROR") >= 0 || r.length() >= 500) break;
    delay(5);
  }
  return r;
}

int number(const String &r, const char *after) {   // the number that follows `after`, or -1
  int i = r.lastIndexOf(after);
  return i < 0 ? -1 : r.substring(i + strlen(after)).toInt();
}

bool alive() {
  for (int i = 0; i < 3; i++) if (ask("AT", "OK", 700).indexOf("OK") >= 0) return true;
  return false;
}

void status() {
  Serial.printf("[%lu s] ", millis() / 1000);
  if (!alive()) {
    if (wasAlive) { drops++; Serial.print("DROPPED OUT. "); }
    wasAlive = false;
    Serial.printf("Module not answering (dropped out %d times). Check its power, GND, and TXD/RXD wires\n", drops);
    return;
  }
  wasAlive = true;
  ask("ATE0", "OK", 700);
  String pin = ask("AT+CPIN?", "OK", 1500), net = ask("AT+CREG?", "OK", 1000);
  int signal = number(ask("AT+CSQ", "OK", 1000), "+CSQ: ");
  String bat = ask("AT+CBC", "OK", 1000);
  int mv = bat.indexOf("+CBC:") < 0 ? -1 : number(bat, ",");
  int comma = net.indexOf(',');
  int reg = comma < 0 ? -1 : net.substring(comma + 1).toInt();

  Serial.print(pin.indexOf("READY") >= 0 ? "SIM card ok" : pin.indexOf("SIM PIN") >= 0 ? "SIM CARD LOCKED WITH A PIN" : "NO SIM CARD FOUND");
  if (signal < 0 || signal == 99) Serial.print(" | NO SIGNAL");
  else Serial.printf(" | signal %d of 31%s", signal, signal < 10 ? " (weak)" : "");
  Serial.print(reg == 1 || reg == 5 ? " | network ok" : reg == 2 ? " | searching for a network" : reg == 3 ? " | NETWORK REFUSED THE SIM" : " | no network");
  if (mv > 0) Serial.printf(" | %d mV%s", mv, mv < 3600 ? " (TOO LOW)" : mv > 4400 ? " (TOO HIGH, unplug it)" : "");
  Serial.printf(" | dropped out %d times\n", drops);
  if (reg == 1 || reg == 5) Serial.println("    READY: you can use sms and call");
}

String phone(String to) {                     // 010... -> +2010..., empty if it is not a phone number
  to.trim();
  if (to.startsWith("0")) to = "+2" + to;     // Egyptian number
  bool ok = to.startsWith("+") && to.length() >= 11 && to.length() <= 16;
  for (unsigned i = 1; i < to.length(); i++) ok = ok && isDigit(to[i]);
  if (!ok) Serial.println("Write the number like 01012345678");
  return ok ? to : String();
}

void call(const String &who) {
  String to = phone(who);
  if (!to.length()) return;
  callAt = millis() | 1;
  String r = ask("ATD" + to + ";", "OK", 10000);
  if (r.indexOf("OK") >= 0) Serial.println("Calling. Type  hangup  to stop");
  else Serial.println("CALL FAILED: " + (r.length() ? clean(r) : String("no answer from the module")));
}

void sendSms(const String &who, String msg) {
  String to = phone(who);
  if (!to.length()) return;
  msg.trim();
  if (!msg.length()) msg = "Asanseer Guard test SMS";
  Serial.println("Sending, this can take a minute...");
  ask("AT+CMGF=1", "OK", 1000);
  if (ask("AT+CMGS=\"" + to + "\"", ">", 5000).indexOf(">") < 0) { SIM.write(27); Serial.println("SMS FAILED: the module did not accept the number"); return; }
  SIM.print(msg);
  SIM.write(26);                              // Ctrl+Z = send
  String r = ask("", "+CMGS:", 60000);
  delay(500);                                 // the closing OK comes a moment later; the next ask() throws it away
  if (r.indexOf("+CMGS:") >= 0) Serial.println("SMS SENT");
  else Serial.println("SMS FAILED: " + (r.length() ? clean(r) : String("no answer, the module may have restarted (weak power)")));
}

String show(const char *what, const char *cmd, unsigned long ms = 2000) {   // print the question and the module's exact answer
  unsigned long t = millis();
  String r = ask(cmd, "OK", ms), c = clean(r);
  Serial.printf("  %-22s %-12s -> %s  (%lu ms)\n", what, cmd, c.length() ? c.c_str() : "NO ANSWER", millis() - t);
  return r;
}

void silentModule() {                         // why does it not answer?
  SIM.end();
  pinMode(26, INPUT_PULLDOWN);                // a powered, connected TXD holds this pin high
  delay(20);
  int high = 0;
  for (int i = 0; i < 200; i++) { high += digitalRead(26); delay(1); }
  Serial.printf("  D26 (SIM800L TXD) is high %d%% of the time: %s\n", high / 2,
    high > 180 ? "module has power and TXD is connected, so check RXD/D27 and GND" : high < 20 ? "NO POWER on the module, or the TXD wire is loose" : "unstable: loose wire or weak power");
  for (long baud : {9600L, 115200L, 57600L, 38400L, 19200L}) {
    SIM.begin(baud, SERIAL_8N1, 26, 27);
    delay(100);
    String r;
    for (int i = 0; i < 3 && r.indexOf("OK") < 0; i++) r = ask("AT", "OK", 500);
    Serial.printf("  speed %6ld: %u characters back, %s\n", baud, r.length(), r.indexOf("OK") >= 0 ? "ANSWERS" : "no OK");
    if (r.indexOf("OK") >= 0 && baud != 9600) { ask("AT+IPR=9600", "OK", 1000); Serial.println("  set it back to 9600, type all to check again"); }
    SIM.end();
    if (r.indexOf("OK") >= 0) break;
  }
  SIM.begin(9600, SERIAL_8N1, 26, 27);
}

void everything() {
  Serial.println("\n===== FULL REPORT START (takes up to 3 minutes) =====");
  int why = esp_reset_reason();
  Serial.printf("ESP32: running %lu s, last restart: %s (%d)\n", millis() / 1000, why == ESP_RST_BROWNOUT ? "BROWNOUT, the ESP32's own power is too weak" : why == ESP_RST_PANIC ? "crash" : "normal", why);
  Serial.println("\n1. Does the module answer?");
  if (!alive()) { Serial.println("  NO"); silentModule(); Serial.println("===== FULL REPORT END ====="); return; }
  Serial.println("  YES");
  ask("ATE0", "OK", 700); ask("AT+CMEE=2", "OK", 700);         // no echo, errors in words

  Serial.println("\n2. Exact answers");
  show("module", "ATI");
  show("firmware", "AT+CGMR");
  show("switched on (want 1)", "AT+CFUN?");
  show("SIM card (want READY)", "AT+CPIN?", 5000);
  show("signal (want 10-31)", "AT+CSQ");
  show("network (want ,1 or ,5)", "AT+CREG?");
  show("operator", "AT+COPS?", 5000);
  show("bands", "AT+CBAND?");
  show("supply, last = mV", "AT+CBC");
  show("SMS center number", "AT+CSCA?", 5000);
  show("SMS storage", "AT+CPMS?", 5000);

  Serial.println("\n3. Power and signal for 30 seconds");
  int low = 9999, top = 0, silent = 0;
  for (int i = 0; i < 15; i++) {
    unsigned long t = millis();
    String b = ask("AT+CBC", "OK", 1000);
    int mv = b.indexOf("+CBC:") < 0 ? -1 : number(b, ","), sig = number(ask("AT+CSQ", "OK", 1000), "+CSQ: ");
    if (mv < 0) { silent++; Serial.println("  NO ANSWER"); }
    else { low = min(low, mv); top = max(top, mv); Serial.printf("  %d mV, signal %d\n", mv, sig); }
    while (millis() - t < 2000) delay(10);
  }
  if (top) Serial.printf("  lowest %d mV, highest %d mV, no answer %d of 15 times\n", low, top, silent);
  else Serial.println("  it never answered: it dropped out after step 2");

  Serial.println("\n4. Networks around (up to 2 minutes, uses the most power)");
  String n = ask("AT+COPS=?", "OK", 120000), c = clean(n);
  Serial.println("  " + (c.length() ? c : String("NO ANSWER")));
  if (!alive()) Serial.println("  THE MODULE DROPPED OUT DURING THE SEARCH: weak power");

  Serial.println("\n5. Summary");
  status();
  Serial.println("===== FULL REPORT END: copy everything from START to here =====");
}

void help() {
  Serial.println("\nCommands:\n"
    "  all                        full report, prints everything\n"
    "  status                     check everything once\n"
    "  auto                       check every 5 s, type it again to stop\n"
    "  sms 01012345678            send a test SMS\n"
    "  sms 01012345678 hello      send your own text (English)\n"
    "  call 01012345678           ring a phone\n"
    "  hangup                     end the call\n"
    "  restart                    restart the module\n"
    "  AT...                      any AT command, e.g. AT+COPS?\n"
    "  help                       show this list");
}

void run(const String &line) {
  Serial.println("> " + line);
  int gap = line.indexOf(' ');
  String cmd = gap < 0 ? line : line.substring(0, gap), rest = gap < 0 ? String() : line.substring(gap + 1);
  cmd.toLowerCase(); rest.trim();
  if (cmd == "help") help();
  else if (cmd == "all") everything();
  else if (cmd == "status") status();
  else if (cmd == "auto") { autoOn = !autoOn; Serial.println(autoOn ? "Checking every 5 s" : "Stopped"); }
  else if (cmd == "sms") { int g = rest.indexOf(' '); sendSms(g < 0 ? rest : rest.substring(0, g), g < 0 ? String() : rest.substring(g + 1)); }
  else if (cmd == "call") call(rest);
  else if (cmd == "hangup") Serial.println(ask("ATH", "OK", 3000).indexOf("OK") >= 0 ? "Call ended" : "No answer from the module");
  else if (cmd == "restart") { Serial.println(ask("AT+CFUN=1,1", "OK", 5000).indexOf("OK") >= 0 ? "Restarting, wait 20 s then type status" : "No answer from the module"); wasAlive = false; }
  else if (cmd.startsWith("at")) { String r = clean(ask(line, "OK", 5000)); Serial.println(r.length() ? r : String("No answer from the module")); }
  else Serial.println("Unknown command, type help");
}

void setup() {
  Serial.begin(115200);
  SIM.setRxBufferSize(1024);
  SIM.begin(9600, SERIAL_8N1, 26, 27);        // RX = D26, TX = D27
  Serial.println("\nSIM800L test, type help");
}

void loop() {
  static unsigned long at = 0;
  if (autoOn && millis() - at > 5000) { status(); at = millis(); }
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') { if (typed.length() < 180) typed += c; continue; }
    String line = typed; typed = "";
    line.trim();
    if (line.length()) run(line);
  }
  static String news;                         // what the module says by itself: shown only for a minute after a call, e.g. NO CARRIER
  static unsigned long heardAt = 0;
  while (SIM.available() && news.length() < 300) { news += (char)SIM.read(); heardAt = millis(); }
  if (news.length() && millis() - heardAt > 200) { String r = clean(news); news = ""; if (r.length() && callAt && millis() - callAt < 60000) Serial.println("module: " + r); }
}
