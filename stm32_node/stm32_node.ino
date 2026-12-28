// Asanseer Guard - STM32F401 Black Pill sensor node.
// Reads BMP180 (floor), MPU-6050 (vibration), the cabin door contact and the emergency button, decides events,
// and sends one JSON line per second to the ESP32 over USART2 (A2 TX -> ESP32 D32, A3 RX <- ESP32 D33).
// Floors are recorded one by one: put the cabin at a floor and send "S<name>", where the name is a
// whole number from -99 to 99 (e.g. S-1 basement, S0 ground, S3). Up to 12 floors, saved in flash.
// Commands (one per line): S<name> record this floor | L list floors | X delete all | C same as S0.
// Optional 16x2 I2C screen on its own bus: SCL -> B10, SDA -> B3, VCC -> 5V, GND. Keep it off B6/B7 (3.3 V sensors).
// Library: "Adafruit BMP085 Library" (works with BMP180).
// Tools: Board "Generic STM32F4 series", part "BlackPill F401CC",
//        U(S)ART support "Enabled (generic Serial)", USB support "None".
#include <Wire.h>
#include <EEPROM.h>
#include <Adafruit_BMP085.h>

// ---- settings ----
const int MAXF = 12;                // most floors that can be recorded
const float FLOOR_HEIGHT_M = 3.0;   // only used before any floor is calibrated
const uint32_t DOOR_ALERT_S = 10;   // real product: 60 s; short for demos
const uint32_t STUCK_S = 20;        // still and between floors this long = stuck
const int LAST_FLOOR = 1;           // the elevator serves up to here; above it (floor 2 is only for testing) no door, stuck or trip events
const int DOOR_PIN = PB0;           // door contact between PB0 and GND
const int DOOR_OPEN_LEVEL = HIGH;   // flip to LOW if open/closed come out reversed
const int SOS_PIN = PB1;            // emergency button between PB1 and GND
const float MOVE_PA = 6;            // pressure change over 2 s that counts as moving (about 0.25 m/s)
const uint8_t MPU_ADDR = 0x68;
const uint32_t MAGIC = 0xA5A50007;  // marks valid floor data in flash (bump it when DEFAULTS change, or old saved floors win)

Uart ESPLink(PA3, PA2);             // RX = A3, TX = A2 (A9 on this board is faulty)
Adafruit_BMP085 bmp;
TwoWire LcdBus(PB3, PB10);          // SDA, SCL: both pins accept the screen's 5 V pull-ups
uint8_t lcdAddr = 0;                // 0 = no screen found at power-up
uint32_t sosAt = 0;                 // millis() of the last emergency press, for the screen
struct Floor { int32_t n; float p; };   // floor name (e.g. -1, 0, 1) and its pressure in Pa
struct Table { uint32_t magic; int32_t count; Floor f[MAXF]; } tb;   // kept sorted by name, saved to flash as is
// shortcut: measured in the uni elevator on 2026-12-29, then +34 Pa for the weather at 01:16; weather shifts them, so re-record the floors on site
const Floor DEFAULTS[] = {{0, 101050}, {1, 100979}, {2, 100911}};
float p0 = 0, pFilt = 0; // p0 = reference for the uncalibrated fallback
uint32_t doorOpenedAt = 0, stillSince = 0;
bool doorAlerted = false, stuckAlerted = false;
float drift = 0;                    // slow weather change since the floors were recorded, tracked while parked
String cmdBuf;

float readPressure(int n = 8) {     // average n readings to cut noise
  float s = 0;
  for (int i = 0; i < n; i++) s += bmp.readPressure();
  return s / n;
}

void lcdSend(uint8_t b, uint8_t rs) { // one byte as two halves through the PCF8574: RS=1, EN=4, backlight=8
  uint8_t hi = (b & 0xF0) | 8 | rs, lo = (uint8_t)(b << 4) | 8 | rs;
  LcdBus.beginTransmission(lcdAddr);
  LcdBus.write(hi | 4); LcdBus.write(hi); LcdBus.write(lo | 4); LcdBus.write(lo);
  LcdBus.endTransmission();
}

void lcdBegin() {
  LcdBus.begin();
  const uint8_t addrs[] = {0x27, 0x3F}, init[] = {0x33, 0x32, 0x28, 0x0C, 0x06, 0x01};   // 4-bit mode, 2 lines, no cursor, clear
  for (uint8_t a : addrs) { LcdBus.beginTransmission(a); if (!lcdAddr && LcdBus.endTransmission() == 0) lcdAddr = a; }
  if (!lcdAddr) { ESPLink.println("no screen on B10/B3"); return; }
  delay(50);
  for (uint8_t b : init) { lcdSend(b, 0); delay(5); }
}

