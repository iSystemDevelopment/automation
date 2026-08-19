/*
 * GreenHouse Controller V3 — ESP32 environmental automation
 *
 * Copyright (c) 2025–2026 DIODAC ELECTRONICS / iSystem Development
 * Designed by Arkadiusz Buczek
 *
 * Contact: diodac.electronics@gmail.com
 * Web:     https://isystem.app · https://diodac.org
 *
 * License: MIT — see repository LICENSE
 *
 * Version: 3.0.1
 * File:    GreenHouseV3.ino
 *
 * Secrets: copy secrets.example.h → secrets.h (never commit secrets.h)
 */

#include "secrets.h"

#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include <WebSocketsServer.h>
#include <LittleFS.h>
#include <EEPROM.h>
#include <WiFi.h>
#include <NTPClient.h>
#include <WiFiUdp.h>
#include <WiFiClientSecure.h>
#include <BlynkSimpleEsp32_SSL.h>
#include <HTTPClient.h>
#include <UrlEncode.h>
#include <SPI.h>
#include <Wire.h>
#include <VL6180X.h>
#include <TFT_eSPI.h>
#include "DFRobot_SHT20.h"
#include <elapsedMillis.h>
#include "esp_task_wdt.h"

// 🔹 DEBUG LOGGING
#define DEBUG 0
#if DEBUG
#define LOG(x) Serial.println(x)
#define LOGF(x, ...) Serial.printf(x, ##__VA_ARGS__)
#else
#define LOG(x)
#define LOGF(x, ...)
#endif

// Optional CallMeBot WhatsApp alerts (leave empty in secrets.h to disable)
#ifndef WHATSAPP_PHONE
#define WHATSAPP_PHONE ""
#endif
#ifndef WHATSAPP_API_KEY
#define WHATSAPP_API_KEY ""
#endif

char auth[] = BLYNK_AUTH_TOKEN;
String phoneNumber = WHATSAPP_PHONE;
String apiKey = WHATSAPP_API_KEY;

// Blynk sensor push interval (timer callback)
#define BLYNK_UPDATE_INTERVAL 300000L  // 5 minutes
elapsedMillis lastAlarmSent, refreshDisplay;
const unsigned long alarmInterval = 5 * 60 * 1000;  // 5 minutes
const unsigned long refreshInterval = 5;
const unsigned long wsBroadcastIntervalMs = 1000;   // throttle WebSocket flood


#define SENSOR_BUFFER_SIZE 1000    // ring buffer in PSRAM when available
#define SENSOR_READ_INTERVAL 2000  // read sensors every 2 s

// EEPROM Magic Number for Data Validation
constexpr int EEPROM_SIZE = 4096;
// EEPROM optimization with EEPROM_START_ADDR
#define EEPROM_START_ADDR 128

// EEPROM Magic Number and Version
#define EEPROM_MAGIC_VALUE 0xA5A5
#define EEPROM_VERSION 1

// Legacy byte offsets (pre-v3 struct layout) — kept for reference only; unused.
#define EEPROM_TEMPERATURE_UPPER 20
#define EEPROM_TEMPERATURE_LOWER 22
#define EEPROM_HUMIDITY_UPPER 24
#define EEPROM_HUMIDITY_LOWER 26
#define EEPROM_RUN_PUMP 28
#define EEPROM_RUN_HEATER 29
#define EEPROM_RUN_HUMIDIFIER 30
#define EEPROM_BRIGHTNESS 32
#define EEPROM_FAN_SPEED_DAY 33
#define EEPROM_FAN_SPEED_NIGHT 34
#define EEPROM_HOUR_ON 35
#define EEPROM_HOUR_OFF 36
#define EEPROM_HOUR_PUMP_MORNING 37
#define EEPROM_HOUR_PUMP_NIGHT 38
#define EEPROM_PUMP_TIME 39
#define EEPROM_MODE_ADDR 40

//Alarm thresholds
#define MOISTURE_LOWER_THRESHOLD 60
#define MOISTURE_UPPER_THRESHOLD 68
#define WATER_THRESHOLD 20
#define AIR_THRESHOLD 600

// Blynk Virtual Pins
#define BLYNK_TEMPERATURE V0
#define BLYNK_HUMIDITY V1
#define BLYNK_MOISTURE V2
#define BLYNK_WATER V3
#define BLYNK_AIR V4
#define BLYNK_ALARM_PIN V5
#define BLYNK_FAN_PIN V6
#define BLYNK_PUMP_PIN V7
#define BLYNK_HUM_PIN V8
#define BLYNK_LIGHT_PIN V9
#define BLYNK_BRIGHTNESS_PIN V10
#define BLYNK_ALARM_RESET_PIN V11

// Button Inputs
#define MENU_BUTTON 38
#define DOWN_BUTTON 39
#define UP_BUTTON 40
#define PLUS_BUTTON 41
#define MINUS_BUTTON 42
#define PRESSED LOW

// Actuator Pins
#define PUMP_PIN 6
#define HEATER_PIN 7
#define HUMIDIFIER_PIN 4
#define FAN_PIN 5
#define LIGHT_PIN 15

// PWM Settings
#define PWM_FREQ 21000  // Frequency for fan/LED control
#define PWM_RESOLUTION 8

#define DEBOUNCE_TIME 250  // Debounce time in milliseconds

volatile bool menuButtonPressed = false;
volatile bool downButtonPressed = false;
volatile bool upButtonPressed = false;
volatile bool plusButtonPressed = false;
volatile bool minusButtonPressed = false;

volatile unsigned long menuButtonLastPress = 0;
volatile unsigned long downButtonLastPress = 0;
volatile unsigned long upButtonLastPress = 0;
volatile unsigned long plusButtonLastPress = 0;
volatile unsigned long minusButtonLastPress = 0;

// 🔹 SYSTEM MODES
enum SystemMode { MODE_CONTROLLER = 0,
                  MODE_INCUBATOR = 1 };
volatile SystemMode currentMode = MODE_CONTROLLER;

// 💾 EEPROM Data Structure
typedef struct __attribute__((packed)) {
  uint16_t magic;
  uint8_t version;
  float temperatureUpper, temperatureLower, humidityUpper, humidityLower;
  uint8_t flags;  // Bitwise: pump, heater, humidifier
  int brightness, fanSpeedDay, fanSpeedNight;
  int hourOn, hourOff, hourPumpMorning, hourPumpNight, pumpTime;
  SystemMode currentMode;
} EEPROMData;

EEPROMData eepromData;
bool eepromPendingSave = false;

#define FLAG_PUMP 0x01
#define FLAG_HEATER 0x02
#define FLAG_HUMIDIFIER 0x04
// 🧩 Default ON/OFF states for components (bitwise)
#define DEFAULT_FLAGS (FLAG_PUMP | FLAG_HEATER | FLAG_HUMIDIFIER)
// You can remove FLAG_PUMP from here if you want the pump off by default

