#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <PubSubClient.h>
#include <DHT.h>
#include <ArduinoJson.h>
#include <ESP8266HTTPUpdate.h>
#include <ESP8266httpUpdate.h>
#include <ESP8266HTTPClient.h>
#include <secrets.h>

// 1. ตั้งค่าเครือข่าย Wi-Fi
const char* wifiSsid1 = WIFI_SSID_1;
const char* wifiPassword1 = WIFI_PASSWORD_1;
const char* wifiSsid2 = WIFI_SSID_2;
const char* wifiPassword2 = WIFI_PASSWORD_2;
const char* wifiSsid3 = WIFI_SSID_3;
const char* wifiPassword3 = WIFI_PASSWORD_3;
const uint8_t wifiAttemptsPerNetwork = 3;
const unsigned long wifiAttemptTimeoutMs = 10000;

// 2. ตั้งค่าเซิร์ฟเวอร์ Node-RED MQTT Broker
const char* mqtt_server = "public_IP";
const int mqtt_port = 1883;
//const char* mqtt_server = "local_IP";
//const int mqtt_port = 1883;
const char* mqtt_topic = "home/sensor";
const char* mqtt_status_topic = "home/status";
const char* mqtt_client_id = "ESP8266_home_Node";
const uint8_t mqttMaxAttempts = 3;

// 3. ตั้งค่าเซนเซอร์ DHT22
#define DHTPIN D2       // GPIO2 บนบอร์ด ESP8266 Lolin
#define DHTTYPE DHT22
DHT dht(DHTPIN, DHTTYPE);

WiFiClient espClient;
PubSubClient client(espClient);

unsigned long lastMsgTime = 0;
const long interval = 10000; // ส่งข้อมูลทุกๆ 10 วินาที (สำหรับ Real-time monitoring)

#define FIRMWARE_VERSION "1.0.1"

const char* otaHost = "public_IP";
const uint16_t otaPort = 80;
const char* otaVersionPath = "/home/esp8266/firmware/version.txt";
const char* otaFirmwarePath = "/home/esp8266/firmware/firmware.bin";
const unsigned long otaCheckIntervalMs = 6UL * 60UL * 60UL * 1000UL;
unsigned long lastOtaCheckMs = 0;

bool tryConnectToWifi(const char* ssid, const char* password) {
  for (uint8_t attempt = 1; attempt <= wifiAttemptsPerNetwork; ++attempt) {
    Serial.printf("Connecting to Wi-Fi '%s' (attempt %u/%u)...\n",
                  ssid, attempt, wifiAttemptsPerNetwork);
    WiFi.disconnect();
    delay(100);
    WiFi.begin(ssid, password);

    unsigned long attemptStarted = millis();
    while (WiFi.status() != WL_CONNECTED &&
           millis() - attemptStarted < wifiAttemptTimeoutMs) {
      delay(500);
      Serial.print(".");
    }

    if (WiFi.status() == WL_CONNECTED) {
      Serial.println("\nWi-Fi connected!");
      Serial.print("SSID: ");
      Serial.println(ssid);
      Serial.print("IP Address: ");
      Serial.println(WiFi.localIP());
      return true;
    }

    Serial.println("\nConnection attempt failed.");
  }

  return false;
}

void setup_wifi() {
  WiFi.mode(WIFI_STA);

  while (WiFi.status() != WL_CONNECTED) {
    if (tryConnectToWifi(wifiSsid1, wifiPassword1)) {
      return;
    }

    if (tryConnectToWifi(wifiSsid2, wifiPassword2)) {
      return;
    }

    if (tryConnectToWifi(wifiSsid3, wifiPassword3)) {
      return;
    }

    Serial.println("All three Wi-Fi networks failed; restarting ESP8266.");
    delay(1000);
    ESP.restart();
    return;
  }
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, mqtt_status_topic) != 0) {
    return;
  }

  String command;
  command.reserve(length);
  for (unsigned int index = 0; index < length; ++index) {
    command += static_cast<char>(payload[index]);
  }
  command.trim();

  if (command != "status" && command != "get_status") {
    return;
  }

  bool wifiConnected = WiFi.status() == WL_CONNECTED;
  JsonDocument status;
  status["status"] = wifiConnected ? "connected" : "disconnected";
  status["wifi_connected"] = wifiConnected;
  status["ip"] = wifiConnected ? WiFi.localIP().toString() : "";
  status["version"] = FIRMWARE_VERSION;

  char jsonBuffer[128];
  serializeJson(status, jsonBuffer);
  client.publish(mqtt_status_topic, jsonBuffer);
}