void lcdLine(int row, const char *text) {   // only writes when the line changes
  static char shown[2][17];
  char t[17];
  snprintf(t, sizeof t, "%-16.16s", text);
  if (!lcdAddr || !strcmp(t, shown[row])) return;
  strcpy(shown[row], t);
  lcdSend(row ? 0xC0 : 0x80, 0);
  for (int i = 0; i < 16; i++) lcdSend(t[i], 1);
}

bool accelG(float &g) {              // magnitude of acceleration in g, false if the sensor does not answer
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(MPU_ADDR, (uint8_t)6) != 6) return false;
  int16_t v[3];
  for (int i = 0; i < 3; i++) { int hi = Wire.read(); v[i] = hi << 8 | Wire.read(); }
  g = sqrtf((float)v[0] * v[0] + (float)v[1] * v[1] + (float)v[2] * v[2]) / 16384.0f;
  return true;
}

void saveFloors() {                 // one flash erase per save (EEPROM.put would erase once per changed byte)
  tb.magic = MAGIC;
  eeprom_buffer_fill();
  for (unsigned i = 0; i < sizeof tb; i++) eeprom_buffered_write_byte(i, ((uint8_t *)&tb)[i]);
  eeprom_buffer_flush();
}

int findFloor(int n) {              // index of floor name n, -1 if not recorded
  for (int i = 0; i < tb.count; i++) if (tb.f[i].n == n) return i;
  return -1;
}

void loadFloors() {
  EEPROM.get(0, tb);
  if (tb.magic != MAGIC || tb.count < 0 || tb.count > MAXF) {   // nothing valid saved: use the measured defaults
    tb.count = sizeof DEFAULTS / sizeof DEFAULTS[0];
    memcpy(tb.f, DEFAULTS, sizeof DEFAULTS);
  }
  int g = findFloor(0);
  if (g >= 0) p0 = tb.f[g].p;
}

void listFloors() {                 // {"t":"floors","n":[-1,0,1],"p":[100450,100400,100355]}
  ESPLink.print("{\"t\":\"floors\",\"n\":[");
  for (int i = 0; i < tb.count; i++) { if (i) ESPLink.print(','); ESPLink.print(tb.f[i].n); }
  ESPLink.print("],\"p\":[");
  for (int i = 0; i < tb.count; i++) { if (i) ESPLink.print(','); ESPLink.print((long)tb.f[i].p); }
  ESPLink.println("]}");
}

bool validName(const String &a) {   // "-99".."99", digits only after an optional minus
  int i = a.startsWith("-") ? 1 : 0;
  if ((int)a.length() <= i || (int)a.length() > i + 2) return false;
  for (unsigned k = i; k < a.length(); k++) if (!isDigit(a[k])) return false;
  return true;
}

void recordFloor(int n) {
  int i = findFloor(n);
  if (i < 0) {                      // new name: insert keeping the list sorted by name
    if (tb.count >= MAXF) { ESPLink.println("floor list full - delete all (X) first"); return; }
    i = tb.count++;
    while (i > 0 && tb.f[i - 1].n > n) { tb.f[i] = tb.f[i - 1]; i--; }
    tb.f[i].n = n;
  }
  pFilt = readPressure(32);         // careful reading for calibration
  if (tb.count == 1) drift = 0;     // first floor of a new table: start from today's weather
  tb.f[i].p = pFilt - drift;        // keep all floors relative to the same weather
  if (n == 0) p0 = tb.f[i].p;
  saveFloors();
  ESPLink.printf("{\"t\":\"evt\",\"e\":\"floor_set\",\"floor\":%d,\"p\":%ld}\n", n, (long)tb.f[i].p);
  listFloors();
}

void handleCmd(String c) {
  c.trim(); c.toUpperCase();
  if (c == "C") c = "S0";
  if (c.startsWith("S")) {
    if (!validName(c.substring(1))) { ESPLink.println("bad floor name - use S-99..S99, e.g. S-1"); return; }
    recordFloor(c.substring(1).toInt());
  } else if (c == "L") listFloors();
  else if (c == "X") { tb.count = 0; drift = 0; saveFloors(); ESPLink.println("{\"t\":\"evt\",\"e\":\"floors_cleared\"}"); listFloors(); }
  else ESPLink.println("unknown command - use S<name>, L, X");
}