AsyncWebServer server(80);
WebSocketsServer webSocket(81);
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "pool.ntp.org", 0, 60000);
DFRobot_SHT20 sht20(&Wire, SHT20_I2C_ADDR);
VL6180X distanceSensor;
TFT_eSPI tft = TFT_eSPI();
BlynkTimer timer;

// Sensor Pins
#define MQ135_SENSOR_PIN 2
#define MOISTURE_SENSOR_PIN 1

// Global Sensor Data Structure (Stored in PSRAM)
struct SensorData {
  float temperature;
  float humidity;
  int airQuality;
  int soilMoisture;
  int waterLevel;
} * sensorBuffer = nullptr;

static SensorData sensorFallback;       // used when PSRAM/heap ring alloc fails
static size_t sensorBufferCapacity = 1;

static SensorData &currentSensor() {
  if (!sensorBuffer) {
    return sensorFallback;
  }
  return sensorBuffer[sensorIndex];
}

bool allocateSensorBuffer() {
  const size_t bytes = SENSOR_BUFFER_SIZE * sizeof(SensorData);
  if (psramFound()) {
    sensorBuffer = (SensorData *)ps_malloc(bytes);
    if (sensorBuffer) {
      sensorBufferCapacity = SENSOR_BUFFER_SIZE;
      memset(sensorBuffer, 0, bytes);
      LOG("PSRAM ring buffer allocated");
      return true;
    }
    LOG("PSRAM allocation failed — trying heap");
  } else {
    LOG("PSRAM not found — using heap ring buffer");
  }

  sensorBuffer = (SensorData *)malloc(bytes);
  if (sensorBuffer) {
    sensorBufferCapacity = SENSOR_BUFFER_SIZE;
    memset(sensorBuffer, 0, bytes);
    LOG("Heap ring buffer allocated");
    return true;
  }

  sensorBuffer = nullptr;
  sensorBufferCapacity = 1;
  sensorIndex = 0;
  memset(&sensorFallback, 0, sizeof(sensorFallback));
  LOG("Sensor buffer alloc failed — using single-slot fallback");
  return false;
}

// 🔹 Configuration Parameters
int incubatorBrightness = 0, currentPage = 0;
int sensorIndex = 0;

// 🔹 System Control Flags
volatile bool safetyLock = false, menuFlip = false, incubatorLightControl = false, fanRun = false;

// 🚨 Alarm & System State Variables
#define ALARM_COUNT 5
bool alarms[ALARM_COUNT] = { false, false, false, false, false };
bool alarmTriggered = false;

char clockTime[10];  // Digital Clock Buffer

//Prototypes
void handleButtons();
void controlPump();
void controlHeater();
void controlHumidifier();
void controlFan();
void controlLight();

void IRAM_ATTR menuButtonISR() {
  static unsigned long lastInterruptTime = 0;
  unsigned long currentTime = millis();
  if (currentTime - lastInterruptTime > DEBOUNCE_TIME) {
    menuButtonPressed = true;
    lastInterruptTime = currentTime;
  }
}

void IRAM_ATTR downButtonISR() {
  static unsigned long lastInterruptTime = 0;
  unsigned long currentTime = millis();
  if (currentTime - lastInterruptTime > DEBOUNCE_TIME) {
    downButtonPressed = true;
    lastInterruptTime = currentTime;
  }
}

void IRAM_ATTR upButtonISR() {
  static unsigned long lastInterruptTime = 0;
  unsigned long currentTime = millis();
  if (currentTime - lastInterruptTime > DEBOUNCE_TIME) {
    upButtonPressed = true;
    lastInterruptTime = currentTime;
  }
}

void IRAM_ATTR plusButtonISR() {
  static unsigned long lastInterruptTime = 0;
  unsigned long currentTime = millis();
  if (currentTime - lastInterruptTime > DEBOUNCE_TIME) {
    plusButtonPressed = true;
    lastInterruptTime = currentTime;
  }
}

void IRAM_ATTR minusButtonISR() {
  static unsigned long lastInterruptTime = 0;
  unsigned long currentTime = millis();
  if (currentTime - lastInterruptTime > DEBOUNCE_TIME) {
    minusButtonPressed = true;
    lastInterruptTime = currentTime;
  }
}

void buttonInit() {
  pinMode(MENU_BUTTON, INPUT_PULLUP);
  pinMode(DOWN_BUTTON, INPUT_PULLUP);
  pinMode(UP_BUTTON, INPUT_PULLUP);
  pinMode(PLUS_BUTTON, INPUT_PULLUP);
  pinMode(MINUS_BUTTON, INPUT_PULLUP);

  attachInterrupt(MENU_BUTTON, menuButtonISR, FALLING);
  attachInterrupt(DOWN_BUTTON, downButtonISR, FALLING);
  attachInterrupt(UP_BUTTON, upButtonISR, FALLING);
  attachInterrupt(PLUS_BUTTON, plusButtonISR, FALLING);
  attachInterrupt(MINUS_BUTTON, minusButtonISR, FALLING);
}

void displayInit() {
  SPI.begin(12, -1, 11, 10);
  tft.init();
  tft.initDMA();
  tft.setTextSize(2);
  tft.fillScreen(TFT_BLACK);
}

void setupLittleFS() {
  if (!LittleFS.begin()) {
    LOG("\u26A0\uFE0F LittleFS Mount Failed!");
    return;
  }
  LOG("\u2705 LittleFS Mounted Successfully!");
}

void setupSensors() {
  Wire.begin();
  sht20.initSHT20();
  distanceSensor.init();
  distanceSensor.configureDefault();
  distanceSensor.setScaling(2);
  distanceSensor.setTimeout(500);
  LOG("\u2705 Sensors Initialized Successfully!");
}

void setupWebServer() {
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/index.html", "text/html");
  });
  server.on("/script.js", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/script.js", "application/javascript");
  });
  server.on("/style.css", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(LittleFS, "/style.css", "text/css");
  });
  server.on("/data", HTTP_GET, [](AsyncWebServerRequest *request) {
    SensorData &s = currentSensor();
    StaticJsonDocument<384> doc;
    doc["t"] = s.temperature;
    doc["h"] = s.humidity;
    doc["a"] = s.airQuality;
    doc["m"] = s.soilMoisture;
    doc["w"] = s.waterLevel;
    doc["cl"] = clockTime;

    // ✅ Sending boolean states for indicators
    doc["ht"] = (eepromData.flags & FLAG_HEATER) ? 1 : 0;      // Heater status
    doc["hu"] = (eepromData.flags & FLAG_HUMIDIFIER) ? 1 : 0;  // Humidifier status
    doc["p"] = (eepromData.flags & FLAG_PUMP) ? 1 : 0;         // Pump status
    doc["l"] = incubatorLightControl;                          // Light status
    doc["f"] = fanRun;                                         // Fan status
    doc["al"] = alarmTriggered;                                // Alarm status
    String jsonString;
    serializeJson(doc, jsonString);
    request->send(200, "application/json", jsonString);
  });
  server.begin();
}