void reconnect_mqtt() {
  for (uint8_t attempt = 1; attempt <= mqttMaxAttempts; ++attempt) {
    Serial.printf("Attempting MQTT connection to %s:%d (attempt %u/%u)...",
                  mqtt_server, mqtt_port, attempt, mqttMaxAttempts);

    if (client.connect(mqtt_client_id)) {
      Serial.println("connected!");
      if (client.subscribe(mqtt_status_topic)) {
        Serial.printf("Subscribed to MQTT status topic: %s\n", mqtt_status_topic);
      } else {
        Serial.println("Failed to subscribe to MQTT status topic.");
      }
      return;
    }

    Serial.print("failed, rc=");
    Serial.println(client.state());
    if (attempt < mqttMaxAttempts) {
      Serial.println("Retrying in 5 seconds.");
      delay(5000);
    }
  }

  Serial.println("MQTT connection failed after all attempts; restarting ESP8266.");
  delay(1000);
  ESP.restart();
}

// ฟังก์ชันประเมินความเสี่ยงไฟไหม้และสถานะแจ้งเตือน
String evaluateFireRisk(float temp, float hum) {
  if (temp >= 40.0 || (temp >= 35.0 && hum < 25.0)) {
    return "CRITICAL (เสี่ยงสูงมาก)";
  } else if (temp >= 32.0) {
    return "WARNING (เฝ้าระวังอุณหภูมิสูง)";
  } else {
    return "NORMAL (ปกติ)";
  }
}

bool parseFirmwareVersion(const String& version, int& major, int& minor, int& patch) {
  int firstDot = version.indexOf('.');
  int secondDot = version.indexOf('.', firstDot + 1);

  if (firstDot <= 0 || secondDot <= firstDot + 1) {
    return false;
  }

  major = version.substring(0, firstDot).toInt();
  minor = version.substring(firstDot + 1, secondDot).toInt();
  patch = version.substring(secondDot + 1).toInt();
  return true;
}

bool isFirmwareVersionNewer(const String& serverVersion) {
  int currentMajor, currentMinor, currentPatch;
  int serverMajor, serverMinor, serverPatch;

  if (!parseFirmwareVersion(FIRMWARE_VERSION, currentMajor, currentMinor, currentPatch) ||
      !parseFirmwareVersion(serverVersion, serverMajor, serverMinor, serverPatch)) {
    Serial.println("OTA version format is invalid.");
    return false;
  }

  if (serverMajor != currentMajor) {
    return serverMajor > currentMajor;
  }
  if (serverMinor != currentMinor) {
    return serverMinor > currentMinor;
  }
  return serverPatch > currentPatch;
}

