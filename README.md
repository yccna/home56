# RoomCC ESP8266

ESP8266 firmware for a server-room temperature and humidity monitor. It reads a DHT22 sensor, publishes JSON readings to an MQTT broker, and can download firmware updates from an HTTP OTA server.

## Hardware

- ESP8266 ESP-12E board
- DHT22 sensor
- DHT22 data pin: `D2` / GPIO2
- PlatformIO board environment: `esp12e`

## Features

- Automatic connection to three configured Wi-Fi networks
- MQTT publishing every 10 seconds
- DHT22 temperature, humidity, and heat-index readings
- Fire-risk status: `NORMAL`, `WARNING`, or `CRITICAL`
- MQTT status query over `home/status`
- OTA firmware version checking at startup and every 6 hours
- OTA download only when the server version is newer

## Wi-Fi Configuration

Wi-Fi credentials are kept in the ignored local file `include/secrets.h`. Start
by copying `include/secrets.example.h` to `include/secrets.h`, then fill in the
three SSIDs and passwords. The credentials are compiled into the firmware but
the local secrets file is excluded from Git:

```cpp
#define WIFI_SSID_1 "your-wifi-name"
#define WIFI_PASSWORD_1 "your-password"
#define WIFI_SSID_2 "your-wifi-name"
#define WIFI_PASSWORD_2 "your-password"
#define WIFI_SSID_3 "your-wifi-name"
#define WIFI_PASSWORD_3 "your-password"
```

Each network has three attempts and a 10-second timeout. If all networks fail, the ESP8266 restarts.

Do not commit real passwords to a public repository.

## MQTT Configuration

The default MQTT configuration is:

- Broker: `103.10.231.139`
- Port: `5683`
- Sensor publish topic: `home/sensor`
- Status command and response topic: `home/status`
- Client ID: `ESP8266_home_Node`
- Publish interval: 10 seconds

Sensor payload:

```json
{
  "room": "HOME56/136",
  "device": "ESP8266_Lolin",
  "temperature": 33.25,
  "humidity": 48.5,
  "heat_index": 34.1,
  "fire_risk": "WARNING (เฝ้าระวังอุณหภูมิสูง)",
  "alert": true
}
```

Publish `status` or `get_status` to `home/status` to request a status response:

```json
{
  "status": "connected",
  "wifi_connected": true,
  "ip": "192.168.1.100",
  "version": "1.0.3"
}
```

## OTA Firmware Updates

OTA configuration is compiled into `src/main.cpp`:

```cpp
#define FIRMWARE_VERSION "1.0.3"

const char* otaHost = "103.10.231.139";
const uint16_t otaPort = 5680;
const char* otaVersionPath = "/home/esp8266/firmware/version.txt";
const char* otaFirmwarePath = "/home/esp8266/firmware/firmware.bin";
```

The OTA server must provide:

```text
http://103.10.231.139:5680/home/esp8266/firmware/version.txt
http://103.10.231.139:5680/home/esp8266/firmware/firmware.bin
```

`version.txt` contains only the server firmware version:

```text
1.0.3
```

`firmware.bin` must be a valid ESP8266 firmware binary built for this board.

OTA behavior:

1. The ESP8266 downloads `version.txt`.
2. It compares the server version with `FIRMWARE_VERSION` using semantic major/minor/patch numbers.
3. If the server version is newer, it downloads `firmware.bin`.
4. If the versions are equal or the server version is older, no firmware is downloaded.
5. OTA checks run at startup and every 6 hours.
6. After a successful update, ESP8266HTTPUpdate restarts the board.

When releasing a newer firmware, update all matching values:

- Set `FIRMWARE_VERSION` in `src/main.cpp`
- Upload the new binary as `firmware.bin`
- Set `version.txt` to the matching version
- Rebuild and flash the firmware containing the new version

## Fire-Risk Rules

| Condition | Result |
| --- | --- |
| Temperature >= 40 C, or temperature >= 35 C and humidity < 25% | `CRITICAL` |
| Temperature >= 32 C and not critical | `WARNING` |
| Otherwise | `NORMAL` |

`alert` is `true` whenever temperature is at least 32 C.

## Configuration and Reset

The current firmware uses compiled-in configuration values in `src/main.cpp`. It does not create or read `/config.json` through LittleFS.

To change Wi-Fi, MQTT, or OTA settings, edit the constants in `src/main.cpp`, rebuild the firmware, and upload it to the ESP8266.

There is currently no MQTT `factory_reset` command or BOOT-button configuration reset in this firmware.

## Dependencies

Defined in `platformio.ini`:

- PubSubClient
- Adafruit DHT sensor library
- ArduinoJson
- ESP8266 HTTP and OTA libraries from the ESP8266 Arduino framework

## Build and Upload

Build the firmware:

```text
pio run
```

Upload by serial:

```text
pio run --target upload
```

Clean the build:

```text
pio run --target clean
```

You can also use the Build and Upload tasks from PlatformIO in VS Code.

## Serial Output

Open the PlatformIO Serial Monitor at `115200` baud to view:

- Wi-Fi connection status
- MQTT connection status
- DHT22 readings and MQTT payloads
- OTA version checks
- OTA download progress and errors