void sendWebSocketUpdate() {
  static unsigned long lastBroadcast = 0;
  if (millis() - lastBroadcast < wsBroadcastIntervalMs) return;
  lastBroadcast = millis();

  SensorData &s = currentSensor();
  StaticJsonDocument<384> doc;
  doc["t"] = s.temperature;
  doc["h"] = s.humidity;
  doc["a"] = s.airQuality;
  doc["m"] = s.soilMoisture;
  doc["w"] = s.waterLevel;
  doc["cl"] = clockTime;
  // ✅ Sending boolean states for indicators
  doc["ht"] = (eepromData.flags & FLAG_HEATER) ? 1 : 0;      // Heater status
  doc["hu"] = (eepromData.flags & FLAG_HUMIDIFIER) ? 1 : 0;  // Humidifier status
  doc["p"] = (eepromData.flags & FLAG_PUMP) ? 1 : 0;         // Pump status
  doc["l"] = incubatorLightControl;                          // Light status
  doc["f"] = fanRun;                                         // Fan status
  doc["al"] = alarmTriggered;                                // Alarm status
  String jsonString;
  serializeJson(doc, jsonString);
  webSocket.broadcastTXT(jsonString);
}

void updateSensors() {
  static unsigned long lastUpdate = 0;
  if (millis() - lastUpdate < SENSOR_READ_INTERVAL) return;
  lastUpdate = millis();
  if (sensorBuffer) {
    sensorIndex = (sensorIndex + 1) % sensorBufferCapacity;
  }
  SensorData &s = currentSensor();
  s.temperature = sht20.readTemperature();
  s.humidity = sht20.readHumidity();
  s.airQuality = constrain(map(analogRead(MQ135_SENSOR_PIN), 0, 3000, 400, 999), 400, 999);
  s.soilMoisture = constrain(map(analogRead(MOISTURE_SENSOR_PIN), 3200, 1400, 0, 100), 0, 100);
  s.waterLevel = constrain(((100 - ((distanceSensor.readRangeSingleMillimeters() - 5) / 280.0) * 100) - 1), 0, 100);
}

void applyEEPROMData(const EEPROMData &data) {
  memcpy(&eepromData, &data, sizeof(EEPROMData));
  currentMode = eepromData.currentMode;
  LOG("✅ EEPROM Data Applied Successfully.");
}

void validateEEPROM() {
  bool changed = false;

  // 🌡️ Temperature thresholds
  if (isnan(eepromData.temperatureUpper) || eepromData.temperatureUpper < 15.0 || eepromData.temperatureUpper > 50.0) {
    eepromData.temperatureUpper = 23.0;
    changed = true;
  }
  if (isnan(eepromData.temperatureLower) || eepromData.temperatureLower < 10.0 || eepromData.temperatureLower >= eepromData.temperatureUpper) {
    eepromData.temperatureLower = 22.0;
    changed = true;
  }

  // 💧 Humidity thresholds
  if (isnan(eepromData.humidityUpper) || eepromData.humidityUpper < 50.0 || eepromData.humidityUpper > 100.0) {
    eepromData.humidityUpper = 90.0;
    changed = true;
  }
  if (isnan(eepromData.humidityLower) || eepromData.humidityLower < 30.0 || eepromData.humidityLower >= eepromData.humidityUpper) {
    eepromData.humidityLower = 85.0;
    changed = true;
  }

  // 💡 Brightness
  if (eepromData.brightness < 120 || eepromData.brightness > 250) {
    eepromData.brightness = 180;
    changed = true;
  }

  // 🌬️ Fan Speeds
  if (eepromData.fanSpeedDay < 11 || eepromData.fanSpeedDay > 35) {
    eepromData.fanSpeedDay = 23;
    changed = true;
  }
  if (eepromData.fanSpeedNight < 10 || eepromData.fanSpeedNight >= eepromData.fanSpeedDay) {
    eepromData.fanSpeedNight = 13;
    changed = true;
  }

  // 🕒 Lighting Hours
  if (eepromData.hourOn < 0 || eepromData.hourOn >= 24) {
    eepromData.hourOn = 7;
    changed = true;
  }
  if (eepromData.hourOff <= eepromData.hourOn || eepromData.hourOff >= 24) {
    eepromData.hourOff = 19;
    changed = true;
  }

  // 💧 Pump Timings
  if (eepromData.hourPumpMorning < 0 || eepromData.hourPumpMorning >= 24) {
    eepromData.hourPumpMorning = 6;
    changed = true;
  }
  if (eepromData.hourPumpNight < 0 || eepromData.hourPumpNight >= 24) {
    eepromData.hourPumpNight = 18;
    changed = true;
  }
  if (eepromData.pumpTime < 1 || eepromData.pumpTime > 15) {
    eepromData.pumpTime = 5;
    changed = true;
  }

  // 🧠 System Mode
  if (eepromData.currentMode != MODE_CONTROLLER && eepromData.currentMode != MODE_INCUBATOR) {
    eepromData.currentMode = MODE_CONTROLLER;
    changed = true;
  }

  // 🧩 Flag sanity check
  if (eepromData.flags & ~(FLAG_PUMP | FLAG_HEATER | FLAG_HUMIDIFIER)) {
    eepromData.flags = DEFAULT_FLAGS;
    changed = true;
  }

  // 💾 Save changes if anything was corrected
  if (changed) {
    LOG("⚠️ EEPROM Values Corrected.");
    EEPROM.put(EEPROM_START_ADDR, eepromData);
    EEPROM.commit();
  }
}

// 🔄 FACTORY RESET
void factoryReset() {
  eepromData = {
    EEPROM_MAGIC_VALUE,
    EEPROM_VERSION,
    23.0, 22.0, 90.0, 85.0,
    DEFAULT_FLAGS,
    180, 23, 13,
    7, 19, 6, 18, 5,
    MODE_CONTROLLER
  };

  EEPROM.put(EEPROM_START_ADDR, eepromData);
  EEPROM.commit();
  LOG("✅ Factory Reset Complete.");
}

// Updated EEPROM functions using EEPROM_START_ADDR
void safeLoadEEPROM() {
  EEPROMData temp;
  EEPROM.get(EEPROM_START_ADDR, temp);
  if (temp.magic == EEPROM_MAGIC_VALUE && temp.version == EEPROM_VERSION) {
    applyEEPROMData(temp);
    validateEEPROM();
    LOG("✅ EEPROM Loaded & Validated.");
  } else {
    LOG("🚨 EEPROM Corrupt or Version Mismatch. Performing Factory Reset...");
    factoryReset();
  }
}


void saveEEPROM() {
  eepromData.magic = EEPROM_MAGIC_VALUE;
  eepromData.version = EEPROM_VERSION;

  EEPROMData lastData;
  EEPROM.get(EEPROM_START_ADDR, lastData);

  if (memcmp(&lastData, &eepromData, sizeof(EEPROMData)) != 0) {
    EEPROM.put(EEPROM_START_ADDR, eepromData);
    EEPROM.commit();
    LOG("💾 EEPROM Changed & Saved");
  } else {
    LOG("⚠️ EEPROM Not Changed – Skipped Write");
  }
}

