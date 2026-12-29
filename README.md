# Asanseer Guard

Retrofit IoT monitor for elevators in older Egyptian buildings: which floor the cabin is on, which door was left open, emergency alerts and early signs of wear. It is never wired into the elevator's controller or safety circuit.

CIE 448 IoT Systems Engineering, Zewail City, Fall 2026.

**Team:** Youssef Mamdouh (202300659), Youssef Zaher Fouda (202300641), Mohamed Alsayed Selim (202300898), Alaa Mohamed Aladdin (202300746).

**Android app:** [download the APK](https://github.com/NotCodingRN/asanseer-guard/releases/latest/download/Asanseer-Guard.apk)

```
cabin sensors --I2C/GPIO--> STM32F401 --UART--> main ESP32 --MQTT over TLS--> AWS IoT Core --> Lambda + DynamoDB --> phone app
                                                 ^       \
                    2 door ESP32s --ESP-NOW------+        +--> SIM800L (SMS, emergencies only)
```

## Repository layout

| Folder | What it is |
|---|---|
| `stm32_node` | Cabin node: floor, movement, door, stuck, trips, emergency button, 16x2 screen |
| `esp32_main` | Main unit: cloud link, landing doors, SMS, dashboard on its own hotspot |
| `door_ground`, `door_first` | Landing door units. `door_unit` is the same with the floor typed once over serial |
| `aws` | Backend, web app, deploy script and tests |
| `android` | Native Android app (Kotlin, Jetpack Compose) |
| `docs/schematic.png`, `docs/wiring.pdf` | Circuit schematic and breadboard drawings |
| `calibrate_esp32`, `esp32_sim800_test`, `link_test_*`, `sensor_test_*` | Bench tests |
| `esp32_gateway`, `esp32_hw_test`, `app` | Earlier versions from the G2 prototype, not used in the final system |

## Wiring

![Schematic](docs/schematic.png)

| Part | Connects to |
|---|---|
| BMP180 and MPU-6050 | STM32 3V3, G, B6 (SCL), B7 (SDA) |
| Cabin door contact | STM32 B0 and G |
| Emergency button | STM32 B1 and G |
| 16x2 I2C screen (optional) | STM32 5V, G, B10 (SCL), B3 (SDA) |
| STM32 to main ESP32 | A2 to D32, A3 to D33, G to GND |
| SIM800L | TXD to ESP32 D26. ESP32 D27 through 1 k to RXD, with 10 k from RXD to GND. GND to GND |
| Landing door contact | D27 and GND of that floor's door ESP32 |

**The SIM800L needs its own 3.7 to 4.2 V supply that can give 2 A**, with 1000 uF beside it. We use a separate power bank with one 1N4007 diode in series, which gives 4.1 to 4.3 V at the module. It restarts again and again on a laptop USB port. Never give it 5 V directly.

## Setup

### 1. Tools

| Tool | Version we used |
|---|---|
| Arduino IDE | 2.3.10 |
| STM32 MCU based boards (STMicroelectronics) | 3.1.0, plus STM32CubeProgrammer |
| esp32 (Espressif) | 3.3.12 |
| Adafruit BMP085 Library | 1.2.4 |
| PubSubClient | 2.8 |
| Node.js and AWS CLI | only for the backend; Node 22 or newer |

### 2. Backend

1. Set up an AWS CLI profile, then run `node aws/deploy.mjs <profile>`.
2. It creates the cloud resources, `esp32_main/aws_certs.h` (the device certificate) and `aws/.secrets.json` (first passwords). Both files are private and git-ignored.
3. Open the printed address to sign in as admin, ground floor or first floor.

To try the app without AWS or hardware: `node aws/dev.mjs`, then open http://localhost:8080 (password `password`).

### 3. Boards

1. **STM32:** open `stm32_node`. Board *Generic STM32F4 series*, part *BlackPill F401CC*, upload *STM32CubeProgrammer (SWD)*, U(S)ART *Enabled (generic 'Serial')*, USB *None*. Upload with the ST-Link.
2. **Main ESP32:** copy `esp32_main/secrets.example.h` to `secrets.h` and fill in a 2.4 GHz Wi-Fi, a hotspot password and the phone numbers. Board *ESP32 Dev Module*, upload.
3. **Door ESP32s:** upload `door_ground` to one and `door_first` to the other. If open and closed come out reversed, swap `HIGH` and `LOW` in `loop()`; our first-floor contact needed this.
4. The main unit's Serial Monitor (115200) should show `cloud: connected`.

Without internet, join the Wi-Fi `AsanseerGuard` and open http://192.168.4.1 for the local dashboard.

### 4. Record the floors

Put the cabin at a floor, wait about 3 s and send `S<floor>` from the app (admin): `S0` for ground, `S1` for first. Do this on site, because the stored defaults belong to our test building.

## Messages

STM32 to ESP32, one JSON object per line:

| Message | Example |
|---|---|
| Live state, every second | `{"t":"tele","floor":1,"between":0,"door":0,"moving":0,"open_s":0,"p":100979,"v":2,"mpu":1}` |
| Door left open, closed again | `{"t":"evt","e":"door_open","floor":1,"open_s":10}`, `door_closed` |
| Stuck between floors | `{"t":"evt","e":"stuck","floor":0}` |
| Emergency button | `{"t":"evt","e":"sos","floor":1,"between":0}` |
| Trip | `{"t":"evt","e":"trip","from":0,"to":1,"s":9,"v":20,"pk":61}` (seconds, average vibration and strongest jolt in mg) |
| Saved floors | `{"t":"floors","n":[0,1],"p":[101050,100979]}` |

The main ESP32 adds landing door events (`"landing":1`), `shaft_open` (landing door open while the cabin is elsewhere), `door_lost` and a timestamp. It publishes to `asg/<site>/up` and listens on `asg/<site>/cmd`. Floor commands are `S<floor>`, `L` (list) and `X` (delete all).

## Machine learning model

The maintenance warning is unsupervised anomaly detection, in `aws/src/core.mjs` (`learn` and `health`).

1. Each trip gives three features: average vibration, strongest jolt and seconds per floor.
2. The first 30 trips train a multivariate Gaussian (mean and covariance) for that one elevator.
3. Each later trip gets its squared Mahalanobis distance from normal. Only changes for the worse count.
4. A smoothed score above 11.3 (99% point of chi-square, 3 features) raises one maintenance warning. The admin can restart the learning after a repair.

On simulated trips (`node aws/model_eval.mjs`) it catches every elevator that rides 40% rougher, within about 7 trips, but only 1 in 200 at 20% rougher. It has not learned from real trips yet.

## Tests

| Command | What it checks |
|---|---|
| `node --test aws/test.mjs` | 20 backend tests: alerts, accounts, limits, maintenance model, chat |
| `node aws/chat_eval.mjs <profile>` | 20 scripted chat questions against the real model |
| `node aws/model_eval.mjs` | How large a change the maintenance model can catch (simulated trips) |
| GitHub Actions | Builds the Android app and walks through it on an emulator |

## Known limits

- No battery or mains-loss detection yet, so a power cut stops the monitor.
- The maintenance model was tested on simulated trips only. It learns from the first 30 real trips. Trips are recorded only between ground and first floor (`LAST_FLOOR` in `stm32_node`).
- Weather shifts all floor pressures together. The node corrects slowly while parked; after a long time off, record the floors again.
- Door unit messages over ESP-NOW are not signed.
- The Android app checks for alerts every 30 seconds.
- It adds to the elevator's own alarm and the emergency services. It does not replace them.

## Contributions

All four members contributed equally.

| Member | Contribution |
|---|---|
| Youssef Mamdouh (202300659) | 10/10 |
| Youssef Zaher Fouda (202300641) | 10/10 |
| Mohamed Alsayed Selim (202300898) | 10/10 |
| Alaa Mohamed Aladdin (202300746) | 10/10 |

## Reused work and AI use

STM32duino and Arduino-ESP32 cores, Adafruit BMP085 Library, PubSubClient, Jetpack Compose and the AWS SDK.

Claude (Anthropic) drafted most of the code and documentation and ran the automated tests. The team chose the problem, built and soldered the hardware, uploaded the firmware and ran the hardware tests.
