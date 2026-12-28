// Asanseer Guard - sensor test (ESP32): shows what the STM32 sends. Serial Monitor at 115200.
void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, 32, 33);   // RX = D32 <- STM32 A2
  Serial.println("\nWaiting for the STM32...");
}

void loop() {
  static unsigned long last = 0;
  while (Serial2.available()) { Serial.write(Serial2.read()); last = millis(); }
  if (millis() - last > 5000) { last = millis(); Serial.println("nothing from the STM32 - check A2 -> D32, GND and its power"); }
}
