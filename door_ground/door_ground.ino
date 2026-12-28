// Asanseer Guard - landing door unit, ground floor (floor 0).
// Door contact between D27 and GND (closed door = contact closed = LOW).
// The floor is fixed below; nothing to type.
// It finds the main unit by its hotspot name, then talks to it over ESP-NOW (no router, no password).
// shortcut: packets are not signed, so someone nearby could fake a door; add an ESP-NOW key before a real install.
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

const char* MAIN_SSID = "AsanseerGuard";       // must match AP_SSID in esp32_main
const int DOOR_PIN = 27, LED = 2;
const int FLOOR = 0;                          // ground floor
struct __attribute__((packed)) DoorMsg { uint32_t magic; int8_t floor; uint8_t open; };   // same in esp32_main
const uint32_t MAGIC = 0xA56D0001;

int fails = 0;
bool linked = false;
uint8_t mainMac[6];
volatile int ack = -1;                          // -1 waiting, 1 delivered, 0 failed

void onSent(const wifi_tx_info_t*, esp_now_send_status_t st) { ack = st == ESP_NOW_SEND_SUCCESS; }

bool findMain() {                               // the main unit's channel follows the router, so look it up
  if (linked) esp_now_del_peer(mainMac);
  linked = false;
  int n = WiFi.scanNetworks(), best = -1;
  for (int i = 0; i < n; i++) if (WiFi.SSID(i) == MAIN_SSID && (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best))) best = i;
  if (best < 0) { Serial.println("main unit not found, trying again"); WiFi.scanDelete(); return false; }
  memcpy(mainMac, WiFi.BSSID(best), 6);
  int ch = WiFi.channel(best);
  WiFi.scanDelete();
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, mainMac, 6);
  peer.ifidx = WIFI_IF_STA;                     // channel 0 = the current one
  linked = esp_now_add_peer(&peer) == ESP_OK;
  Serial.printf("main unit on channel %d: %s\n", ch, linked ? "linked" : "error");
  fails = 0;
  return linked;
}

bool sendState(bool open) {
  DoorMsg m = {MAGIC, (int8_t)FLOOR, open};
  ack = -1;
  if (esp_now_send(mainMac, (uint8_t*)&m, sizeof m) != ESP_OK) return false;
  for (unsigned long t = millis(); ack < 0 && millis() - t < 200;) delay(1);
  return ack == 1;
}

void setup() {
  Serial.begin(115200);
  pinMode(DOOR_PIN, INPUT_PULLUP);
  pinMode(LED, OUTPUT);
  WiFi.mode(WIFI_STA);
  esp_now_init();
  esp_now_register_send_cb(onSent);
  Serial.println("\nDoor unit: ground floor");
}

void loop() {
  static bool last = digitalRead(DOOR_PIN), stable = last, dirty = true;   // dirty = tell the main unit now
  static unsigned long changedAt = 0, sentAt = 0, scannedAt = 0;
  bool open = digitalRead(DOOR_PIN) == HIGH;
  if (open != last) { last = open; changedAt = millis(); }
  if (open != stable && millis() - changedAt > 50) { stable = open; dirty = true; Serial.println(open ? "door OPEN" : "door closed"); }
  digitalWrite(LED, stable);
  if (!linked || fails >= 5) {
    if (scannedAt && millis() - scannedAt < 5000) return;
    bool ok = findMain(); scannedAt = millis();
    if (!ok) return;
    dirty = true;
  }
  // send at once on a change, then every 5 s; after a failed send try again in 0.3 s
  if (dirty || millis() - sentAt > (fails ? 300UL : 5000UL)) {
    dirty = false; sentAt = millis();
    if (sendState(stable)) { fails = 0; Serial.println(stable ? "delivered: OPEN" : "delivered: closed"); }
    else { fails++; Serial.println("not delivered"); }
  }
}