void logEEPROMState() {
  LOGF("📦 EEPROM Values:\n");
  LOGF("  Temp: %.1f - %.1f\n", eepromData.temperatureLower, eepromData.temperatureUpper);
  LOGF("  Hum : %.1f - %.1f\n", eepromData.humidityLower, eepromData.humidityUpper);
  LOGF("  Brightness: %d\n", eepromData.brightness);
  LOGF("  Magic: 0x%X, Version: %d\n", eepromData.magic, eepromData.version);
}


void connectWiFi() {
  if (strlen(WIFI_SSID) == 0) {
    LOG("WiFi SSID empty — skipping connect (fill secrets.h)");
    return;
  }
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  const unsigned long timeoutMs = 15000;
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
    delay(250);
  }
  if (WiFi.status() == WL_CONNECTED) {
    LOGF("WiFi connected: %s\n", WiFi.localIP().toString().c_str());
  } else {
    LOG("WiFi connect timeout — ensureWiFiConnection() will retry");
  }
}

void setup() {
  Serial.begin(115200);
  EEPROM.begin(EEPROM_SIZE);
  safeLoadEEPROM();
  logEEPROMState();

  connectWiFi();
  timeClient.begin();

  allocateSensorBuffer();

  setupLittleFS();
  setupSensors();
  setupWebServer();
  webSocket.begin();
  displayInit();
  buttonInit();

  // Sensor & Actuator Pins
  pinMode(MOISTURE_SENSOR_PIN, INPUT);
  pinMode(HEATER_PIN, OUTPUT);
  digitalWrite(HEATER_PIN, LOW);
  pinMode(PUMP_PIN, OUTPUT);
  digitalWrite(PUMP_PIN, LOW);
  pinMode(LIGHT_PIN, OUTPUT);
  pinMode(FAN_PIN, OUTPUT);
  pinMode(HUMIDIFIER_PIN, OUTPUT);
  digitalWrite(HUMIDIFIER_PIN, LOW);

  // PWM Setup
  ledcAttach(LIGHT_PIN, PWM_FREQ, PWM_RESOLUTION);
  ledcWrite(LIGHT_PIN, 0);
  ledcAttach(FAN_PIN, PWM_FREQ, PWM_RESOLUTION);
  ledcWrite(FAN_PIN, 0);

  if (digitalRead(PLUS_BUTTON) == LOW) {  // Force to factory settings if need.
    factoryReset();
    displayTextBuffered(53, 110, "RESET DONE!", TFT_RED);
    delay(3000);
  }

  Blynk.begin(auth, WIFI_SSID, WIFI_PASSWORD);
  Blynk.syncVirtual(BLYNK_ALARM_PIN, BLYNK_ALARM_RESET_PIN, BLYNK_FAN_PIN, BLYNK_PUMP_PIN, BLYNK_HUM_PIN, BLYNK_LIGHT_PIN, BLYNK_BRIGHTNESS_PIN);
  timer.setInterval(BLYNK_UPDATE_INTERVAL, sendSensor);

  esp_task_wdt_config_t wdtConfig = {
    .timeout_ms = 20000,
    .idle_core_mask = 0
  };
  esp_task_wdt_init(&wdtConfig);
  esp_task_wdt_add(NULL);
  tft.fillScreen(TFT_BLACK);
}

void sendSensor() {
  static float prevTemp = -999, prevHum = -999, prevAir = -999;
  static int prevMoist = -1, prevWater = -1;
  SensorData &s = currentSensor();
  if (s.temperature != prevTemp) {
    Blynk.virtualWrite(BLYNK_TEMPERATURE, s.temperature);
    prevTemp = s.temperature;
  }
  if (s.humidity != prevHum) {
    Blynk.virtualWrite(BLYNK_HUMIDITY, s.humidity);
    prevHum = s.humidity;
  }
  if (s.soilMoisture != prevMoist) {
    Blynk.virtualWrite(BLYNK_MOISTURE, s.soilMoisture);
    prevMoist = s.soilMoisture;
  }
  if (s.waterLevel != prevWater) {
    Blynk.virtualWrite(BLYNK_WATER, s.waterLevel);
    prevWater = s.waterLevel;
  }
  if (s.airQuality != prevAir) {
    Blynk.virtualWrite(BLYNK_AIR, s.airQuality);
    prevAir = s.airQuality;
  }
}

// ✅ Only sync relevant pins on connection
BLYNK_CONNECTED() {
  Blynk.syncVirtual(
    BLYNK_ALARM_PIN, BLYNK_ALARM_RESET_PIN, BLYNK_FAN_PIN, BLYNK_PUMP_PIN,
    BLYNK_HUM_PIN, BLYNK_LIGHT_PIN, BLYNK_BRIGHTNESS_PIN);
}

// 🚨 Reset Alarm When Triggered via Blynk
BLYNK_WRITE(BLYNK_ALARM_RESET_PIN) {
  if (param.asInt()) {
    resetAlarms();
  }
}

// 🌬️ Fan Control (No EEPROM Needed)
BLYNK_WRITE(BLYNK_FAN_PIN) {
  bool blynkFan = param.asInt();  // Read fan state from Blynk
  fanRun = blynkFan;              // Update fan control variable
  if (!fanRun) {
    ledcWrite(FAN_PIN, 0);  // Turn off fan immediately
  }
  LOGF("Fan %s\n", fanRun ? "ON" : "OFF");
}

// 💧 Pump Control (EEPROM Mirrored)
BLYNK_WRITE(BLYNK_PUMP_PIN) {
  bool blynkPump = param.asInt();
  if (((eepromData.flags & FLAG_PUMP) != 0) != blynkPump) {  // ✅ Only update if different
    if (blynkPump) {
      eepromData.flags |= FLAG_PUMP;
    } else {
      eepromData.flags &= ~FLAG_PUMP;
    }
    saveEEPROM();  // Save pump state
    LOGF("Blynk Pump Control: %s\n", blynkPump ? "ON" : "OFF");
  }
  controlPump();  // Apply immediate changes
}

// 🌫️ Humidifier Control (EEPROM Mirrored)
BLYNK_WRITE(BLYNK_HUM_PIN) {
  bool blynkHum = param.asInt();
  if (((eepromData.flags & FLAG_HUMIDIFIER) != 0) != blynkHum) {  // ✅ Only update if different
    if (blynkHum) {
      eepromData.flags |= FLAG_HUMIDIFIER;
    } else {
      eepromData.flags &= ~FLAG_HUMIDIFIER;
    }
    saveEEPROM();
    LOGF("Blynk Humidifier Control: %s\n", blynkHum ? "ON" : "OFF");
  }
  controlHumidifier();  // Apply immediate changes
}

