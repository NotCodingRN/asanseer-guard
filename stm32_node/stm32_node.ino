// Asanseer Guard - STM32F401 Black Pill sensor node.
// Reads BMP180 (floor), MPU-6050 (motion) and a magnetic door contact, decides events,
// and sends one JSON line per second to the ESP32 over USART2 (A2 TX -> ESP32 RX2, A3 RX <- ESP32 TX2).
// Floors are calibrated one by one: put the cabin at floor N and send "S<N>" (S0..S4). Saved in flash.
// Commands (one per line): S<n> set floor n here | L list floors | X clear all | C same as S0.
// Library: "Adafruit BMP085 Library" (works with BMP180).
// Tools: Board "Generic STM32F4 series", part "BlackPill F401CC",
//        U(S)ART support "Enabled (generic Serial)", USB support "None".
#include <Wire.h>
#include <EEPROM.h>
#include <Adafruit_BMP085.h>

// ---- settings ----
const int NFLOORS = 5;              // floors 0..4
const float FLOOR_HEIGHT_M = 3.0;   // only used before any floor is calibrated
const uint32_t DOOR_ALERT_S = 10;   // real product: 60 s; short for demos
const uint32_t STUCK_S = 20;        // still and between floors this long = stuck
const int DOOR_PIN = PB0;           // door contact between PB0 and GND
const int DOOR_OPEN_LEVEL = HIGH;   // flip to LOW if open/closed come out reversed
const uint8_t MPU_ADDR = 0x68;
const uint32_t MAGIC = 0xA5A50005;  // marks valid floor data in flash

Uart ESPLink(PA3, PA2);             // RX = A3, TX = A2 (A9 on this board is faulty)
Adafruit_BMP085 bmp;
float floorP[NFLOORS];              // pressure (Pa) at each floor, NAN = not set
// shortcut: measured in our test building on one day; weather shifts them, so re-save S0..S4 on site
const float DEFAULT_P[NFLOORS] = {100400, 100355, 100306, 100262, 100223};
float p0 = 0, pFilt = 0, lastP = 0; // p0 = reference for "dp" and the uncalibrated fallback
uint32_t doorOpenedAt = 0, stillSince = 0;
bool doorAlerted = false, stuckAlerted = false;
String cmdBuf;

float readPressure(int n = 8) {     // average n readings to cut noise
  float s = 0;
  for (int i = 0; i < n; i++) s += bmp.readPressure();
  return s / n;
}

float accelG() {                    // magnitude of acceleration in g
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x3B); Wire.endTransmission(false);
  Wire.requestFrom(MPU_ADDR, (uint8_t)6);
  int16_t x = Wire.read() << 8 | Wire.read();
  int16_t y = Wire.read() << 8 | Wire.read();
  int16_t z = Wire.read() << 8 | Wire.read();
  return sqrtf((float)x * x + (float)y * y + (float)z * z) / 16384.0f;
}

void saveFloors() { EEPROM.put(0, MAGIC); EEPROM.put(4, floorP); }

void loadFloors() {
  uint32_t m; EEPROM.get(0, m);
  if (m == MAGIC) EEPROM.get(4, floorP);
  else for (int i = 0; i < NFLOORS; i++) floorP[i] = DEFAULT_P[i];   // nothing saved yet: use the measured defaults
  if (!isnan(floorP[0])) p0 = floorP[0];
}

void listFloors() {                 // {"t":"floors","p":[101300,101264,-1,-1,-1]}  (-1 = not set)
  ESPLink.print("{\"t\":\"floors\",\"p\":[");
  for (int i = 0; i < NFLOORS; i++) { ESPLink.print(isnan(floorP[i]) ? -1L : (long)floorP[i]); if (i < NFLOORS - 1) ESPLink.print(','); }
  ESPLink.println("]}");
}

void handleCmd(String c) {
  c.trim(); c.toUpperCase();
  if (c == "C") c = "S0";
  if (c.startsWith("S")) {
    int n = c.substring(1).toInt();
    if (c.length() < 2 || n < 0 || n >= NFLOORS) { ESPLink.println("bad floor - use S0..S4"); return; }
    floorP[n] = pFilt = lastP = readPressure(32);          // careful reading for calibration
    if (n == 0) p0 = floorP[0];
    saveFloors();
    ESPLink.printf("{\"t\":\"evt\",\"e\":\"floor_set\",\"floor\":%d,\"p\":%ld}\n", n, (long)floorP[n]);
  } else if (c == "L") listFloors();
  else if (c == "X") { for (int i = 0; i < NFLOORS; i++) floorP[i] = NAN; saveFloors(); ESPLink.println("{\"t\":\"evt\",\"e\":\"floors_cleared\"}"); }
  else ESPLink.println("unknown command - use S0..S4, L, X");
}