// Nearest recorded floor; "between" when farther than 35% of the gap to the closest other floor.
int floorFrom(float p, bool &between) {
  if (tb.count == 0) {              // nothing recorded: estimate from height above p0
    float steps = (p0 - p) / (12.0f * FLOOR_HEIGHT_M);  // about 12 Pa per metre
    int f = (int)lroundf(steps);
    between = fabsf(steps - f) > 0.35f;
    return f;
  }
  int best = 0;
  for (int i = 1; i < tb.count; i++) if (fabsf(p - tb.f[i].p) < fabsf(p - tb.f[best].p)) best = i;
  float gap = 1e9;
  for (int i = 0; i < tb.count; i++) if (i != best) gap = fminf(gap, fabsf(tb.f[i].p - tb.f[best].p));
  if (gap > 1e8) gap = 12.0f * FLOOR_HEIGHT_M;   // only one floor recorded so far
  between = fabsf(p - tb.f[best].p) > 0.35f * gap;
  return tb.f[best].n;
}

void setup() {
  ESPLink.begin(115200);                     // to ESP32
  Wire.setSCL(PB6); Wire.setSDA(PB7); Wire.begin();
  pinMode(DOOR_PIN, INPUT_PULLUP);
  pinMode(SOS_PIN, INPUT_PULLUP);
  pinMode(PC13, OUTPUT);
  lcdBegin();
  if (!bmp.begin(BMP085_ULTRAHIGHRES)) ESPLink.println("BMP180 not found - check wiring");
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x6B); Wire.write(0); Wire.endTransmission();  // wake MPU-6050
  pFilt = p0 = readPressure(32);
  loadFloors();
  // shortcut: assume the cabin is parked at the nearest floor at power-up and take the rest as weather; wrong if the
  // weather moved more than half a floor (about 35 Pa) while it was off, then re-record or add a sensor fixed at ground
  bool off;
  int near = findFloor(floorFrom(pFilt, off));
  if (near >= 0) {
    drift = pFilt - tb.f[near].p;
    ESPLink.printf("start: %ld Pa, taken as floor %ld, %ld Pa off\n", (long)pFilt, (long)tb.f[near].n, (long)drift);
  }
  listFloors();
}

int floorNo = 0;
bool betweenFloors = false;

void checkSos() {                   // one event per press, held for 50 ms, at most one every 5 s
  static uint32_t downAt = 0, sentAt = 0;
  static bool sent = false;
  if (digitalRead(SOS_PIN) == HIGH) { downAt = 0; sent = false; return; }
  if (!downAt) downAt = millis() | 1;
  if (sent || millis() - downAt < 50 || (sentAt && millis() - sentAt < 5000)) return;
  sent = true; sosAt = sentAt = millis() | 1;
  ESPLink.printf("{\"t\":\"evt\",\"e\":\"sos\",\"floor\":%d,\"between\":%d}\n", floorNo, betweenFloors);
}