// 💡 Light Control (Direct - No EEPROM)
BLYNK_WRITE(BLYNK_LIGHT_PIN) {
  incubatorLightControl = param.asInt();
}

// 🔆 Brightness Control (Direct - No EEPROM)
BLYNK_WRITE(BLYNK_BRIGHTNESS_PIN) {
  incubatorBrightness = param.asInt();
}

void handleButtons() {
  static unsigned long redPressStart = 0;
  static bool redHeld = false;

  static unsigned long yellowPressStart = 0;
  static bool yellowHeld = false;

  // 🔴 RED BUTTON — MENU / RESET
  if (digitalRead(MENU_BUTTON) == PRESSED) {
    if (!redHeld) {
      redPressStart = millis();
      redHeld = true;
    } else if (millis() - redPressStart >= 3000) {
      LOG("🔄 Restarting System!");
      ESP.restart();
    }
  } else if (redHeld) {
    // Released
    redHeld = false;
    menuFlip = !menuFlip;
    displayClear(0, 0, tft.width(), tft.height());
  }

  // 🟡 YELLOW BUTTON — FAN TOGGLE / MODE SWITCH
  if (digitalRead(PLUS_BUTTON) == PRESSED) {
    if (!yellowHeld) {
      yellowPressStart = millis();
      yellowHeld = true;
    } else if (millis() - yellowPressStart >= 2000) {
      currentMode = (currentMode == MODE_CONTROLLER) ? MODE_INCUBATOR : MODE_CONTROLLER;
      eepromData.currentMode = currentMode;
      saveEEPROM();
      displayClear(0, 0, tft.width(), tft.height());
      LOGF("🔄 Switching to %s Mode\n", (currentMode == MODE_CONTROLLER) ? "Controller" : "Incubator");
      yellowHeld = false;  // prevent double toggle
    }
  } else if (yellowHeld) {
    // Released (short press)
    yellowHeld = false;
    if (!menuFlip) {
      fanRun = !fanRun;
      Blynk.virtualWrite(BLYNK_FAN_PIN, fanRun ? 1 : 0);
    }
  }

  // ✅ Manual control only if unlocked
  if (!menuFlip && !safetyLock) {
    if (downButtonPressed) {
      downButtonPressed = false;
      bool newPumpState = !(eepromData.flags & FLAG_PUMP);
      if (((eepromData.flags & FLAG_PUMP) != 0) != newPumpState) {
        if (newPumpState) eepromData.flags |= FLAG_PUMP;
        else eepromData.flags &= ~FLAG_PUMP;
        saveEEPROM();
        Blynk.virtualWrite(BLYNK_PUMP_PIN, newPumpState);
      }
    }

    if (upButtonPressed) {
      upButtonPressed = false;
      bool newHumState = !(eepromData.flags & FLAG_HUMIDIFIER);
      if (((eepromData.flags & FLAG_HUMIDIFIER) != 0) != newHumState) {
        if (newHumState) eepromData.flags |= FLAG_HUMIDIFIER;
        else eepromData.flags &= ~FLAG_HUMIDIFIER;
        saveEEPROM();
        Blynk.virtualWrite(BLYNK_HUM_PIN, newHumState);
        controlHumidifier();  // Apply change immediately
      }
    }

    if (minusButtonPressed) {
      minusButtonPressed = false;
      bool newHeaterState = !(eepromData.flags & FLAG_HEATER);
      if (((eepromData.flags & FLAG_HEATER) != 0) != newHeaterState) {
        if (newHeaterState) eepromData.flags |= FLAG_HEATER;
        else eepromData.flags &= ~FLAG_HEATER;
        saveEEPROM();
      }
    }
  }
}

inline void clearButtonFlags() {
  downButtonPressed = false;
  upButtonPressed = false;
  plusButtonPressed = false;
  minusButtonPressed = false;
}

void displayClear(int x, int y, int width, int height) {
  tft.fillRect(x, y, width, height, TFT_BLACK);  // Clear the specified area
}

void displayTextBuffered(int x, int y, const char *newText, uint16_t color) {
  static char lastDisplayBuffer[50] = "";         // Store last displayed text
  if (strcmp(lastDisplayBuffer, newText) != 0) {  // Update only if text changes
    tft.setCursor(x, y);
    tft.setTextColor(color, TFT_BLACK);
    tft.println(newText);
    strcpy(lastDisplayBuffer, newText);  // Save the displayed text
  }
}

void displayFormattedText(int x, int y, const char *format, double value, uint16_t color) {
  char buffer[30];  // Buffer for formatted text
  if (value == (int)value) {
    snprintf(buffer, sizeof(buffer), format, (int)value);
  } else {
    snprintf(buffer, sizeof(buffer), format, value);
  }
  displayTextBuffered(x, y, buffer, color);
}

void updateClockTime() {
  timeClient.update();
  snprintf(clockTime, sizeof(clockTime), "%02d:%02d", timeClient.getHours(), timeClient.getMinutes());
}