void checkForFirmwareUpdate() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("OTA update skipped: Wi-Fi is not connected.");
    return;
  }

  WiFiClient versionClient;
  HTTPClient http;
  String versionUrl = String("http://") + otaHost + ":" + otaPort + otaVersionPath;

  Serial.print("Checking firmware version: ");
  Serial.println(versionUrl);

  if (!http.begin(versionClient, otaHost, otaPort, otaVersionPath)) {
    Serial.println("OTA version request setup failed.");
    return;
  }

  int httpStatus = http.GET();
  if (httpStatus != HTTP_CODE_OK) {
    Serial.printf("OTA version check failed, HTTP status: %d\n", httpStatus);
    http.end();
    return;
  }

  String serverVersion = http.getString();
  http.end();
  serverVersion.trim();

  Serial.printf("Current firmware: %s, Server firmware: %s\n",
                FIRMWARE_VERSION, serverVersion.c_str());

  if (!isFirmwareVersionNewer(serverVersion)) {
    Serial.println("Firmware is up to date; no download performed.");
    return;
  }

  Serial.printf("New firmware available: %s\n", serverVersion.c_str());
  Serial.printf("Downloading: http://%s:%u%s\n",
                otaHost, otaPort, otaFirmwarePath);

  ESPhttpUpdate.setLedPin(LED_BUILTIN, LOW);
  ESPhttpUpdate.onStart([]() {
    Serial.println("OTA update started.");
  });
  ESPhttpUpdate.onEnd([]() {
    Serial.println("OTA update complete.");
  });
  ESPhttpUpdate.onProgress([](int current, int total) {
    Serial.printf("OTA progress: %u%%\r", (current * 100) / total);
  });
  ESPhttpUpdate.onError([](int error) {
    Serial.printf("OTA update error: %d\n", error);
  });

  WiFiClient otaClient;
  t_httpUpdate_return result = ESPhttpUpdate.update(
    otaClient, otaHost, otaPort, otaFirmwarePath, FIRMWARE_VERSION
  );

  switch (result) {
    case HTTP_UPDATE_OK:
      Serial.println("OTA update successful; rebooting.");
      break;
    case HTTP_UPDATE_NO_UPDATES:
      Serial.println("Server reported no firmware update.");
      break;
    case HTTP_UPDATE_FAILED:
      Serial.printf("OTA update failed: %s (error %d)\n",
                    ESPhttpUpdate.getLastErrorString().c_str(),
                    ESPhttpUpdate.getLastError());
      break;
  }
}

void setup() {
  Serial.begin(115200);
  dht.begin();
  setup_wifi();
  checkForFirmwareUpdate();
  client.setServer(mqtt_server, mqtt_port);
  client.setCallback(mqttCallback);
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    setup_wifi();
  }
  if (!client.connected()) {
    reconnect_mqtt();
  }
  client.loop();

  unsigned long now = millis();
  if (now - lastMsgTime > interval) {
    lastMsgTime = now;

    float humidity = dht.readHumidity();
    float temperature = dht.readTemperature();

    if (isnan(humidity) || isnan(temperature)) {
      Serial.println("Failed to read from DHT22 sensor!");
      return;
    }
    delay(2000); // เพิ่มเวลาดีเลย์เพื่อให้เซนเซอร์ DHT22 มีเวลาสำหรับอ่านค่าใหม่
    float heatIndex = dht.computeHeatIndex(temperature, humidity, false);
    String fireRisk = evaluateFireRisk(temperature, humidity);
    bool alertFlag = (temperature >= 32.0);

    // สร้าง JSON Payload
    JsonDocument doc;
    doc["room"] = "HOME56/136";
    doc["device"] = "ESP8266_Lolin";
    doc["temperature"] = round(temperature * 100.0) / 100.0;
    doc["humidity"] = round(humidity * 100.0) / 100.0;
    doc["heat_index"] = round(heatIndex * 100.0) / 100.0;
    doc["fire_risk"] = fireRisk;
    doc["alert"] = alertFlag;

    char jsonBuffer[256];
    serializeJson(doc, jsonBuffer);

    Serial.print("Publishing payload: ");
    Serial.println(jsonBuffer);

    client.publish(mqtt_topic, jsonBuffer);
  }

  // ตรวจสอบการอัปเดตเฟิร์มแวร์ OTA
  unsigned long nowMs = millis();
  if (nowMs - lastOtaCheckMs >= otaCheckIntervalMs) {
    lastOtaCheckMs = nowMs;
    checkForFirmwareUpdate();
  }
}