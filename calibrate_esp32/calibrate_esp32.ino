// Asanseer Guard - pressure reader for floor calibration (MAIN ESP32, Serial Monitor at 115200).
// The STM32 keeps its code: stm32_node and sensor_test_stm32 both send the pressure.
String buf;

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, 32, 33);       // RX = D32, TX = D33
  Serial.println("\n=== Pressure ===");
}

void loop() {
  static float sum = 0;
  static int n = 0;
  static unsigned long last = 0;
  while (Serial2.available()) {
    char c = Serial2.read();
    if (c != '\n') { if (buf.length() < 300) buf += c; continue; }
    int i = buf.indexOf(" Pa"), j = buf.indexOf("\"p\":");
    float p = i > 0 ? buf.substring(buf.lastIndexOf(' ', i - 1) + 1, i).toFloat() : j >= 0 ? buf.substring(j + 4).toFloat() : 0;
    if (p > 80000 && p < 110000) { sum += p; n++; }
    buf = "";
  }
  if (millis() - last < 5000) return;              // one averaged line every 5 s
  last = millis();
  if (n) Serial.printf("%.0f Pa\n", sum / n); else Serial.println("nothing from the STM32");
  sum = 0; n = 0;
}