void ensureWiFiConnection() {
  static unsigned long lastCheck = 0;
  if (millis() - lastCheck < 5000) return;

  if (WiFi.status() != WL_CONNECTED && strlen(WIFI_SSID) > 0) {
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
  lastCheck = millis();
}

void loop() {
  esp_task_wdt_reset();
  webSocket.loop();
  updateSensors();
  sendWebSocketUpdate();
  updateClockTime();
  ensureWiFiConnection();
  handleButtons();
  controlFan();
  controlLight();
  Blynk.run();
  timer.run();

  // Run the appropriate mode
  if (currentMode == MODE_CONTROLLER) {
    runControllerMode();
  } else {
    runIncubatorMode();
  }

  static bool lastMenuFlip = false;
  if (lastMenuFlip && !menuFlip && eepromPendingSave) {
    saveEEPROM();               // Save once on menu exit
    eepromPendingSave = false;  // Reset flag
  }
  lastMenuFlip = menuFlip;
}

void controlPump() {
  static bool pumpState = false;
  static bool pumpLocked = false;
  static int lastMorningDay = -1;
  static int lastNightDay = -1;
  static unsigned long scheduledOffMs = 0;

  SensorData &s = currentSensor();
  int today = timeClient.getEpochTime() / 86400;
  int currentHour = timeClient.getHours();
  int currentMinute = timeClient.getMinutes();
  int currentSecond = timeClient.getSeconds();

  if (s.waterLevel <= WATER_THRESHOLD || s.soilMoisture >= MOISTURE_UPPER_THRESHOLD) {
    if (!pumpLocked) {
      LOG("Pump locked: low water or high soil moisture");
      displayTextBuffered(168, 300, "PP-LCK", TFT_RED);
      digitalWrite(PUMP_PIN, LOW);
      pumpState = false;
      scheduledOffMs = 0;
      pumpLocked = true;
    }
    return;
  }

  if (pumpLocked && s.waterLevel > WATER_THRESHOLD && s.soilMoisture < MOISTURE_UPPER_THRESHOLD) {
    LOG("Pump unlocked: conditions restored");
    pumpLocked = false;
  }

  if (!(eepromData.flags & FLAG_PUMP)) {
    if (pumpState) {
      digitalWrite(PUMP_PIN, LOW);
      pumpState = false;
      scheduledOffMs = 0;
      LOG("Pump OFF (manual override)");
    }
    displayTextBuffered(168, 300, "PP-OFF", TFT_RED);
    return;
  }

  if (currentHour == eepromData.hourPumpMorning && currentMinute == 0 && currentSecond < 2 && lastMorningDay != today) {
    lastMorningDay = today;
    digitalWrite(PUMP_PIN, HIGH);
    pumpState = true;
    scheduledOffMs = millis() + (unsigned long)eepromData.pumpTime * 1000UL;
    LOG("Pump ON (morning schedule)");
  }

  if (currentHour == eepromData.hourPumpNight && currentMinute == 0 && currentSecond < 2 && lastNightDay != today) {
    lastNightDay = today;
    digitalWrite(PUMP_PIN, HIGH);
    pumpState = true;
    scheduledOffMs = millis() + (unsigned long)eepromData.pumpTime * 1000UL;
    LOG("Pump ON (night schedule)");
  }

  if (pumpState && scheduledOffMs > 0 && millis() >= scheduledOffMs) {
    digitalWrite(PUMP_PIN, LOW);
    pumpState = false;
    scheduledOffMs = 0;
    LOG("Pump OFF (duration elapsed)");
  }

  displayTextBuffered(168, 300,
                      pumpState ? "PP-ON " : "PP-OFF",
                      pumpState ? TFT_GREEN : TFT_RED);
}

void controlHeater() {
  static bool heaterState = false;
  SensorData &s = currentSensor();
  displayTextBuffered(8, 300,
                      (eepromData.flags & FLAG_HEATER) ? "HT-ON " : "HT-OFF",
                      (eepromData.flags & FLAG_HEATER) ? TFT_GREEN : TFT_RED);
  if (!(eepromData.flags & FLAG_HEATER)) {
    if (heaterState) {
      digitalWrite(HEATER_PIN, LOW);
      heaterState = false;
    }
    return;
  }

  if (s.temperature < eepromData.temperatureLower) {
    if (!heaterState) {
      digitalWrite(HEATER_PIN, HIGH);
      heaterState = true;
    }
  } else if (s.temperature > eepromData.temperatureUpper) {
    if (heaterState) {
      digitalWrite(HEATER_PIN, LOW);
      heaterState = false;
    }
  }
}

void controlHumidifier() {
  static bool lastHumidifierState = false;
  static bool humidifierLocked = false;
  SensorData &s = currentSensor();

  if (s.waterLevel <= WATER_THRESHOLD) {
    if (!humidifierLocked) {  // Only log when locking
      LOG("🚨 Humidifier Locked: Water Level Too Low!");
      displayTextBuffered(88, 300, "HR-LCK", TFT_RED);
      digitalWrite(HUMIDIFIER_PIN, LOW);
      lastHumidifierState = false;  // Ensure it's off
      humidifierLocked = true;
    }
    return;  // Keep locked until water level restores
  }

  // ✅ **Auto-Unlock and Resume Immediately**
  if (humidifierLocked && s.waterLevel > WATER_THRESHOLD) {
    LOG("✅ Humidifier Unlocked: Water Level Restored!");
    humidifierLocked = false;  // 🔓 Unlock humidifier
    displayTextBuffered(88, 300, "HR-ON ", TFT_GREEN);
  }

  // 🚀 **Manual Override (Blynk Control)**
  if (!(eepromData.flags & FLAG_HUMIDIFIER)) {
    if (lastHumidifierState) {  // Only update if it was ON before
      digitalWrite(HUMIDIFIER_PIN, LOW);
      lastHumidifierState = false;
      LOG("Humidifier OFF (Blynk Override)");
    }
    displayTextBuffered(88, 300, "HR-OFF", TFT_RED);
    return;
  }

  // ✅ **Check Humidity and Resume If Needed**
  if (s.humidity < eepromData.humidityLower && !lastHumidifierState) {
    digitalWrite(HUMIDIFIER_PIN, HIGH);
    lastHumidifierState = true;
    displayTextBuffered(88, 300, "HR-ON ", TFT_GREEN);
    LOG("Humidifier ON");
  } else if (s.humidity > eepromData.humidityUpper && lastHumidifierState) {
    digitalWrite(HUMIDIFIER_PIN, LOW);
    lastHumidifierState = false;
    displayTextBuffered(88, 300, "HR-OFF", TFT_RED);
    LOG("Humidifier OFF");
  }
  displayTextBuffered(88, 300,
                      (eepromData.flags & FLAG_HUMIDIFIER) ? "HR-ON " : "HR-OFF",
                      (eepromData.flags & FLAG_HUMIDIFIER) ? TFT_GREEN : TFT_RED);
}

void controlFan() {
  static int lastFanSpeed = -1;
  // 🛑 **Fix: Ensure fan stays ON if enabled**
  if (!fanRun) {
    if (lastFanSpeed != 0) {
      ledcWrite(FAN_PIN, 0);
      lastFanSpeed = 0;
      LOG("Fan OFF");
    }
    return;
  }

  // 🌡 Adjust Fan Speed Based on Time
  int currentHour = timeClient.getHours();
  int targetFanSpeed = (currentHour >= eepromData.hourOn && currentHour < eepromData.hourOff)
                         ? eepromData.fanSpeedDay
                         : eepromData.fanSpeedNight;

  // ✅ Only Update Fan if Speed Changes
  if (targetFanSpeed != lastFanSpeed) {
    ledcWrite(FAN_PIN, targetFanSpeed);
    lastFanSpeed = targetFanSpeed;
    LOGF("Fan Speed Updated: %d\n", targetFanSpeed);
  }
}

void controlLight() {
  static int lastBrightness = -1;  // Track last brightness level to avoid redundant writes
  int currentHour = timeClient.getHours();
  int targetBrightness = (currentHour >= eepromData.hourOn && currentHour < eepromData.hourOff)
                           ? eepromData.brightness
                           : 0;

  if (targetBrightness != lastBrightness) {
    ledcWrite(LIGHT_PIN, targetBrightness);
    lastBrightness = targetBrightness;
    LOGF("Light %s - Brightness: %d\n", (targetBrightness > 0) ? "ON " : "OFF", targetBrightness);
  }
}

void runControllerMode() {
  checkAlarms();
  // ⚙️ Handle Menu Navigation
  if (menuFlip) {
    goToMenu();  // Display Settings Menu
  } else {
    controlPump();
    controlHeater();
    controlHumidifier();
    currentPage = 0;
    if (refreshDisplay >= refreshInterval) {
      SensorData &s = currentSensor();
      char displayBuffer[50];
      snprintf(displayBuffer, sizeof(displayBuffer), "%s|%.1fC|%.1f%%",
               clockTime, s.temperature, s.humidity);
      displayTextBuffered(12, 8, displayBuffer, TFT_GREEN);

      displayTextBuffered(4, 25, "Water Level", TFT_YELLOW);
      displayFormattedText(165, 25, "%-3d%%", s.waterLevel, TFT_CYAN);
      displayTextBuffered(4, 42, "Moisture", TFT_YELLOW);
      displayFormattedText(165, 42, "%-3d%%", s.soilMoisture, TFT_CYAN);
      displayTextBuffered(4, 59, "Air Quality", TFT_YELLOW);
      displayFormattedText(165, 59, "%-3dPPM", s.airQuality, TFT_CYAN);

      // 🔥 **Heater & Humidifier Settings**
      displayTextBuffered(4, 76, "Heater Start", TFT_YELLOW);
      displayFormattedText(165, 76, "%.1fC", eepromData.temperatureLower, TFT_CYAN);
      displayTextBuffered(4, 93, "Heater Stop", TFT_YELLOW);
      displayFormattedText(165, 93, "%.1fC", eepromData.temperatureUpper, TFT_CYAN);
      displayTextBuffered(4, 110, "Humid. Start", TFT_YELLOW);
      displayFormattedText(165, 110, "%.1f%%", eepromData.humidityLower, TFT_CYAN);
      displayTextBuffered(4, 127, "Humid. Stop", TFT_YELLOW);
      displayFormattedText(165, 127, "%.1f%%", eepromData.humidityUpper, TFT_CYAN);

      // 💡 **Light & Fan Settings**
      displayTextBuffered(4, 144, "Brightness", TFT_YELLOW);
      displayFormattedText(165, 144, "%-3d%%", map(eepromData.brightness, 120, 250, 10, 100), TFT_CYAN);
      displayTextBuffered(4, 161, "Light On", TFT_YELLOW);
      displayFormattedText(165, 161, "%02d:00", eepromData.hourOn, TFT_CYAN);
      displayTextBuffered(4, 178, "Light Off", TFT_YELLOW);
      displayFormattedText(165, 178, "%02d:00", eepromData.hourOff, TFT_CYAN);
      displayTextBuffered(4, 195, "Fan Sp.Day", TFT_YELLOW);
      displayFormattedText(165, 195, "%-3d%%", map(eepromData.fanSpeedDay, 11, 35, 10, 100), TFT_CYAN);
      displayTextBuffered(4, 212, "Fan Sp.Night", TFT_YELLOW);
      displayFormattedText(165, 212, "%-3d%%", map(eepromData.fanSpeedNight, 10, 34, 10, 100), TFT_CYAN);

      // 🚰 **Pump Settings**
      displayTextBuffered(4, 229, "Pump Day", TFT_YELLOW);
      displayFormattedText(165, 229, "%02d:00", eepromData.hourPumpMorning, TFT_CYAN);
      displayTextBuffered(4, 246, "Pump Night", TFT_YELLOW);
      displayFormattedText(165, 246, "%02d:00", eepromData.hourPumpNight, TFT_CYAN);
      displayTextBuffered(4, 263, "Time Pump Sec", TFT_YELLOW);
      displayFormattedText(165, 263, "%02d", eepromData.pumpTime, TFT_CYAN);

      // 📶 **Network Info**
      displayTextBuffered(4, 280, "IP: ", TFT_CYAN);
      displayTextBuffered(30, 280, WiFi.localIP().toString().c_str(), TFT_GREEN);
      refreshDisplay = 0;  // Reset refresh timer
    }
  }
}

void checkAlarms() {
  static elapsedMillis lastMessageSent = 0;
  if (lastAlarmSent < alarmInterval) return;

  SensorData &s = currentSensor();
  bool newAlarm = false;
  String alertMessage = "Greenhouse alerts:\n";

  if (s.humidity < (eepromData.humidityLower - 3.00)) {
    alertMessage += "Low humidity\n";
    newAlarm = true;
  }
  if (s.temperature < (eepromData.temperatureLower - 2.00) || s.temperature > (eepromData.temperatureUpper + 2.00)) {
    alertMessage += "Temperature out of range\n";
    newAlarm = true;
  }
  if (s.soilMoisture < MOISTURE_LOWER_THRESHOLD) {
    alertMessage += "Soil moisture low\n";
    newAlarm = true;
  }
  if (s.airQuality > AIR_THRESHOLD) {
    alertMessage += "Air quality high\n";
    newAlarm = true;
  }
  if (s.waterLevel < WATER_THRESHOLD) {
    alertMessage += "Water level low\n";
    newAlarm = true;
  }

  if (newAlarm) {
    if (!alarmTriggered || lastMessageSent > alarmInterval) {
      LOG(alertMessage.c_str());
      static unsigned long lastWhatsAppSent = 0;
      if (millis() - lastWhatsAppSent > 60000) {
        sendWhatsAppMessage(alertMessage);
        lastWhatsAppSent = millis();
      }
      Blynk.virtualWrite(BLYNK_ALARM_PIN, 1);
      lastMessageSent = 0;
      lastAlarmSent = 0;
    }
    alarmTriggered = true;
  } else if (alarmTriggered) {
    alarmTriggered = false;
    lastAlarmSent = 0;
    Blynk.virtualWrite(BLYNK_ALARM_PIN, 0);
    LOG("All alarms cleared");
  }
}

// 🚨 Reset Alarms - Clears all active alarm states
void resetAlarms() {
  for (int i = 0; i < ALARM_COUNT; i++) {
    alarms[i] = false;
  }
  alarmTriggered = false;
  sendWhatsAppMessage("✅ Manual Reset Done!");
  Blynk.virtualWrite(BLYNK_ALARM_PIN, 0);
  LOG("✅ Manual Reset Done!");
}

void sendWhatsAppMessage(const String &message) {
  if (phoneNumber.length() == 0 || apiKey.length() == 0) {
    return;
  }

  static String lastSentMessage = "";
  static unsigned long lastSent = 0;
  if (message == lastSentMessage && millis() - lastSent < 60000) return;
  lastSentMessage = message;
  lastSent = millis();

  String url = "https://api.callmebot.com/whatsapp.php?phone=" + phoneNumber + "&apikey=" + apiKey + "&text=" + urlEncode(message);
  HTTPClient http;
  http.begin(url);
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int httpResponseCode = http.GET();
  if (httpResponseCode == 200) {
    LOG("WhatsApp message sent");
  } else {
    LOGF("WhatsApp send failed: %d\n", httpResponseCode);
  }
  http.end();
}

void goToMenu() {
  displayTextBuffered(42, 8, "CONFIGURATION", TFT_YELLOW);

  if (downButtonPressed) {  // Cycle through menu pages
    downButtonPressed = false;
    currentPage = (currentPage + 1) % 5;
    displayClear(4, 30, 240, 80);
  }

  switch (currentPage) {
    case 0:
      // 🌡 Temperature Settings
      if (plusButtonPressed) {
        plusButtonPressed = false;
        eepromData.temperatureUpper += 0.5;
        if (eepromData.temperatureUpper > 30.0) eepromData.temperatureUpper = 22.0;
        eepromPendingSave = true;
      }
      if (minusButtonPressed) {
        minusButtonPressed = false;
        eepromData.temperatureLower += 0.5;
        if (eepromData.temperatureLower >= eepromData.temperatureUpper) eepromData.temperatureLower = 21.0;
        eepromPendingSave = true;
      }
      displayTextBuffered(4, 30, "Heater Stop", TFT_YELLOW);
      displayFormattedText(172, 30, "%.1fC", eepromData.temperatureUpper, TFT_CYAN);
      displayTextBuffered(4, 50, "Heater Start", TFT_YELLOW);
      displayFormattedText(172, 50, "%.1fC", eepromData.temperatureLower, TFT_CYAN);
      break;

    case 1:
      // 💦 Humidity Settings
      if (plusButtonPressed) {
        plusButtonPressed = false;
        eepromData.humidityUpper += 1.0;
        if (eepromData.humidityUpper > 95.0) eepromData.humidityUpper = 71.0;
        eepromPendingSave = true;
      }
      if (minusButtonPressed) {
        minusButtonPressed = false;
        eepromData.humidityLower += 1.0;
        if (eepromData.humidityLower >= eepromData.humidityUpper) eepromData.humidityLower = 70.0;
        eepromPendingSave = true;
      }
      displayTextBuffered(4, 30, "Humid. Stop", TFT_YELLOW);
      displayFormattedText(172, 30, "%.1f%%", eepromData.humidityUpper, TFT_CYAN);
      displayTextBuffered(4, 50, "Humid. Start:", TFT_YELLOW);
      displayFormattedText(172, 50, "%.1f%%", eepromData.humidityLower, TFT_CYAN);
      break;

    case 2:
      // 🔆 Light & Fan Settings
      if (plusButtonPressed) {
        plusButtonPressed = false;
        eepromData.brightness += 10;
        if (eepromData.brightness > 250) eepromData.brightness = 120;
        eepromPendingSave = true;
      }
      if (minusButtonPressed) {
        minusButtonPressed = false;
        eepromData.fanSpeedDay++;
        if (eepromData.fanSpeedDay > 35) eepromData.fanSpeedDay = 11;
        eepromPendingSave = true;
      }
      if (upButtonPressed) {
        upButtonPressed = false;
        eepromData.fanSpeedNight++;
        if (eepromData.fanSpeedNight >= eepromData.fanSpeedDay) eepromData.fanSpeedNight = 10;
        eepromPendingSave = true;
      }
      displayTextBuffered(4, 30, "Brightness", TFT_YELLOW);
      displayFormattedText(172, 30, "%-3d%%", map(eepromData.brightness, 120, 250, 10, 100), TFT_CYAN);
      displayTextBuffered(4, 50, "Fan Sp.Day", TFT_YELLOW);
      displayFormattedText(172, 50, "%-3d%%", map(eepromData.fanSpeedDay, 11, 35, 10, 100), TFT_CYAN);
      displayTextBuffered(4, 70, "Fan Sp.Night", TFT_YELLOW);
      displayFormattedText(172, 70, "%-3d%%", map(eepromData.fanSpeedNight, 10, 34, 10, 100), TFT_CYAN);
      break;

    case 3:
      // 🕒 Light On/Off Times
      if (plusButtonPressed) {
        plusButtonPressed = false;
        eepromData.hourOn++;
        if (eepromData.hourOn >= 24) eepromData.hourOn = 0;
        eepromPendingSave = true;
      }
      if (minusButtonPressed) {
        minusButtonPressed = false;
        eepromData.hourOff++;
        if (eepromData.hourOff <= eepromData.hourOn) eepromData.hourOff = eepromData.hourOn + 1;
        eepromPendingSave = true;
      }
      displayTextBuffered(4, 30, "Light On", TFT_YELLOW);
      displayFormattedText(172, 30, "%02d:00", eepromData.hourOn, TFT_CYAN);
      displayTextBuffered(4, 50, "Light Off", TFT_YELLOW);
      displayFormattedText(172, 50, "%02d:00", eepromData.hourOff, TFT_CYAN);
      break;

    case 4:
      // 💧 Pump Settings
      if (plusButtonPressed) {
        plusButtonPressed = false;
        eepromData.hourPumpMorning++;
        if (eepromData.hourPumpMorning >= 24) eepromData.hourPumpMorning = 0;
        eepromPendingSave = true;
      }
      if (minusButtonPressed) {
        minusButtonPressed = false;
        eepromData.hourPumpNight++;
        if (eepromData.hourPumpNight >= 24) eepromData.hourPumpNight = 0;
        eepromPendingSave = true;
      }
      if (upButtonPressed) {
        upButtonPressed = false;
        eepromData.pumpTime++;
        if (eepromData.pumpTime >= 16) eepromData.pumpTime = 1;
        eepromPendingSave = true;
      }
      displayTextBuffered(4, 30, "Pump ON Day", TFT_YELLOW);
      displayFormattedText(172, 30, "%02d:00", eepromData.hourPumpMorning, TFT_CYAN);
      displayTextBuffered(4, 50, "Pump ON Night", TFT_YELLOW);
      displayFormattedText(172, 50, "%02d:00", eepromData.hourPumpNight, TFT_CYAN);
      displayTextBuffered(4, 70, "Time Pump Sec", TFT_YELLOW);
      displayFormattedText(172, 70, "%02d", eepromData.pumpTime, TFT_CYAN);
      break;
  }
  clearButtonFlags();  // 🧹 Prevents buttons from leaking to handleButtons()
}

void runIncubatorMode() {
  SensorData &s = currentSensor();

  if (s.temperature < 27.00) {
    digitalWrite(HEATER_PIN, HIGH);
  } else if (s.temperature > 28.00) {
    digitalWrite(HEATER_PIN, LOW);
  }

  digitalWrite(PUMP_PIN, LOW);
  digitalWrite(HUMIDIFIER_PIN, LOW);
  ledcWrite(FAN_PIN, fanRun ? eepromData.fanSpeedNight : 0);
  ledcWrite(LIGHT_PIN, incubatorLightControl ? incubatorBrightness : 0);

  displayTextBuffered(35, 10, "INCUBATOR MODE", TFT_YELLOW);
  char displayBuffer[50];
  snprintf(displayBuffer, sizeof(displayBuffer), "%s|%.1fC|%.1f%%",
           clockTime, s.temperature, s.humidity);
  displayTextBuffered(16, 60, displayBuffer, TFT_YELLOW);
  displayFormattedText(12, 90, "Air Quality %-3dPPM", s.airQuality, TFT_CYAN);
  displayTextBuffered(8, 300, "      ", TFT_BLACK);
  displayTextBuffered(88, 300, "      ", TFT_BLACK);
  displayTextBuffered(168, 300, "      ", TFT_BLACK);
}