// Nearest calibrated floor; "between" when farther than 35% of the gap to the neighbouring floor.
int floorFrom(float p, bool &between) {
  int best = -1; float bestD = 1e9;
  for (int i = 0; i < NFLOORS; i++)
    if (!isnan(floorP[i]) && fabsf(p - floorP[i]) < bestD) { bestD = fabsf(p - floorP[i]); best = i; }
  if (best < 0) {                   // nothing calibrated yet: estimate from height above p0
    float steps = (p0 - p) / (12.0f * FLOOR_HEIGHT_M);  // about 12 Pa per metre
    int f = (int)lroundf(steps);
    between = fabsf(steps - f) > 0.35f;
    return f;
  }
  float gap = 1e9;                  // distance to the closest other calibrated floor
  for (int i = 0; i < NFLOORS; i++)
    if (i != best && !isnan(floorP[i])) gap = fminf(gap, fabsf(floorP[i] - floorP[best]));
  if (gap > 1e8) gap = 12.0f * FLOOR_HEIGHT_M;   // only one floor calibrated so far
  between = bestD > 0.35f * gap;
  return best;
}

void setup() {
  ESPLink.begin(115200);                     // to ESP32
  Wire.setSCL(PB6); Wire.setSDA(PB7); Wire.begin();
  pinMode(DOOR_PIN, INPUT_PULLUP);
  pinMode(PC13, OUTPUT);
  if (!bmp.begin(BMP085_ULTRAHIGHRES)) ESPLink.println("BMP180 not found - check wiring");
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x6B); Wire.write(0); Wire.endTransmission();  // wake MPU-6050
  pFilt = lastP = p0 = readPressure();
  loadFloors();
  listFloors();
}

void loop() {
  static uint32_t lastTick = 0;
  while (ESPLink.available()) {              // commands from the ESP32, one per line
    char c = ESPLink.read();
    if (c == '\n' || c == '\r') { if (cmdBuf.length()) handleCmd(cmdBuf); cmdBuf = ""; }
    else if (cmdBuf.length() < 16) cmdBuf += c;
  }
  if (millis() - lastTick < 1000) return;
  lastTick = millis();

  float p = readPressure();
  pFilt = 0.7f * pFilt + 0.3f * p;
  bool betweenFloors;
  int floorNo = floorFrom(pFilt, betweenFloors);
  bool moving = fabsf(accelG() - 1.0f) > 0.05f || fabsf(p - lastP) > 4;
  lastP = p;
  bool doorOpen = digitalRead(DOOR_PIN) == DOOR_OPEN_LEVEL;
  uint32_t now = millis() / 1000;

  // door left open
  if (!doorOpen) {
    if (doorAlerted) ESPLink.printf("{\"t\":\"evt\",\"e\":\"door_closed\",\"floor\":%d,\"open_s\":%lu}\n", floorNo, now - doorOpenedAt);
    doorOpenedAt = now; doorAlerted = false;
  } else if (!doorAlerted && now - doorOpenedAt >= DOOR_ALERT_S) {
    ESPLink.printf("{\"t\":\"evt\",\"e\":\"door_open\",\"floor\":%d,\"open_s\":%lu}\n", floorNo, now - doorOpenedAt);
    doorAlerted = true;
  }
  // stuck between floors
  if (moving || !betweenFloors) { stillSince = now; stuckAlerted = false; }
  else if (!stuckAlerted && now - stillSince >= STUCK_S) {
    ESPLink.printf("{\"t\":\"evt\",\"e\":\"stuck\",\"floor\":%d}\n", floorNo);
    stuckAlerted = true;
  }

  char line[180];
  snprintf(line, sizeof line, "{\"t\":\"tele\",\"floor\":%d,\"between\":%d,\"door\":%d,\"moving\":%d,\"open_s\":%lu,\"dp\":%d,\"p\":%ld}",
           floorNo, betweenFloors, doorOpen, moving, doorOpen ? now - doorOpenedAt : 0UL, (int)(p0 - pFilt), (long)pFilt);
  ESPLink.println(line);
  digitalWrite(PC13, !digitalRead(PC13));      // heartbeat LED
}
