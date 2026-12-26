// Asanseer Guard - STM32F401 Black Pill sensor node.
// Reads BMP180 (floor), MPU-6050 (motion) and a magnetic door contact, decides events,
// and sends one JSON line per second to the ESP32 over USART2 (A2 TX -> ESP32 D32, A3 RX <- ESP32 D33).
// Floors are recorded one by one: put the cabin at a floor and send "S<name>", where the name is a
// whole number from -99 to 99 (e.g. S-1 basement, S0 ground, S3). Up to 12 floors, saved in flash.
// Commands (one per line): S<name> record this floor | L list floors | X delete all | C same as S0.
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
const int DOOR_PIN = PB0;           // door contact between PB0 and GND
const int DOOR_OPEN_LEVEL = HIGH;   // flip to LOW if open/closed come out reversed
const uint8_t MPU_ADDR = 0x68;
const uint32_t MAGIC = 0xA5A50006;  // marks valid floor data in flash (bumped when the layout changed)

Uart ESPLink(PA3, PA2);             // RX = A3, TX = A2 (A9 on this board is faulty)
Adafruit_BMP085 bmp;
struct Floor { int32_t n; float p; };   // floor name (e.g. -1, 0, 1) and its pressure in Pa
struct Table { uint32_t magic; int32_t count; Floor f[MAXF]; } tb;   // kept sorted by name, saved to flash as is
// shortcut: measured in our test building on one day; weather shifts them, so re-record the floors on site
const Floor DEFAULTS[] = {{0, 100400}, {1, 100355}, {2, 100306}, {3, 100262}, {4, 100223}};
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
  tb.f[i].p = pFilt = lastP = readPressure(32);              // careful reading for calibration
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
  else if (c == "X") { tb.count = 0; saveFloors(); ESPLink.println("{\"t\":\"evt\",\"e\":\"floors_cleared\"}"); listFloors(); }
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
