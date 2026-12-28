// Asanseer Guard - sensor test (STM32). Upload sensor_test_esp32 to the ESP32 and read the results there.
// BMP180 + MPU-6050 on B6 (SCL) / B7 (SDA), door contact B0 to GND, emergency button B1 to GND.
#include <Wire.h>
#include <Adafruit_BMP085.h>

Uart Link(PA3, PA2);                 // RX = A3, TX = A2 -> ESP32 D32
Adafruit_BMP085 bmp;
bool bmpOk = false, mpuOk = false;
uint8_t mpuAddr = 0x68;
float p0 = 0;

bool there(uint8_t a) { Wire.beginTransmission(a); return Wire.endTransmission() == 0; }

void findSensors() {
  int n = 0;
  Link.print("I2C devices:");
  for (uint8_t a = 1; a < 127; a++) if (there(a)) { Link.printf(" 0x%02X", a); n++; }
  Link.println(n ? "" : " NONE - check 3.3V, GND, SCL->B6, SDA->B7");
  if (!bmpOk && there(0x77) && bmp.begin()) {
    bmpOk = true; p0 = 0;
    for (int i = 0; i < 10; i++) p0 += bmp.readPressure() / 10.0f;
  }
  mpuAddr = there(0x69) && !there(0x68) ? 0x69 : 0x68;
  Wire.beginTransmission(mpuAddr); Wire.write(0x6B); Wire.write(0);      // wake the MPU
  mpuOk = Wire.endTransmission() == 0;
}

void setup() {
  Link.begin(115200);
  Wire.setSCL(PB6); Wire.setSDA(PB7); Wire.begin();
  pinMode(PB0, INPUT_PULLUP);
  pinMode(PB1, INPUT_PULLUP);
  pinMode(PC13, OUTPUT);
  delay(500);
  Link.println("\n=== SENSOR TEST ===");
}

void loop() {
  static uint32_t scanned = 0;
  if ((!bmpOk || !mpuOk) && (!scanned || millis() - scanned > 3000)) { findSensors(); scanned = millis(); }

  if (bmpOk && there(0x77)) {
    float p = 0;
    for (int i = 0; i < 4; i++) p += bmp.readPressure() / 4.0f;
    Link.printf("BMP180 OK   %ld Pa  %d C  height %+d cm", (long)p, (int)bmp.readTemperature(), (int)((p0 - p) / 12.0f * 100));
  } else { bmpOk = false; Link.print("BMP180 NOT FOUND"); }

  int16_t v[7];
  Wire.beginTransmission(mpuAddr); Wire.write(0x3B);
  if (mpuOk && Wire.endTransmission(false) == 0 && Wire.requestFrom(mpuAddr, (uint8_t)14) == 14) {
    for (int i = 0; i < 7; i++) { int hi = Wire.read(); v[i] = hi << 8 | Wire.read(); }
    int mg[3];
    for (int i = 0; i < 3; i++) mg[i] = v[i] * 1000L / 16384;
    int total = (int)sqrtf((float)mg[0] * mg[0] + (float)mg[1] * mg[1] + (float)mg[2] * mg[2]);
    Link.printf("  |  MPU %s  x %d  y %d  z %d  total %d mg", total > 800 && total < 1200 ? "OK" : "MOVING?", mg[0], mg[1], mg[2], total);
  } else { Wire.endTransmission(); mpuOk = false; Link.print("  |  MPU NOT FOUND"); }

  Link.printf("  |  DOOR %s  |  BUTTON %s\n", digitalRead(PB0) ? "open" : "closed", digitalRead(PB1) ? "-" : "PRESSED");
  digitalWrite(PC13, !digitalRead(PC13));
  delay(400);
}
