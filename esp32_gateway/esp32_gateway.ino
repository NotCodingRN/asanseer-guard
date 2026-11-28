// Asanseer Guard - ESP32 Wi-Fi gateway.
// Reads JSON lines from the STM32 on Serial2 (RX2/GPIO16 <- STM32 TX, TX2/GPIO17 -> STM32 RX) and publishes them over MQTT.
// Commands from the app arrive on asg/<SITE>/cmd: "status" (republish last state) or "calibrate" (re-zero floor).
// Library: "PubSubClient" by Nick O'Leary.
// shortcut: public broker with no TLS or login, fine for the demo; move to HiveMQ Cloud / AWS IoT with TLS for G3.
#include <WiFi.h>
#include <PubSubClient.h>

#include "secrets.h"                          // copy secrets.example.h to secrets.h and fill in your Wi-Fi (secrets.h is not committed)
const char* SITE = "zc448-asg-7k2";          // must match SITE in app/index.html
const char* BROKER = "broker.hivemq.com";

WiFiClient net;
PubSubClient mqtt(net);
String topic(const char* leaf) { return String("asg/") + SITE + "/" + leaf; }
String lastTele, buf;

void onCommand(char*, byte* payload, unsigned int len) {
  String cmd;                                   // payload is not null-terminated, so copy exactly len bytes
  for (unsigned int i = 0; i < len; i++) cmd += (char)payload[i];
  if (cmd == "status" && lastTele.length()) mqtt.publish(topic("telemetry").c_str(), lastTele.c_str());
  if (cmd == "calibrate") Serial2.println("C");   // STM32 reads one command per line
}

void connectAll() {
  while (WiFi.status() != WL_CONNECTED) { delay(300); Serial.print('.'); }
  while (!mqtt.connected()) {
    String id = String("asg-gw-") + String((uint32_t)ESP.getEfuseMac(), HEX);
    // last will: the app shows "gateway offline" if the ESP32 drops
    if (mqtt.connect(id.c_str(), topic("status").c_str(), 1, true, "offline")) {
      mqtt.publish(topic("status").c_str(), "online", true);
      mqtt.subscribe(topic("cmd").c_str());
      Serial.println("\nMQTT connected");
    } else delay(2000);
  }
}

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, 16, 17);  // RX = RX2 (GPIO16), TX = TX2 (GPIO17)
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  mqtt.setServer(BROKER, 1883);
  mqtt.setCallback(onCommand);
  mqtt.setBufferSize(512);
}

void loop() {
  if (!mqtt.connected()) connectAll();
  mqtt.loop();
  while (Serial2.available()) {
    char c = Serial2.read();
    if (c == '\n') {
      buf.trim();
      if (buf.startsWith("{")) {                       // ignore partial lines after a reset
        bool event = buf.indexOf("\"t\":\"evt\"") > 0;
        if (!event) lastTele = buf;
        mqtt.publish(topic(event ? "event" : "telemetry").c_str(), buf.c_str());
        Serial.println(buf);
      }
      buf = "";
    } else if (buf.length() < 300) buf += c;
  }
}
