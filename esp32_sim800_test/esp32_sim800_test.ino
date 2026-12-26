// Asanseer Guard - SIM800L test on the ESP32 (the STM32 link on D32/D33 is not touched).
// Wiring: SIM800L TXD -> GPIO26, SIM800L RXD <- 1k <- GPIO27 (plus 10k from RXD to GND), GND <-> GND.
// Power the SIM800L from its own 3.7-4.2 V supply that can give 2 A. NOT from the ESP32's 3V3 or 5V pin.
// Serial Monitor: 115200, line ending "Newline". Type:
//   check             = SIM, signal and network status
//   sms +201XXXXXXXXX = send a test SMS (costs credit)
//   anything else     = sent to the module as an AT command
#define SIM Serial1

String typed;

void show(unsigned long ms) {                 // print whatever the module says for ms milliseconds
  for (unsigned long t = millis(); millis() - t < ms;) while (SIM.available()) Serial.write(SIM.read());
}

bool waitFor(const char *want, unsigned long ms) {   // print the reply, true once it contains `want`
  String r;
  for (unsigned long t = millis(); millis() - t < ms;) {
    while (SIM.available()) { char c = SIM.read(); Serial.write(c); r += c; }
    if (r.indexOf(want) >= 0) return true;
    if (r.indexOf("ERROR") >= 0) return false;
  }
  return false;
}

void at(const char *cmd) { SIM.println(cmd); show(700); }

void check() {
  bool alive = false;
  for (int i = 0; i < 5 && !alive; i++) { SIM.println("AT"); alive = waitFor("OK", 1000); }   // also sets the module's auto-baud
  if (!alive) { Serial.println(">>> no reply: check power (3.7-4.2 V, 2 A), common GND, and swap TXD/RXD"); return; }
  at("AT+CPIN?");    // want READY
  at("AT+CSQ");      // want first number 10 or more (99 = no signal)
  at("AT+CREG?");    // want 0,1 (home) or 0,5 (roaming); 0,2 = searching; 0,3 = refused
  at("AT+CBC");      // last number = supply in mV, want above 3600
}

void sendSms(const String &number) {
  at("AT+CMGF=1");                            // text mode
  SIM.printf("AT+CMGS=\"%s\"\r", number.c_str());
  if (!waitFor(">", 5000)) { Serial.println("\n>>> no SMS prompt: run check first"); return; }
  SIM.print("Asanseer Guard test SMS");
  SIM.write(26);                              // Ctrl+Z = send
  Serial.println(waitFor("+CMGS:", 60000) ? "\n>>> SMS sent" : "\n>>> SMS failed");
}

void setup() {
  Serial.begin(115200);
  SIM.begin(9600, SERIAL_8N1, 26, 27);        // RX = GPIO26, TX = GPIO27
  Serial.println("\n=== SIM800L test ===  waiting 5 s for the module to start");
  show(5000);
  check();
}

void loop() {
  while (SIM.available()) Serial.write(SIM.read());
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') { if (typed.length() < 100) typed += c; continue; }
    typed.trim();
    if (typed == "check") check();
    else if (typed.startsWith("sms +")) sendSms(typed.substring(4));
    else if (typed.length()) SIM.println(typed);
    typed = "";
  }
}
