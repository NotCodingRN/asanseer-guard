# Asanseer Guard

Retrofit IoT monitor for elevators in older Egyptian buildings. CIE 448 IoT Systems Engineering, Zewail City, Fall 2026.

Repository: https://github.com/NotCodingRN/asanseer-guard

**Team:** Youssef Mamdouh (202300659), Youssef Zaher Fouda (202300641), Mohamed Alsayed Selim (202300898), Alaa Mohamed Aladdin (202300746).

```
BMP180 + MPU-6050 + door contact ──I²C/GPIO──▶ STM32F401 Black Pill ──UART 115200──▶ ESP32 ──Wi-Fi/MQTT──▶ broker ──▶ web app
                                                 (floor + alert logic)   ◀── commands ──
```

## Repository layout

| Path | What it is |
|---|---|
| `stm32_node/` | STM32 firmware: reads the sensors, decides floor, motion, door-left-open and stuck events, sends JSON lines |
| `esp32_gateway/` | ESP32 firmware: forwards the STM32's lines to MQTT and relays app commands back |
| `esp32_hw_test/` | ESP32 firmware for bench testing without a router: its own Wi-Fi hotspot and web page (live readings, floor calibration), plus the same in the Serial Monitor |
| `esp32_sim800_test/` | SIM800L bench test: SIM, signal, network, test SMS |
| `app/index.html` | Web app: live floor, door and cabin state, Arabic alerts, event log, commands |

## Hardware and wiring

Hole-by-hole breadboard drawings for the main unit, the SIM800L and the door units: `docs/wiring.pdf`.

| Part | Black Pill | ESP32 |
|---|---|---|
| BMP180 and MPU-6050 (shared I²C) | 3V3, G, B6 (SCL), B7 (SDA) | – |
| Magnetic door contact | B0 and G | – |
| UART link (USART2) | A2 (TX) | D32 (RX) |
| UART link | A3 (RX) | D33 (TX) |
| Ground | G | GND |
| Programming | SWD header via ST-Link V2 | Micro-USB |

A9 on our Black Pill is faulty, so the link uses USART2 on A2/A3 instead of USART1.

## Dependencies (versions used for the G2 demo)

| Tool | Version |
|---|---|
| Arduino IDE / arduino-cli | 2.3.10 / 1.5.1 |
| STM32 MCU based boards (STMicroelectronics) | 3.1.0 |
| esp32 (Espressif) | 3.3.12 |
| STM32CubeProgrammer | needed by the STM32 upload (install to the default path) |
| Adafruit BMP085 Library (+ Adafruit BusIO, Unified Sensor) | 1.2.4 (1.17.4, 1.1.15) |
| PubSubClient | 2.8 |
| mqtt.js (browser, loaded from unpkg) | 5.3.5 |

## Setup and run

1. **STM32**: open `stm32_node/stm32_node.ino`. Tools: Board *Generic STM32F4 series*, part *BlackPill F401CC*, Upload *STM32CubeProgrammer (SWD)*, U(S)ART *Enabled (generic 'Serial')*, USB support *None*. Upload with the ST-Link connected.
2. **ESP32**: copy `esp32_gateway/secrets.example.h` to `esp32_gateway/secrets.h` and put in a 2.4 GHz Wi-Fi name and password. Open `esp32_gateway/esp32_gateway.ino`, Board *ESP32 Dev Module*, upload. The Serial Monitor (115200) shows `MQTT connected`, then the STM32's JSON lines.
3. **App**: open `app/index.html` in Chrome on any device with internet. It shows *Gateway online* and the live state.
4. **Bench test without a router**: flash `esp32_hw_test/esp32_hw_test.ino` instead of the gateway. Connect a phone to Wi-Fi `AsanseerGuard` (password `asanseer123`, change it in the sketch) and open `http://192.168.4.1`. If the phone drops the network for having no internet, choose "stay connected" or turn off mobile data. The Serial Monitor (line ending *Newline*) still works too.

### Floor calibration

Put the cabin at a floor, hold still about 3 s, and send `S<name>`, where the name is a whole number from −99 to 99 (`S-1` basement, `S0` ground, `S3` …). On the hardware-test web page, type the name and press **Record here**; in its Serial Monitor, type e.g. `s-1`. Recording an existing name replaces it. Up to 12 floors are kept in the STM32's flash. `L` lists them, `X` deletes all of them (the floor is then estimated from height until you record new ones), `C` is the same as `S0`. A fresh board starts with the five floors measured in our test building (0–4).

## Data contract

STM32 → ESP32: one JSON object per line, 115200 baud 8N1.