void loop() {
  static uint32_t lastTick = 0, lastMpu = 0, lastBmp = 0;
  static float pSum = 0, gSum = 0, g2Sum = 0, gMin = 99, gMax = 0;
  static int pN = 0, gN = 0;
  while (ESPLink.available()) {              // commands from the ESP32, one per line
    char c = ESPLink.read();
    if (c == '\n' || c == '\r') { if (cmdBuf.length()) handleCmd(cmdBuf); cmdBuf = ""; }
    else if (cmdBuf.length() < 16) cmdBuf += c;
  }
  checkSos();
  if (millis() - lastMpu >= 10) {            // vibration: about 75 samples a second
    lastMpu = millis();
    float g;
    if (accelG(g)) { gSum += g; g2Sum += g * g; gN++; gMin = fminf(gMin, g); gMax = fmaxf(gMax, g); }
  }
  if (millis() - lastBmp >= 125) { lastBmp = millis(); pSum += bmp.readPressure(); pN++; }   // blocks about 30 ms
  if (millis() - lastTick < 1000 || pN == 0) return;
  lastTick = millis();

  float p = pSum / pN;
  int vib = 0;                               // RMS vibration around the mean, in thousandths of g
  if (gN > 1) { float m = gSum / gN; vib = (int)lroundf(1000 * sqrtf(fmaxf(0, g2Sum / gN - m * m))); }
  int jolt = gN ? (int)lroundf(500 * (gMax - gMin)) : 0;   // half of peak to peak
  bool mpuOk = gN > 0;
  gMin = 99; gMax = 0;
  pSum = gSum = g2Sum = 0; pN = gN = 0;

  static float p1 = p, p2 = p;               // readings 1 s and 2 s ago
  bool moving = fabsf(p - p2) > MOVE_PA;     // pressure only: passengers shake the cabin but do not move it
  p2 = p1; p1 = p;
  pFilt = moving ? p : 0.7f * pFilt + 0.3f * p;
  floorNo = floorFrom(pFilt - drift, betweenFloors);
  bool doorOpen = digitalRead(DOOR_PIN) == DOOR_OPEN_LEVEL;
  uint32_t now = millis() / 1000;

  // one "trip" event per ride: from, to, seconds and the average vibration and strongest jolt while moving
  static int restFloor = floorNo;
  static uint32_t tripStart = 0, tripEnd = 0, vibSum = 0, vibN = 0, joltMax = 0, parkedFor = 0;
  if (moving) {
    if (!tripStart) { tripStart = now | 1; vibSum = vibN = joltMax = 0; }
    tripEnd = now; vibSum += vib; vibN++; joltMax = max(joltMax, (uint32_t)jolt); parkedFor = 0;
  } else {
    parkedFor++;
    if (parkedFor >= 4 && !betweenFloors) {
      if (tripStart && floorNo != restFloor && floorNo <= LAST_FLOOR && restFloor <= LAST_FLOOR)
        ESPLink.printf("{\"t\":\"evt\",\"e\":\"trip\",\"from\":%d,\"to\":%d,\"s\":%lu,\"v\":%lu,\"pk\":%lu}\n",
                       restFloor, floorNo, (unsigned long)(tripEnd - tripStart + 1), (unsigned long)(vibN ? vibSum / vibN : 0), (unsigned long)joltMax);
      tripStart = 0; restFloor = floorNo;
      int i = findFloor(floorNo);
      if (i >= 0) drift += 0.01f * (pFilt - drift - tb.f[i].p);   // follow the weather while parked at a known floor
    }
  }

  // door left open
  if (!doorOpen || floorNo > LAST_FLOOR) {
    if (doorAlerted) ESPLink.printf("{\"t\":\"evt\",\"e\":\"door_closed\",\"floor\":%d,\"open_s\":%lu}\n", floorNo, now - doorOpenedAt);
    doorOpenedAt = now; doorAlerted = false;
  } else if (!doorAlerted && now - doorOpenedAt >= DOOR_ALERT_S) {
    ESPLink.printf("{\"t\":\"evt\",\"e\":\"door_open\",\"floor\":%d,\"open_s\":%lu}\n", floorNo, now - doorOpenedAt);
    doorAlerted = true;
  }
  // stuck between floors
  if (moving || !betweenFloors || floorNo > LAST_FLOOR) { stillSince = now; stuckAlerted = false; }
  else if (!stuckAlerted && now - stillSince >= STUCK_S) {
    ESPLink.printf("{\"t\":\"evt\",\"e\":\"stuck\",\"floor\":%d}\n", floorNo);
    stuckAlerted = true;
  }

  char line[200];
  snprintf(line, sizeof line, "{\"t\":\"tele\",\"floor\":%d,\"between\":%d,\"door\":%d,\"moving\":%d,\"open_s\":%lu,\"p\":%ld,\"v\":%d,\"mpu\":%d}",
           floorNo, betweenFloors, doorOpen, moving, doorOpen ? now - doorOpenedAt : 0UL, (long)pFilt, vib, mpuOk);
  ESPLink.println(line);
  if (sosAt && millis() - sosAt < 30000) { lcdLine(0, "EMERGENCY"); lcdLine(1, "Button pressed"); }
  else {
    char fl[17];
    snprintf(fl, sizeof fl, "Floor %d", floorNo);
    lcdLine(0, moving ? "Moving..." : betweenFloors ? "Between floors" : floorNo == 0 ? "Ground floor" : floorNo == 1 ? "First floor" : fl);
    lcdLine(1, floorNo > LAST_FLOOR ? "Out of reach" : doorOpen ? "Door open" : "Door closed");
  }
  digitalWrite(PC13, !digitalRead(PC13));      // heartbeat LED
}
