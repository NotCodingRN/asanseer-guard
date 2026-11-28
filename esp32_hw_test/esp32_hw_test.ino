// Asanseer Guard - ESP32 hardware test (no Wi-Fi yet; AWS comes later).
// Shows the STM32's readings in plain words, and passes your typed commands to the STM32.
// In the Serial Monitor (set line ending to "Newline"):
//   s0 .. s4  = the board is at this floor now, save its pressure
//   l         = list saved floors      x = clear all floors
// Wiring: RX2 (GPIO16) <- STM32 A2, TX2 (GPIO17) -> STM32 A3, GND <-> GND.
String buf, typed;
unsigned long lastLine = 0;

long field(const String &s, const char *key) {         // value of "key":<number> in a JSON line, -1 if missing
  int i = s.indexOf(String("\"") + key + "\":");
  return i < 0 ? -1 : s.substring(i + strlen(key) + 3).toInt();
}

void handle(const String &s) {
  lastLine = millis();
  if (s.indexOf("\"t\":\"evt\"") > 0) {                  // events from the STM32
    if (s.indexOf("floor_set") > 0)        Serial.printf(">>> saved floor %ld = %ld Pa\n", field(s, "floor"), field(s, "p"));
    else if (s.indexOf("floors_cleared") > 0) Serial.println(">>> all floors cleared");
    else if (s.indexOf("door_open") > 0)   Serial.printf(">>> ALERT: door left open on floor %ld for %ld s\n", field(s, "floor"), field(s, "open_s"));
    else if (s.indexOf("door_closed") > 0) Serial.printf(">>> door closed after %ld s\n", field(s, "open_s"));
    else if (s.indexOf("stuck") > 0)       Serial.printf(">>> ALERT: cabin stuck between floors near %ld\n", field(s, "floor"));
    else Serial.println(s);
  } else if (s.indexOf("\"t\":\"floors\"") > 0) {        // saved floor table
    int a = s.indexOf('[') + 1, i = 0;
    Serial.println(">>> saved floors:");
    while (a > 0 && a < (int)s.length() && i < 5) {
      int b = s.indexOf(',', a); if (b < 0) b = s.indexOf(']', a);
      long v = s.substring(a, b).toInt();
      if (v < 0) Serial.printf("    floor %d: not set\n", i); else Serial.printf("    floor %d: %ld Pa\n", i, v);
      a = b + 1; i++;
    }
  } else if (s.indexOf("\"t\":\"tele\"") > 0) {           // once-a-second readings
    Serial.printf("floor %ld%s | door %s | %s | pressure %ld Pa\n",
                  field(s, "floor"), field(s, "between") == 1 ? " (between)" : "",
                  field(s, "door") == 1 ? "OPEN" : "closed",
                  field(s, "moving") == 1 ? "MOVING" : "still", field(s, "p"));
  } else Serial.println(s);                                // anything else (e.g. "BMP180 not found")
}

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, 16, 17);
  delay(500);
  Serial.println("\n=== Asanseer Guard hardware test ===");
  Serial.println("Type s0..s4 at each floor to save it, l to list, x to clear (line ending: Newline)");
}

void loop() {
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
  if (millis() - lastLine > 3000 && millis() - warned > 3000) { warned = millis(); Serial.println("(no data from STM32 - check A2->RX2 and GND)"); }
}