| Line | Example | When |
|---|---|---|
| Telemetry | `{"t":"tele","floor":2,"between":0,"door":0,"moving":0,"open_s":0,"dp":94,"p":100306}` | Every second |
| Door left open | `{"t":"evt","e":"door_open","floor":2,"open_s":10}` | Door open ≥ 10 s (60 s in the product) |
| Door closed | `{"t":"evt","e":"door_closed","floor":2,"open_s":34}` | Door closes after an alert |
| Stuck | `{"t":"evt","e":"stuck","floor":2}` | Still and between floors ≥ 20 s |
| Floor saved | `{"t":"evt","e":"floor_set","floor":-1,"p":100450}` | After an `S<name>` command |
| Floor table | `{"t":"floors","n":[-1,0,1],"p":[100450,100400,100355]}` (names, pressures) | At boot, after `L`, and after every change |

ESP32 → STM32 commands (one per line): `S<name>` (−99 … 99), `L`, `X`, `C`. Floor numbers in all messages are these names, so they can be negative.

MQTT (broker `broker.hivemq.com`, site id `zc448-asg-7k2` in both the gateway and the app):

| Topic | Direction | Payload |
|---|---|---|
| `asg/<site>/telemetry` | gateway → app | Telemetry line |
| `asg/<site>/event` | gateway → app | Event line |
| `asg/<site>/status` | gateway → app (retained, last will) | `online` / `offline` |
| `asg/<site>/cmd` | app → gateway | `status` (republish last state), `calibrate` |

## Measured so far

| Check | Result |
|---|---|
| Sensors on I²C | 0x68 (MPU-6050) and 0x77 (BMP180) detected |
| UART link | Both directions working at 115200 |
| Barometer at rest | 3–6 Pa drift |
| Floor calibration, 5 floors | 100400, 100355, 100306, 100262, 100223 Pa (39–49 Pa steps) |

## Reused components

- Arduino cores: STM32duino (STMicroelectronics) and Arduino-ESP32 (Espressif).
- Libraries: Adafruit BMP085 Library, PubSubClient, mqtt.js.
- Public MQTT broker by HiveMQ for development (to be replaced by AWS IoT Core).
- AI assistance (Claude) for code drafting, debugging and documentation; every part was compiled and tested on our hardware by the team.

All application logic (floor calibration and matching, event detection, data contract, gateway and app) is our own work.

## Contributions

| Member | Contribution |
|---|---|
| Youssef Mamdouh (202300659) | [fill in] |
| Youssef Zaher Fouda (202300641) | [fill in] |
| Mohamed Alsayed Selim (202300898) | [fill in] |
| Alaa Mohamed Aladdin (202300746) | [fill in] |

## Known limits (G2)

- Public broker without TLS or login; AWS IoT Core with TLS and per-device certificates is planned for G3.
- Weather drift shifts all saved floor pressures together; re-zeroing at the ground floor is the next firmware change.
- Black Pill USB does not enumerate on our board, so debug output goes through the ESP32.

## Final system (AWS)

STM32 sensors -> main ESP32 -> AWS IoT Core -> Lambda + DynamoDB -> phone app. SMS through the SIM800L is the backup.

| Folder | What it is |
|---|---|
| `stm32_node` | Cabin sensors, emergency button, trips |
| `esp32_main` | Cloud link, SMS, landing doors, dashboard on the "AsanseerGuard" hotspot (copy `secrets.example.h` to `secrets.h`) |
| `door_ground`, `door_first` | Landing door units with a fixed floor; `door_unit` is the same with the floor typed once over serial |
| `aws` | Backend and app. `node aws/deploy.mjs <profile>` deploys, `node --test aws/test.mjs` tests, `node aws/dev.mjs` runs it locally |

The Android app is in `android/` (Kotlin, Jetpack Compose, native screens). GitHub Actions builds and signs it, walks through it on an emulator (`android/smoke.py`), and the APK is under [Releases](https://github.com/NotCodingRN/asanseer-guard/releases/latest). Phone alerts come from a background service that asks AWS every 30 seconds, so no Firebase is needed. Keep `android/.signing/`: updates must be signed with the same key. The web app at the AWS address still works for iPhones.

`aws/.secrets.json` (first passwords) and `esp32_main/aws_certs.h` (device certificate) are private and git-ignored.
The chat (Amazon Nova 2 Lite on Bedrock) only reads live facts, controls nothing, and allows 40 questions a day per account; anything about being trapped or hurt gets a fixed answer.
The maintenance model is unsupervised anomaly detection: it learns the first 30 trips (vibration, jolts, seconds per floor) as a multivariate Gaussian and scores later trips by Mahalanobis distance. It was tested on simulated trips only.
Accounts: house admin, ground floor, first floor. Names, SMS numbers and passwords are changed in the app; the ESP32 keeps a copy of the numbers for when the internet is down.
