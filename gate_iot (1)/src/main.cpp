#include <Arduino.h>
#include <TFT_eSPI.h>
#include <qrcode.h>
#include <Preferences.h>
#include <Adafruit_NeoPixel.h>
#include <AceButton.h>
#include <ESP32Servo.h>
#include <HX711.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <time.h>

using namespace ace_button;

TFT_eSPI tft = TFT_eSPI();
Preferences prefs;
Servo gateServo;
HX711 loadcell;
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
HardwareSerial bridgeUart(1);
static const uint8_t RGB_LED_PIN = 42;
static const uint8_t RGB_LED_COUNT = 7;
Adafruit_NeoPixel rgbLed(RGB_LED_COUNT, RGB_LED_PIN, NEO_GRB + NEO_KHZ800);
static const uint8_t SERVO_PIN = 2;
static const uint8_t SERVO_OPEN_ANGLE = 90;
static const uint8_t SERVO_CLOSE_ANGLE = 0;
static const uint8_t LOADCELL_DOUT_PIN = 4;
static const uint8_t LOADCELL_SCK_PIN = 5;
static const float LOADCELL_CAL_FACTOR_DEFAULT = 1.0f;
static const uint8_t BRIDGE_UART_RX_PIN = 8;
static const uint8_t BRIDGE_UART_TX_PIN = 18;
static const uint32_t BRIDGE_UART_BAUD = 115200;
static uint32_t lastLoadcellMs = 0;
static float lastLoadcellUnits = 0.0f;
static bool loadcellReady = false;
static float loadcellScaleFactor = LOADCELL_CAL_FACTOR_DEFAULT;
static int32_t loadcellOffset = 0;
static bool loadcellHasOffset = false;
static uint32_t pendingBarieEntryMs = 0; // IO16 fired, cho xe on dinh tren can
static bool sensorBarieActive = false;   // IO16 dang =0 (xe van tren can)
static bool sensorOverloadActive = false; // xe qua tai, hien canh bao
static bool bridgePeerAlive = false;
static uint32_t bridgeLastPeerRxMs = 0;
static uint32_t bridgeLastPingMs = 0;
static String bridgeRxLine;
static bool startupRoleLocked = false;
static bool startupLocalFirst = false;
static bool mqttEnabled = true;
static bool mqttConnected = false;
static uint32_t lastWifiRetryMs = 0;
static uint32_t lastMqttRetryMs = 0;
static const bool RUNTIME_VERBOSE_LOG = false;

static void runtimeLog(const char* msg) {
  if (RUNTIME_VERBOSE_LOG) {
    Serial.println(msg);
  }
}

static void runtimeLog(const String& msg) {
  if (RUNTIME_VERBOSE_LOG) {
    Serial.println(msg);
  }
}

// Defaults are used the first time and can be changed via UART commands.
static const char* DEFAULT_BANK_BIN = "970418";    // BIDV
static const char* DEFAULT_ACCOUNT_NO = "96247TUG2211";
static const char* DEFAULT_ACCOUNT_NAME = "BIDV";
static const char* DEFAULT_CITY = "HANOI";
static const char* DEFAULT_NOTE = "GATEIOT";

struct RuntimeConfig {
  String bankBin;
  String accountNo;
  String accountName;
  String city;
  String note;
  String stationId;
  String wifiSsid;
  String wifiPass;
  String mqttHost;
  uint16_t mqttPort;
  String mqttUser;
  String mqttPass;
  String mqttSubTopic;
  String mqttPubTopic;
  String sheetUrl;
};

RuntimeConfig cfg;

struct PaymentConfig {
  bool enabled = true;
  float minDetectWeight = 5.0f;
  float limit1 = 330.0f;
  float limit2 = 660.0f;
  float limit3 = 1000.0f;
  uint32_t price1 = 10000;
  uint32_t price2 = 20000;
  uint32_t price3 = 30000;
};

struct PendingPayment {
  bool active = false;
  float vehicleWeight = 0.0f;
  uint32_t amount = 0;
  String code;
  uint32_t createdMs = 0;
};

PaymentConfig paymentCfg;
PendingPayment pendingPayment;

struct WaitingEntry {
  bool active = false;
  float vehicleWeight = 0.0f;
} waitingEntry;

static const uint8_t SENSOR_BARIE_PIN = 16;  // IO16: sensor loadcell phat hien xe tren can
static const uint8_t SENSOR_CAU_PIN = 15;   // IO15: sensor barie, xe qua barie -> dong barie
static const uint8_t SENSOR_EXIT_PIN = 17;  // IO17: xe ra khoi cau -> pop FIFO
static const uint8_t BUTTON_THU_CONG_PIN = 7;

enum BridgePhase : uint8_t {
  BRIDGE_ACTIVE = 0,
  BRIDGE_WAIT_DRAIN = 1,
};

struct BridgeRuntime {
  float maxWeight = 1000.0f;
  float windowSec = 120.0f;
  bool localGreen = true;
  BridgePhase phase = BRIDGE_ACTIVE;
  uint32_t phaseStartMs = 0;

  bool barrierOpen = false;
  float bridgeWeight = 0.0f;
  static const uint8_t kMaxVehicles = 20;
  float fifo[kMaxVehicles];
  uint8_t fifoHead = 0;
  uint8_t fifoTail = 0;
  uint8_t fifoCount = 0;

  uint32_t lastTftMs = 0;
};

static BridgeRuntime bridge;

enum InputId : uint8_t {
  INPUT_BARIE = 1,
  INPUT_CAU = 2,
  INPUT_THU_CONG = 3,
  INPUT_EXIT = 4,   // IO15: xe ra khoi cau
};

ButtonConfig inputConfig;       // IO15: sensor barie, 50ms
ButtonConfig pulseSensorConfig; // IO16, IO17: sensor pulse ngan, 15ms
ButtonConfig btnThuCongConfig;
AceButton inputBarie(&pulseSensorConfig, SENSOR_BARIE_PIN, HIGH, INPUT_BARIE);
AceButton inputCau(&inputConfig, SENSOR_CAU_PIN, HIGH, INPUT_CAU);
AceButton inputExit(&pulseSensorConfig, SENSOR_EXIT_PIN, HIGH, INPUT_EXIT);
AceButton inputThuCong(&btnThuCongConfig, BUTTON_THU_CONG_PIN, LOW, INPUT_THU_CONG);

static void drawBridgePanel(bool forceFull = false);
static void setBarrierOpen(bool open);
static void bridgeApplyLight();
static void drawWaitCapacityScreen();
static void bridgeTryEntry(const char* source);
static void bridgeTryExit(const char* source);
static bool parseAmount(const String& input, uint32_t& amount);
static void bridgeUartTick();
static void mqttTick();
static void bridgeCommitEntry(const char* source, float vehicleWeight);
static void startupShowWiFiConnection();
static void startupChooseInitialDirection();
static bool handleCommandLine(const String& line);

static String serialLineBuf = "";

static void processSerialIfAvailable() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      String line = serialLineBuf;
      serialLineBuf = "";
      line.trim();
      if (line.length() > 0) {
        handleCommandLine(line);
      }
      return;
    }
    if (serialLineBuf.length() < 128) {
      serialLineBuf += c;
    }
  }
}
static uint32_t paymentAmountForWeight(float weight);

static String fmtPrice(uint32_t v) {
  if (v == 0) return "--";
  if (v % 1000 == 0) return String(v / 1000) + "k d";
  return String(v) + " d";
}
static String createPaymentCode();
static void startPendingPayment(float vehicleWeight, const char* source);
static void handleMqttPaymentPayload(const char* topic, const uint8_t* payload, unsigned int length);
static void showQrForAmount(uint32_t amount, const String& noteOverride = "");

static const char* DEFAULT_STATION_ID = "B";
static const char* FIXED_WIFI_SSID = "doantotnghiep";
static const char* FIXED_WIFI_PASS = "123456789";
static const char* FIXED_MQTT_HOST = "103.252.136.76";
static const uint16_t FIXED_MQTT_PORT = 1883;
static const char* FIXED_MQTT_USER = "";
static const char* FIXED_MQTT_PASS = "";
static const char* FIXED_MQTT_API_KEY = "esp32_sim_01";
static const char* FIXED_MQTT_PUB_TOPIC = "gate/bridge/status";
static const char* FIXED_SHEET_URL = "https://script.google.com/macros/s/AKfycbyPKZcmHvO6XREPcPmzbrv10ap4qTLWHdx5x6Sz4arHflGPOhevtXkqmETDWo65IsQvCw/exec";

static const bool FIXED_PAY_MODE = true;
static const float FIXED_PAY_DETECT_MIN = 50.0f;
static const float FIXED_PAY_LIMIT1 = 150.0f;
static const float FIXED_PAY_LIMIT2 = 250.0f;
static const float FIXED_PAY_LIMIT3 = 500.0f;
static const uint32_t FIXED_PAY_PRICE1 = 4000;
static const uint32_t FIXED_PAY_PRICE2 = 6000;
static const uint32_t FIXED_PAY_PRICE3 = 8000;

static String buildFixedMqttSubTopic() {
  return String("esp32/") + String(FIXED_MQTT_API_KEY) + "/payment";
}

static String tlv(const char* tag, const String& value) {
  char lenBuf[3];
  snprintf(lenBuf, sizeof(lenBuf), "%02d", value.length());
  return String(tag) + String(lenBuf) + value;
}

static uint16_t crc16CCITT(const String& data) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < data.length(); i++) {
    crc ^= (uint16_t)((uint8_t)data[i]) << 8;
    for (uint8_t b = 0; b < 8; b++) {
      if (crc & 0x8000) {
        crc = (crc << 1) ^ 0x1021;
      } else {
        crc <<= 1;
      }
    }
  }
  return crc;
}

static String toAmountNoDecimal(uint32_t amount) {
  return String(amount);
}

static bool isDigitsOnly(const String& s) {
  if (s.length() == 0) return false;
  for (size_t i = 0; i < s.length(); i++) {
    if (s[i] < '0' || s[i] > '9') return false;
  }
  return true;
}

static void loadConfig() {
  prefs.begin("vietqr", true);
  cfg.bankBin = prefs.getString("bank", DEFAULT_BANK_BIN);
  cfg.accountNo = prefs.getString("stk", DEFAULT_ACCOUNT_NO);
  cfg.accountName = prefs.getString("name", DEFAULT_ACCOUNT_NAME);
  cfg.city = prefs.getString("city", DEFAULT_CITY);
  cfg.note = prefs.getString("note", DEFAULT_NOTE);
  cfg.stationId = prefs.getString("station", DEFAULT_STATION_ID);
  cfg.stationId.trim();
  cfg.stationId.toUpperCase();
  if (cfg.stationId != "A" && cfg.stationId != "B") {
    cfg.stationId = DEFAULT_STATION_ID;
  }

  cfg.wifiSsid = FIXED_WIFI_SSID;
  cfg.wifiPass = FIXED_WIFI_PASS;
  cfg.mqttHost = FIXED_MQTT_HOST;
  cfg.mqttPort = FIXED_MQTT_PORT;
  cfg.mqttUser = FIXED_MQTT_USER;
  cfg.mqttPass = FIXED_MQTT_PASS;
  cfg.mqttSubTopic = buildFixedMqttSubTopic();
  cfg.mqttPubTopic = FIXED_MQTT_PUB_TOPIC;
  cfg.sheetUrl = FIXED_SHEET_URL;

  paymentCfg.enabled = FIXED_PAY_MODE;
  paymentCfg.minDetectWeight = FIXED_PAY_DETECT_MIN;
  paymentCfg.limit1 = FIXED_PAY_LIMIT1;
  paymentCfg.limit2 = FIXED_PAY_LIMIT2;
  paymentCfg.limit3 = FIXED_PAY_LIMIT3;
  paymentCfg.price1 = FIXED_PAY_PRICE1;
  paymentCfg.price2 = FIXED_PAY_PRICE2;
  paymentCfg.price3 = FIXED_PAY_PRICE3;
  prefs.end();
}

static bool saveConfigField(const char* key, const String& value) {
  prefs.begin("vietqr", false);
  bool ok = prefs.putString(key, value) > 0;
  prefs.end();
  return ok;
}

static bool saveConfigFloat(const char* key, float value) {
  prefs.begin("vietqr", false);
  size_t written = prefs.putFloat(key, value);
  prefs.end();
  return written > 0;
}

static bool saveConfigLong(const char* key, int32_t value) {
  prefs.begin("vietqr", false);
  size_t written = prefs.putLong(key, value);
  prefs.end();
  return written > 0;
}

static bool saveConfigUInt(const char* key, uint32_t value) {
  prefs.begin("vietqr", false);
  size_t written = prefs.putUInt(key, value);
  prefs.end();
  return written > 0;
}

static bool saveConfigUShort(const char* key, uint16_t value) {
  prefs.begin("vietqr", false);
  size_t written = prefs.putUShort(key, value);
  prefs.end();
  return written > 0;
}

static bool saveConfigBool(const char* key, bool value) {
  prefs.begin("vietqr", false);
  size_t written = prefs.putBool(key, value);
  prefs.end();
  return written > 0;
}

static void printConfig() {
  Serial.println("--- CURRENT CONFIG ---");
  Serial.println("BANK_BIN : " + cfg.bankBin);
  Serial.println("ACCOUNT  : " + cfg.accountNo);
  Serial.println("NAME     : " + cfg.accountName);
  Serial.println("CITY     : " + cfg.city);
  Serial.println("NOTE     : " + cfg.note);
  Serial.println("STATION  : " + cfg.stationId);
  Serial.println("----------------------");
}

static void printNetworkConfig() {
  Serial.println("--- NETWORK CONFIG ---");
  Serial.println("WIFI SSID: " + cfg.wifiSsid);
  Serial.println("API KEY  : " + String(FIXED_MQTT_API_KEY));
  Serial.println("MQTT HOST: " + cfg.mqttHost);
  Serial.println("MQTT PORT: " + String(cfg.mqttPort));
  Serial.println("MQTT SUB : " + cfg.mqttSubTopic);
  Serial.println("MQTT PUB : " + cfg.mqttPubTopic);
  Serial.println("CONFIG   : FIXED IN FIRMWARE");
  Serial.println(String("MQTT RUN : ") + (mqttEnabled ? "ENABLED" : "DISABLED"));
  Serial.println(String("MQTT LINK: ") + (mqttConnected ? "CONNECTED" : "DISCONNECTED"));
  Serial.println("----------------------");
}

static void printPaymentConfig() {
  Serial.println("--- PAYMENT CONFIG ---");
  Serial.println(String("MODE      : ") + (paymentCfg.enabled ? "ON" : "OFF"));
  Serial.println(String("DETECT >= : ") + String(paymentCfg.minDetectWeight, 1) + " g");
  Serial.println(String("TIER1 <=  : ") + String(paymentCfg.limit1, 1) + " g -> " + String(paymentCfg.price1) + " VND");
  Serial.println(String("TIER2 <=  : ") + String(paymentCfg.limit2, 1) + " g -> " + String(paymentCfg.price2) + " VND");
  Serial.println(String("TIER3 <=  : ") + String(paymentCfg.limit3, 1) + " g -> " + String(paymentCfg.price3) + " VND");
  if (pendingPayment.active) {
    Serial.println(String("PENDING   : code=") + pendingPayment.code +
                   " amount=" + String(pendingPayment.amount) +
                   " weight=" + String(pendingPayment.vehicleWeight, 1));
  }
  Serial.println("----------------------");
}

static void printHelp() {
  Serial.println("Commands:");
  Serial.println("  SHOW");
  Serial.println("  HELP");
  Serial.println("  SET BANK <6-digit-bin>");
  Serial.println("  SET STK <account-no>");
  Serial.println("  SET NAME <receiver-name>");
  Serial.println("  SET CITY <city>");
  Serial.println("  SET NOTE <transfer-content>");
  Serial.println("  QR <amount>");
  Serial.println("  LEDTEST");
  Serial.println("  LED <RED|GREEN|YELLOW|OFF>");
  Serial.println("  LC SHOW");
  Serial.println("  LC TARE");
  Serial.println("  LC RAW");
  Serial.println("  LC READ [samples]");
  Serial.println("  LC ZERO");
  Serial.println("  LC OFFSET <raw_offset>");
  Serial.println("  LC SCALE <factor>");
  Serial.println("  LC CAL <known_weight>");
  Serial.println("  LC CALIB");
  Serial.println("  BR SHOW");
  Serial.println("  BR MAX <gram>");
  Serial.println("  BR WIN <sec>");
  Serial.println("  BR RESET");
  Serial.println("  TRIG IN");
  Serial.println("  TRIG OUT");
  Serial.println("  NET SHOW");
  Serial.println("  SET STATION <A|B>");
  Serial.println("  PAY SHOW");
  Serial.println("  WIFI/MQTT/PAY tiers are fixed in firmware");
  Serial.println("  <amount>");
  Serial.println("Examples:");
  Serial.println("  SET BANK 970423");
  Serial.println("  SET STK 0982583212");
  Serial.println("  SET NOTE DONHANG001");
  Serial.println("  LEDTEST");
  Serial.println("  LC TARE");
  Serial.println("  LC CAL 500");
  Serial.println("  BR MAX 1200");
  Serial.println("  TRIG IN");
  Serial.println("  QR 150000");
}

static void setServoAngle(uint8_t angle) {
  gateServo.write(angle);
  runtimeLog(String("SERVO -> ") + String(angle));
}

static void servoOpen() {
  setServoAngle(SERVO_OPEN_ANGLE); // 90 do
}

static void servoClose() {
  setServoAngle(SERVO_CLOSE_ANGLE); // 0 do
}

static void initLoadcell() {
  loadcell.begin(LOADCELL_DOUT_PIN, LOADCELL_SCK_PIN);

  uint32_t waitStart = millis();
  while (!loadcell.is_ready() && (millis() - waitStart) < 1000) {
    delay(50);
  }

  if (!loadcell.is_ready()) {
    Serial.println("LOADCELL: HX711 not ready (check DAT/SCK wiring)");
    loadcellReady = false;
    return;
  }

  loadcell.set_scale(loadcellScaleFactor);
  if (loadcellHasOffset) {
    loadcell.set_offset(loadcellOffset);
  } else {
    loadcell.tare();
    loadcellOffset = loadcell.get_offset();
  }
  loadcellReady = true;
  Serial.println(String("LOADCELL: ready on DAT=IO4 SCK=IO5 scale=") + String(loadcellScaleFactor, 6) +
                 String(" offset=") + String(loadcellOffset));
}

static float readLoadcellUnits(uint8_t samples = 5) {
  if (!loadcellReady) {
    return NAN;
  }
  // Cho HX711 san sang voi timeout 300ms - tranh block mai neu HX711 bi treo
  uint32_t t0 = millis();
  while (!loadcell.is_ready()) {
    if (millis() - t0 > 300) return NAN;
    delay(1);
  }
  return loadcell.get_units(samples);
}

static void updateLoadcell() {
  if (!loadcellReady) return;

  uint32_t now = millis();
  if (now - lastLoadcellMs < 300) return;
  lastLoadcellMs = now;

  float units = readLoadcellUnits(3);
  if (isnan(units)) return;

  if (fabs(units - lastLoadcellUnits) >= 5.0f) {
    lastLoadcellUnits = units;
  }

  Serial.printf("[LC] raw=%.1f smooth=%.1f thresh=%.1f\n",
                units, lastLoadcellUnits, paymentCfg.minDetectWeight);

  // Auto-trigger: khi phat hien co trong luong, lay 6 mau block de xac nhan
  // Khong dung rolling counter (de bi reset boi noise) - 1 lan doc block la du
  // Can phai ve < LC_ZERO_THRESHOLD trong LC_SETTLE_MS truoc khi duoc kich hoat lai
  static bool lcTriggered = false;
  static uint32_t lcZeroSinceMs = 0;
  static const float LC_ZERO_THRESHOLD = 10.0f;   // <10g = coi la trong khong
  static const uint32_t LC_SETTLE_MS = 1000;       // phai trong >= 1s moi cho can lai

  bool aboveThreshold = (lastLoadcellUnits >= paymentCfg.minDetectWeight);
  bool nearZero = (lastLoadcellUnits < LC_ZERO_THRESHOLD);

  if (nearZero) {
    if (lcZeroSinceMs == 0) lcZeroSinceMs = now;
  } else {
    lcZeroSinceMs = 0;
  }
  bool lcSettled = (lcZeroSinceMs != 0 && (now - lcZeroSinceMs) >= LC_SETTLE_MS);

  if (aboveThreshold) {
    if (lcSettled && !lcTriggered && !pendingPayment.active && pendingBarieEntryMs == 0) {
      bridgeTryEntry("LOADCELL");
      lcTriggered = true;
      lcZeroSinceMs = 0; // bat buoc can phai ve 0 truoc khi cho can lai
    }
  } else if (lcSettled) {
    lcTriggered = false;
  }
}

static void loadcellShow() {
  Serial.println("--- LOADCELL CONFIG ---");
  Serial.println(String("READY : ") + (loadcellReady ? "YES" : "NO"));
  Serial.println(String("DOUT  : IO") + String(LOADCELL_DOUT_PIN));
  Serial.println(String("SCK   : IO") + String(LOADCELL_SCK_PIN));
  Serial.println(String("OFFSET: ") + String(loadcellOffset));
  Serial.println(String("SCALE : ") + String(loadcellScaleFactor, 6));
  Serial.println("-----------------------");
}

static bool loadcellTare() {
  if (!loadcellReady || !loadcell.is_ready()) {
    Serial.println("LOADCELL: not ready");
    return false;
  }
  loadcell.tare(20);
  loadcellOffset = loadcell.get_offset();
  loadcellHasOffset = true;
  saveConfigLong("lc_offset", loadcellOffset);
  Serial.println("LOADCELL: tare done");
  return true;
}

static void loadcellReadRaw(uint8_t samples = 10) {
  if (!loadcellReady || !loadcell.is_ready()) {
    Serial.println("LOADCELL: not ready");
    return;
  }
  long raw = loadcell.read_average(samples);
  Serial.println(String("LOADCELL RAW -> ") + String(raw));
}

static void loadcellReadUnits(uint8_t samples = 5) {
  float units = readLoadcellUnits(samples);
  if (isnan(units)) {
    Serial.println("LOADCELL: read units failed");
    return;
  }
  Serial.println(String("LOADCELL UNITS -> ") + String(units, 3));
}

static void loadcellSetScale(float factor) {
  if (factor <= 0.0f) {
    Serial.println("LOADCELL: scale must be > 0");
    return;
  }

  loadcellScaleFactor = factor;
  loadcell.set_scale(loadcellScaleFactor);
  bool ok = saveConfigFloat("lc_scale", loadcellScaleFactor);

  Serial.println(ok ? "LOADCELL: scale saved" : "LOADCELL: scale set but save failed");
  Serial.println(String("LOADCELL SCALE -> ") + String(loadcellScaleFactor, 6));
}

static void loadcellSetOffset(int32_t offset) {
  loadcellOffset = offset;
  loadcellHasOffset = true;

  if (loadcellReady) {
    loadcell.set_offset(loadcellOffset);
  }

  bool ok = saveConfigLong("lc_offset", loadcellOffset);
  Serial.println(ok ? "LOADCELL: offset saved" : "LOADCELL: offset set but save failed");
  Serial.println(String("LOADCELL OFFSET -> ") + String(loadcellOffset));
}

static bool waitSerialEnter(uint32_t timeoutMs = 120000) {
  uint32_t startMs = millis();
  while (Serial.available()) Serial.read();

  while ((millis() - startMs) < timeoutMs) {
    while (Serial.available()) {
      char ch = (char) Serial.read();
      if (ch == '\n' || ch == '\r') {
        return true;
      }
    }
    delay(5);
  }
  return false;
}

static bool readKnownWeightFromSerial(uint32_t& weight, uint32_t timeoutMs = 180000) {
  uint32_t startMs = millis();
  bool gotDigit = false;
  weight = 0;

  while ((millis() - startMs) < timeoutMs) {
    while (Serial.available()) {
      char ch = (char) Serial.read();
      if (ch == '\r') continue;
      if (ch == '\n') {
        return gotDigit;
      }
      if (ch >= '0' && ch <= '9') {
        gotDigit = true;
        weight = (weight * 10U) + (uint32_t) (ch - '0');
      }
    }
    delay(5);
  }

  return false;
}

static void runLoadcellCalibrationWizard() {
  if (!loadcellReady || !loadcell.is_ready()) {
    Serial.println("LOADCELL: not ready");
    return;
  }

  Serial.println();
  Serial.println("CALIBRATION");
  Serial.println("===========");
  Serial.println("remove all weight from the loadcell");

  while (Serial.available()) Serial.read();
  Serial.println("and press enter");

  if (!waitSerialEnter()) {
    Serial.println("CALIB: timeout waiting Enter.");
    return;
  }

  Serial.println("Determine zero weight offset");
  loadcell.tare(20);
  loadcellOffset = loadcell.get_offset();
  loadcellHasOffset = true;
  saveConfigLong("lc_offset", loadcellOffset);

  Serial.print("OFFSET: ");
  Serial.println(loadcellOffset);
  Serial.println();

  Serial.println("place a weight on the loadcell");
  while (Serial.available()) Serial.read();
  Serial.println("enter the weight in (whole) grams and press enter");

  uint32_t knownWeight = 0;
  if (!readKnownWeightFromSerial(knownWeight) || knownWeight == 0) {
    Serial.println("CALIB: invalid/timeout weight input.");
    return;
  }

  long value = loadcell.get_value(20);
  float newScale = ((float) value) / ((float) knownWeight);
  if (newScale <= 0.0f) {
    Serial.println("CALIB: invalid scale from measurement.");
    return;
  }

  loadcellScaleFactor = newScale;
  loadcell.set_scale(loadcellScaleFactor);
  loadcell.set_offset(loadcellOffset);

  bool okOffset = saveConfigLong("lc_offset", loadcellOffset);
  bool okScale = saveConfigFloat("lc_scale", loadcellScaleFactor);

  Serial.print("WEIGHT: ");
  Serial.println(knownWeight);
  Serial.print("SCALE : ");
  Serial.println(loadcellScaleFactor, 6);
  Serial.println((okOffset && okScale) ? "CALIB: saved to NVS (per-station)" : "CALIB: set ok, save failed");
  Serial.print("Use: set_offset(");
  Serial.print(loadcellOffset);
  Serial.print("); set_scale(");
  Serial.print(loadcellScaleFactor, 6);
  Serial.println(");");
}

static void loadcellCalibrate(float knownWeight) {
  if (knownWeight <= 0.0f) {
    Serial.println("LOADCELL: known weight must be > 0");
    return;
  }
  if (!loadcellReady || !loadcell.is_ready()) {
    Serial.println("LOADCELL: not ready");
    return;
  }

  long value = loadcell.get_value(20);
  float newScale = ((float) value) / knownWeight;
  if (newScale <= 0.0f) {
    Serial.println("LOADCELL: calibration failed (invalid scale)");
    return;
  }

  loadcellSetScale(newScale);
  Serial.println(String("LOADCELL: calibrated with known weight ") + String(knownWeight, 3));
}

static uint32_t paymentAmountForWeight(float weight) {
  if (weight <= 0.0f) return 0;
  if (weight <= paymentCfg.limit1) return paymentCfg.price1;
  if (weight <= paymentCfg.limit2) return paymentCfg.price2;
  if (weight <= paymentCfg.limit3) return paymentCfg.price3;
  return 0;
}

static String createPaymentCode() {
  uint32_t r = (uint32_t) esp_random();
  char code[13];
  snprintf(code, sizeof(code), "DH%08X", r);
  return String(code);
}

static void bridgeUartSendLine(const String& line) {
  bridgeUart.print(line);
  bridgeUart.print('\n');
}

static void bridgeUartHandleLine(const String& line) {
  String upper = line;
  upper.trim();
  upper.toUpperCase();
  if (upper.length() == 0) return;

  if (upper.startsWith("PING")) {
    bool wasAlive = bridgePeerAlive;
    bridgePeerAlive = true;
    bridgeLastPeerRxMs = millis();
    if (!wasAlive) {
      runtimeLog("BRIDGE UART: peer link UP");
    }
    bridgeUartSendLine(String("PONG:") + cfg.stationId);
    return;
  }

  if (upper.startsWith("PONG")) {
    bool wasAlive = bridgePeerAlive;
    bridgePeerAlive = true;
    bridgeLastPeerRxMs = millis();
    if (!wasAlive) {
      runtimeLog("BRIDGE UART: peer link UP");
    }
    return;
  }

  if (upper.startsWith("START:")) {
    String starter = upper.substring(6);
    starter.trim();
    if (starter != "A" && starter != "B") {
      return;
    }

    if (!startupRoleLocked) {
      startupRoleLocked = true;
      startupLocalFirst = (starter == cfg.stationId);
      runtimeLog(String("STARTUP: first green selected by station ") + starter);
    }
    return;
  }

  // EXIT:<station> — xe da qua cau den tram nay, tram goc can dong barrier va pop FIFO
  if (upper.startsWith("EXIT:")) {
    runtimeLog(String("UART PEER: xe qua cau tu ") + upper.substring(5));
    bridgeTryExit("UART_PEER");
    if (!pendingPayment.active) drawBridgePanel();
    return;
  }

  // WAIT:<stationId> — peer chuyen VANG (dang xa xe), tram nay chuyen VANG cho san sang
  if (upper.startsWith("WAIT:")) {
    String target = upper.substring(5);
    target.trim();
    if (target == cfg.stationId && !bridge.localGreen) {
      bridge.phase = BRIDGE_WAIT_DRAIN; // VANG: bao hieu dang cho nhan quyen
      bridgeApplyLight();
      Serial.println("BRIDGE: nhan WAIT tu peer, chuyen VANG - cho lenh SWITCH");
      if (!pendingPayment.active) drawBridgePanel(true);
    }
    return;
  }

  // SWITCH:<stationId> — peer da xa xong, nhuong quyen XANH cho tram nay
  if (upper.startsWith("SWITCH:")) {
    String target = upper.substring(7);
    target.trim();
    if (target == cfg.stationId) {
      bridge.localGreen = true;
      bridge.phase = BRIDGE_ACTIVE;
      bridge.phaseStartMs = millis();
      bridgeApplyLight();
      Serial.println(String("BRIDGE: nhan SWITCH tu peer -> tram ") + cfg.stationId + " XANH");
      if (!pendingPayment.active) drawBridgePanel(true);
    }
    return;
  }
}

static void bridgeUartTick() {
  while (bridgeUart.available()) {
    char ch = (char) bridgeUart.read();
    if (ch == '\n' || ch == '\r') {
      if (bridgeRxLine.length() > 0) {
        bridgeUartHandleLine(bridgeRxLine);
        bridgeRxLine = "";
      }
    } else if (bridgeRxLine.length() < 120) {
      bridgeRxLine += ch;
    }
  }

  uint32_t now = millis();
  if (cfg.stationId == "A" && (now - bridgeLastPingMs >= 1000)) {
    bridgeLastPingMs = now;
    bridgeUartSendLine(String("PING:") + cfg.stationId);
  }

  if (bridgePeerAlive && (now - bridgeLastPeerRxMs > 5000)) {
    bridgePeerAlive = false;
    runtimeLog("BRIDGE UART: peer link DOWN");
  }
}

static void bridgeUartStartupPingCheck() {
  tft.fillScreen(TFT_WHITE);
  tft.setTextDatum(TL_DATUM);
  tft.fillRect(0, 0, tft.width(), 28, 0x4228); // dark gray header
  tft.setTextColor(TFT_WHITE, 0x4228);
  tft.drawString("KIEM TRA KET NOI", 8, 6, 2);
  tft.drawFastHLine(0, 28, tft.width(), TFT_BLACK);

  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString("TRAM", 8, 38, 2);
  tft.drawString(cfg.stationId, 72, 38, 4); // large station ID

  String pingMsg = (cfg.stationId == "A") ? "Dang tim tram B..." : "Cho tin hieu tram A...";
  tft.drawString(pingMsg, 8, 76, 2);

  Serial.println();
  Serial.println("=== Kiem tra ket noi ===");
  Serial.println(String("Tram: ") + cfg.stationId);

  uint32_t lastLogMs = 0;
  uint8_t dotCount = 0;
  while (!bridgePeerAlive) {
    bridgeUartTick();
    processSerialIfAvailable();
    if (millis() - lastLogMs >= 2000) {
      lastLogMs = millis();
      dotCount = (dotCount + 1) % 4;
      String dots(dotCount + 1, '.');
      tft.fillRect(8, 96, tft.width() - 16, 12, TFT_WHITE);
      tft.setTextColor(TFT_LIGHTGREY, TFT_WHITE);
      tft.drawString(dots, 8, 96, 1);
      Serial.println(pingMsg);
    }
    delay(20);
  }

  tft.fillRect(0, 68, tft.width(), 50, TFT_WHITE);
  tft.setTextColor(TFT_DARKGREEN, TFT_WHITE);
  tft.drawString("Da ket noi 2 tram!", 8, 76, 2);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString("Giu BTN7 de chon XANH truoc", 8, 100, 1);
  Serial.println("Da ket noi! Giu BTN7 5s de chon XANH.");
  delay(900);
}

static String wifiStatusText() {
  if (cfg.wifiSsid.length() == 0) return "NOT CFG";

  wl_status_t st = WiFi.status();
  if (st == WL_CONNECTED) return "CONNECTED";
  if (st == WL_NO_SSID_AVAIL) return "NO SSID";
  if (st == WL_CONNECT_FAILED) return "FAILED";
  if (st == WL_CONNECTION_LOST) return "LOST";
  return "CONNECTING";
}

static String pingStatusText() {
  if (cfg.stationId == "A") {
    return bridgePeerAlive ? "A->B LINKED" : "A->B PINGING";
  }
  return bridgePeerAlive ? "B LINKED" : "B WAIT PING";
}

static void startupShowWiFiConnection() {
  tft.fillScreen(TFT_WHITE);
  tft.setTextDatum(TL_DATUM);
  tft.fillRect(0, 0, tft.width(), 28, 0x001F); // dark blue header
  tft.setTextColor(TFT_WHITE, 0x001F);
  tft.drawString("KET NOI WiFi", 8, 6, 2);
  tft.drawFastHLine(0, 28, tft.width(), TFT_BLACK);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString(cfg.wifiSsid, 8, 36, 1);

  Serial.println();
  Serial.println("=== WiFi Startup ===");
  Serial.println(String("SSID: ") + cfg.wifiSsid);

  if (cfg.wifiSsid.length() == 0) {
    tft.setTextColor(TFT_RED, TFT_WHITE);
    tft.drawString("Chua cau hinh WiFi", 8, 60, 2);
    Serial.println("WiFi chua cau hinh");
    delay(900);
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
  lastWifiRetryMs = millis();

  uint32_t startMs = millis();
  uint32_t lastLogMs = 0;
  String lastLoggedStatus = "";
  uint8_t dotCount = 0;
  while ((millis() - startMs) < 12000) {
    wl_status_t st = WiFi.status();
    if (st == WL_CONNECTED) {
      tft.fillRect(0, 50, tft.width(), 60, TFT_WHITE);
      tft.setTextColor(TFT_DARKGREEN, TFT_WHITE);
      tft.drawString("Da ket noi!", 8, 54, 2);
      tft.setTextColor(TFT_BLACK, TFT_WHITE);
      tft.drawString(WiFi.localIP().toString(), 8, 78, 1);
      Serial.println(String("WiFi OK - IP: ") + WiFi.localIP().toString());
      // Dong bo NTP UTC+7 (Ho Chi Minh)
      configTime(7 * 3600, 0, "pool.ntp.org", "time.google.com");
      Serial.println("NTP: dong bo thoi gian UTC+7...");
      delay(900);
      return;
    }
    if (millis() - lastLogMs >= 500) {
      lastLogMs = millis();
      dotCount = (dotCount + 1) % 4;
      tft.fillRect(0, 50, tft.width(), 30, TFT_WHITE);
      tft.setTextColor(TFT_BLACK, TFT_WHITE);
      String dots(dotCount + 1, '.');
      tft.drawString(String("Dang ket noi") + dots, 8, 54, 2);
      String stText = wifiStatusText();
      if (stText != lastLoggedStatus) {
        lastLoggedStatus = stText;
        Serial.println(String("WiFi: ") + stText);
      }
    }
    delay(120);
  }

  tft.fillRect(0, 50, tft.width(), 30, TFT_WHITE);
  tft.setTextColor(TFT_RED, TFT_WHITE);
  tft.drawString("Khong ket noi duoc", 8, 54, 2);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString("Se thu lai khi chay", 8, 78, 1);
  Serial.println("WiFi: timeout, se retry sau");
  delay(900);
}

static void startupChooseInitialDirection() {
  const uint32_t holdRequiredMs = 5000;
  uint32_t holdStartMs = 0;

  startupRoleLocked = false;
  startupLocalFirst = false;

  tft.fillScreen(TFT_WHITE);
  tft.setTextDatum(TL_DATUM);
  tft.fillRect(0, 0, tft.width(), 28, 0x4228);
  tft.setTextColor(TFT_WHITE, 0x4228);
  tft.drawString("CHON HUONG KHOI DONG", 4, 6, 2);
  tft.drawFastHLine(0, 28, tft.width(), TFT_BLACK);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString("Giu BTN7 (5s) = TRAM NAY XANH", 8, 36, 1);
  tft.drawString("Tram kia giu truoc = tram nay DO", 8, 48, 1);

  Serial.println();
  Serial.println("=== Chon huong khoi dong ===");
  Serial.println("Giu BTN7 5s de chon tram nay XANH truoc.");

  while (!startupRoleLocked) {
    bridgeUartTick();
    processSerialIfAvailable();

    bool pressed = (digitalRead(BUTTON_THU_CONG_PIN) == HIGH);
    uint32_t now = millis();
    if (pressed) {
      if (holdStartMs == 0) holdStartMs = now;
      uint32_t heldMs = now - holdStartMs;
      uint32_t pct = (heldMs * tft.width()) / holdRequiredMs;
      if (pct > (uint32_t)tft.width()) pct = tft.width();

      // Progress bar
      tft.fillRect(0, 66, tft.width(), 20, TFT_LIGHTGREY);
      tft.fillRect(0, 66, (int)pct, 20, TFT_DARKGREEN);
      tft.setTextColor(TFT_WHITE, TFT_DARKGREEN);
      tft.drawString(String(heldMs / 1000.0f, 1) + "s / 5.0s", 8, 70, 1);

      if (heldMs >= holdRequiredMs) {
        startupRoleLocked = true;
        startupLocalFirst = true;
        bridgeUartSendLine(String("START:") + cfg.stationId);
        Serial.println("Startup: tram nay GREEN (LOCAL held BTN7 5s)");
        runtimeLog("STARTUP: local BTN7 hold 5s -> this station GREEN first");
        break;
      }
    } else {
      holdStartMs = 0;
      tft.fillRect(0, 66, tft.width(), 20, TFT_LIGHTGREY);
      tft.setTextColor(TFT_BLACK, TFT_LIGHTGREY);
      tft.drawString("Chua giu - dang cho...", 8, 70, 1);
    }
    delay(20);
  }

  tft.fillRect(0, 92, tft.width(), 36, TFT_WHITE);
  if (startupLocalFirst) {
    tft.fillRect(0, 92, tft.width(), 36, TFT_DARKGREEN);
    tft.setTextColor(TFT_WHITE, TFT_DARKGREEN);
    tft.drawString("TRAM NAY: >> XANH <<", 8, 100, 2);
    Serial.println("Startup result: XANH (GREEN first)");
  } else {
    tft.fillRect(0, 92, tft.width(), 36, TFT_RED);
    tft.setTextColor(TFT_WHITE, TFT_RED);
    tft.drawString("TRAM NAY: >> DO <<", 8, 100, 2);
    Serial.println("Startup result: DO (RED - peer GREEN first)");
  }
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  delay(700);
}

static void mqttPublishStatus(const char* eventName) {
  if (!mqttConnected || cfg.mqttPubTopic.length() == 0) return;

  JsonDocument doc;
  doc["station"] = cfg.stationId;
  doc["event"] = eventName;
  doc["bridgeWeight"] = bridge.bridgeWeight;
  doc["queue"] = bridge.fifoCount;
  doc["peerAlive"] = bridgePeerAlive;

  char payload[256];
  size_t len = serializeJson(doc, payload, sizeof(payload));
  mqttClient.publish(cfg.mqttPubTopic.c_str(), payload, len);
}

// Lay thoi gian NTP, tra ve false neu chua sync
static bool getNtpTime(char* dateBuf, char* timeBuf) {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo, 1000)) return false;
  strftime(dateBuf, 12, "%Y-%m-%d", &timeinfo);
  strftime(timeBuf, 10, "%H:%M:%S", &timeinfo);
  return true;
}

// Gui log thanh toan len Google Sheets (non-blocking du y HTTPS ~2s)
struct SheetLogTask {
  char sheetUrl[256];
  char dateStr[12];
  char timeStr[10];
  char stationId[4];
  int weight;
  uint32_t amount;
  char code[14];
  char source[16];
};

static void sheetLogTaskFn(void* param) {
  SheetLogTask* d = (SheetLogTask*)param;
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.begin(client, d->sheetUrl);
  http.addHeader("Content-Type", "application/json");
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(8000);

  String body = String("{\"date\":\"") + d->dateStr +
                "\",\"time\":\"" + d->timeStr +
                "\",\"station\":\"" + d->stationId +
                "\",\"weight\":" + String(d->weight) +
                ",\"amount\":" + String(d->amount) +
                ",\"code\":\"" + d->code +
                "\",\"source\":\"" + d->source + "\"}";

  int httpCode = http.POST(body);
  if (httpCode > 0) {
    Serial.println(String("[SHEET] HTTP ") + httpCode);
  } else {
    Serial.println(String("[SHEET] loi: ") + http.errorToString(httpCode));
  }
  http.end();
  delete d;
  vTaskDelete(NULL);
}

static void logToSheets(float weight, uint32_t amount,
                        const String& code, const char* source) {
  if (cfg.sheetUrl.length() == 0) return;
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[SHEET] WiFi chua ket noi, bo qua");
    return;
  }
  char dateStr[12], timeStr[10];
  if (!getNtpTime(dateStr, timeStr)) {
    Serial.println("[SHEET] NTP chua san sang, bo qua");
    return;
  }

  SheetLogTask* d = new SheetLogTask();
  if (!d) return;
  strncpy(d->sheetUrl, cfg.sheetUrl.c_str(), sizeof(d->sheetUrl) - 1);
  strncpy(d->dateStr, dateStr, sizeof(d->dateStr) - 1);
  strncpy(d->timeStr, timeStr, sizeof(d->timeStr) - 1);
  strncpy(d->stationId, cfg.stationId.c_str(), sizeof(d->stationId) - 1);
  d->weight = (int)weight;
  d->amount = amount;
  strncpy(d->code, code.c_str(), sizeof(d->code) - 1);
  strncpy(d->source, source, sizeof(d->source) - 1);

  // Chay ngam tren FreeRTOS task rieng, khong block main loop
  BaseType_t ok = xTaskCreate(sheetLogTaskFn, "sheetLog", 8192, d, 1, NULL);
  if (ok != pdPASS) {
    Serial.println("[SHEET] Khong tao duoc task, bo qua");
    delete d;
  }
}

static void handleMqttPaymentPayload(const char* topic, const uint8_t* payload, unsigned int length) {
  if (cfg.mqttSubTopic.length() == 0 || String(topic) != cfg.mqttSubTopic) return;

  String rawJson = String((const char*)payload, length);
  Serial.println(String("MQTT RAW [") + topic + "]: " + rawJson);

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload, length);
  if (err) {
    Serial.println(String("MQTT: invalid payment JSON: ") + err.c_str());
    return;
  }

  String transferType = doc["transferType"] | "";
  String content = doc["content"] | "";
  uint32_t transferAmount = (uint32_t) (doc["transferAmount"] | 0);

  // SePay wraps fields under "raw" object
  if (doc["raw"].is<JsonObject>()) {
    JsonObject raw = doc["raw"];
    if (transferType.length() == 0) transferType = raw["transferType"] | "";
    if (content.length() == 0)      content      = raw["content"] | "";
    if (transferAmount == 0)        transferAmount = (uint32_t)(raw["transferAmount"] | 0);
  }
  // SePay also has "payment.content" and "payment.amount"
  if (doc["payment"].is<JsonObject>()) {
    JsonObject pay = doc["payment"];
    if (content.length() == 0) content = pay["content"] | "";
    if (transferAmount == 0)   transferAmount = (uint32_t)(pay["amount"] | 0);
  }

  if (!pendingPayment.active) {
    Serial.println("MQTT PAY: no pending payment, ignored");
    return;
  }

  if (transferType != "in") {
    Serial.println("MQTT PAY: ignored transferType != in");
    return;
  }

  String expectedUpper = pendingPayment.code;
  expectedUpper.toUpperCase();
  String contentUpper = content;
  contentUpper.toUpperCase();

  bool codeMatch = (contentUpper.indexOf(expectedUpper) >= 0);
  if (!codeMatch) {
    Serial.println(String("MQTT PAY: content not match, need ") + pendingPayment.code);
    return;
  }

  if (transferAmount < pendingPayment.amount) {
    Serial.println(String("MQTT PAY: amount too low ") + String(transferAmount) +
                   " < " + String(pendingPayment.amount));
    return;
  }

  if ((bridge.bridgeWeight + pendingPayment.vehicleWeight) > bridge.maxWeight) {
    // Cau qua tai: xe da thanh toan nhung phai cho - barite mo khi du trong tai
    Serial.println(String("WAIT_ENTRY: cau qua tai (") +
                   String(bridge.bridgeWeight, 0) + "+" +
                   String(pendingPayment.vehicleWeight, 0) + ">" +
                   String(bridge.maxWeight, 0) + "g), cho xe khac ra...");
    waitingEntry.active = true;
    waitingEntry.vehicleWeight = pendingPayment.vehicleWeight;
    pendingPayment.active = false;
    drawWaitCapacityScreen();
    return;
  }

  Serial.println(String("PAYMENT OK: code=") + pendingPayment.code +
                 " amount=" + String(transferAmount));
  // Luu lai truoc khi clear pendingPayment
  float logWeight = pendingPayment.vehicleWeight;
  uint32_t logAmount = transferAmount;
  String logCode = pendingPayment.code;
  bridgeCommitEntry("MQTT_PAY", pendingPayment.vehicleWeight);
  pendingPayment.active = false;
  mqttPublishStatus("payment_ok");
  drawBridgePanel(true);
  // Ghi log len Google Sheets (sau khi ve man hinh chinh)
  logToSheets(logWeight, logAmount, logCode, "MQTT_PAY");
}

static void mqttCallback(char* topic, byte* payload, unsigned int length) {
  Serial.println(String("MQTT CB: topic=") + topic + " len=" + String(length));
  handleMqttPaymentPayload(topic, payload, length);
}

static void ensureWiFiConnected() {
  if (cfg.wifiSsid.length() == 0) return;
  if (WiFi.status() == WL_CONNECTED) return;

  uint32_t now = millis();
  if (now - lastWifiRetryMs < 6000) return;

  lastWifiRetryMs = now;
  runtimeLog(String("WIFI: connecting SSID=") + cfg.wifiSsid);
  WiFi.mode(WIFI_STA);
  WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
}

static void ensureMqttConnected() {
  if (!mqttEnabled || cfg.mqttHost.length() == 0) {
    mqttConnected = false;
    return;
  }

  if (WiFi.status() != WL_CONNECTED) {
    mqttConnected = false;
    return;
  }

  if (mqttClient.connected()) {
    mqttConnected = true;
    return;
  }

  uint32_t now = millis();
  if (now - lastMqttRetryMs < 4000) return;
  lastMqttRetryMs = now;

  String clientId = String("gate-") + cfg.stationId + "-" + String((uint32_t) (ESP.getEfuseMac() & 0xFFFFFF), HEX);
  bool ok = false;
  if (cfg.mqttUser.length() > 0) {
    ok = mqttClient.connect(clientId.c_str(), cfg.mqttUser.c_str(), cfg.mqttPass.c_str());
  } else {
    ok = mqttClient.connect(clientId.c_str());
  }

  Serial.println(String("MQTT: connecting clientId=") + clientId +
                 " host=" + cfg.mqttHost + ":" + String(cfg.mqttPort) +
                 " wifi_ip=" + WiFi.localIP().toString());
  if (ok) {
    mqttConnected = true;
    if (cfg.mqttSubTopic.length() > 0) {
      bool subOk = mqttClient.subscribe(cfg.mqttSubTopic.c_str());
      Serial.println(String("MQTT: connected OK, sub topic=") + cfg.mqttSubTopic +
                     (subOk ? " -> SUBSCRIBED" : " -> SUBSCRIBE FAILED"));
    } else {
      Serial.println("MQTT: connected OK, sub topic is EMPTY!");
    }
    mqttPublishStatus("mqtt_connected");
  } else {
    mqttConnected = false;
    Serial.println(String("MQTT: connect FAILED state=") + String(mqttClient.state()) +
                   " (0=ok,1=proto,2=clientid,3=unavail,4=badcred,5=unauth,-2=lost,-3=timeout)");
  }
}

static void mqttTick() {
  ensureWiFiConnected();
  if (!mqttClient.connected()) {
    // Chi set server/callback khi chua connect de tranh reset callback trong luc dang nhan
    mqttClient.setServer(cfg.mqttHost.c_str(), cfg.mqttPort);
    mqttClient.setCallback(mqttCallback);
  }
  ensureMqttConnected();
  if (mqttClient.connected()) {
    mqttClient.loop();
  }
}

static void startPendingPayment(float vehicleWeight, const char* source) {
  if (pendingPayment.active) {
    Serial.println("PAYMENT pending: wait current transaction");
    return;
  }

  uint32_t amount = paymentAmountForWeight(vehicleWeight);
  if (amount == 0) {
    Serial.println(String("ENTRY blocked (") + source + "): weight out of tariff range");
    return;
  }

  if (!mqttEnabled || cfg.mqttHost.length() == 0 || cfg.mqttSubTopic.length() == 0) {
    Serial.println("PAYMENT blocked: MQTT config missing (SET MQTT_*)");
    return;
  }

  pendingPayment.active = true;
  pendingPayment.vehicleWeight = vehicleWeight;
  pendingPayment.amount = amount;
  pendingPayment.code = createPaymentCode();
  pendingPayment.createdMs = millis();

  showQrForAmount(amount, pendingPayment.code);
  Serial.println(String("PAYMENT START: code=") + pendingPayment.code +
                 " amount=" + String(amount) +
                 " weight=" + String(vehicleWeight, 1));
  Serial.println("Waiting payment callback from MQTT...");
  mqttPublishStatus("payment_pending");
}

static const char* inputName(uint8_t id) {
  switch (id) {
    case INPUT_BARIE:    return "BARIE_MO_LOADCELL";
    case INPUT_CAU:      return "XE_VAO_CAU_DONG_BARIE";
    case INPUT_EXIT:     return "XE_RA_KHOI_CAU";
    case INPUT_THU_CONG: return "NUT_THU_CONG";
    default: return "UNKNOWN";
  }
}

static void handleInputEvent(AceButton* button, uint8_t eventType, uint8_t buttonState) {
  (void) buttonState;

  if (eventType == AceButton::kEventPressed) {
    uint8_t id = button->getId();
    runtimeLog(String("INPUT ") + inputName(id) + " -> ACTIVE");
    if (id == INPUT_BARIE) {
      // IO16: sensor loadcell phat hien xe tren can (0=co xe)
      // Dat timer, sau 700ms moi doc can de xe kip dat len ban can
      sensorBarieActive = true;
      if (!pendingPayment.active && bridge.localGreen) {
        pendingBarieEntryMs = millis();
        Serial.println("IO16: xe phat hien tren can, cho 700ms roi can...");
        if (!pendingPayment.active) drawBridgePanel();
      }
    } else if (id == INPUT_CAU) {
      // IO15: xe bat dau len cau (qua barie) → chi dong barie
      Serial.println("IO15: xe bat dau len cau, dong barie");
      setBarrierOpen(false);
    } else if (id == INPUT_EXIT) {
      // IO17: xe ra khoi cau phia ben kia → tu dong gui EXIT UART ve tram nguon
      // Tram nhan EXIT: bridgeTryExit duoc xu ly trong UART receive handler
      if (bridgePeerAlive) {
        bridgeUartSendLine(String("EXIT:") + cfg.stationId);
        Serial.println("IO17: xe ra khoi cau, gui EXIT -> peer");
      } else {
        // Don tram (khong co peer): xu ly exit local
        Serial.println("IO17: xe ra khoi cau, xu ly local (no peer)");
        bridgeTryExit("IO17");
      }
    } else if (id == INPUT_THU_CONG) {
      // Neu dang cho QR thanh toan → BTN7 = xac nhan tien mat ngay lap tuc
      if (pendingPayment.active) {
        Serial.println("BTN7: xac nhan tien mat - coi nhu thanh toan thanh cong");
        float logWeight = pendingPayment.vehicleWeight;
        uint32_t logAmount = pendingPayment.amount;
        String logCode = pendingPayment.code;
        bridgeCommitEntry("BTN7_CASH", pendingPayment.vehicleWeight);
        pendingPayment.active = false;
        mqttPublishStatus("payment_ok");
        drawBridgePanel(true);
        logToSheets(logWeight, logAmount, logCode, "BTN7_CASH");
      } else {
        Serial.println("BTN7: giu 5s de entry/exit...");
      }
    }
    if (!pendingPayment.active) {
      drawBridgePanel();
    }
  } else if (eventType == AceButton::kEventLongPressed) {
    if (button->getId() == INPUT_THU_CONG && !pendingPayment.active) {
      Serial.println("BTN7: da giu 5s - xu ly entry/exit");
      if (bridge.localGreen && bridge.phase == BRIDGE_ACTIVE) {
        bridgeTryEntry("BTN7");
      } else {
        if (bridge.fifoCount > 0) {
          bridgeTryExit("BTN7");
        } else if (bridgePeerAlive) {
          bridgeUartSendLine(String("EXIT:") + cfg.stationId);
          Serial.println("BTN7: relay EXIT -> peer");
        } else {
          bridgeTryExit("BTN7");
        }
      }
      if (!pendingPayment.active) drawBridgePanel();
    }
  } else if (eventType == AceButton::kEventReleased) {
    uint8_t rid = button->getId();
    runtimeLog(String("INPUT ") + inputName(rid) + " -> IDLE");
    if (rid == INPUT_BARIE) {
      sensorBarieActive = false;
      pendingBarieEntryMs = 0;
      Serial.println("IO16: xe roi khoi can (sensor =1)");
      if (!pendingPayment.active) drawBridgePanel(true);
    } else if (rid == INPUT_CAU) {
      Serial.println("IO15: sensor barie = idle");
    } else if (rid == INPUT_EXIT) {
      Serial.println("IO17: sensor xe ra cau = idle");
    }
  }
}

static void initInputs() {
  pinMode(SENSOR_BARIE_PIN, INPUT_PULLUP);
  pinMode(SENSOR_CAU_PIN, INPUT_PULLUP);
  pinMode(SENSOR_EXIT_PIN, INPUT_PULLUP);
  pinMode(BUTTON_THU_CONG_PIN, INPUT_PULLDOWN);

  inputConfig.setEventHandler(handleInputEvent);
  inputConfig.setDebounceDelay(50); // IO15: sensor barie, can loc nhieu

  pulseSensorConfig.setEventHandler(handleInputEvent);
  pulseSensorConfig.setDebounceDelay(15); // IO16/IO17: sensor pulse ngan, nhat thay doi trang thai la ok

  btnThuCongConfig.setEventHandler(handleInputEvent);
  btnThuCongConfig.setDebounceDelay(50);
  btnThuCongConfig.setFeature(ButtonConfig::kFeatureLongPress);
  btnThuCongConfig.setLongPressDelay(5000);

  runtimeLog("INPUT INIT: IO16=LOADCELL_DETECT(15ms), IO15=BARIE_CLOSE(50ms), IO17=EXIT(15ms), IO7=THU_CONG");
}

static void setRgbColor(uint8_t r, uint8_t g, uint8_t b) {
  for (uint8_t i = 0; i < RGB_LED_COUNT; i++) {
    rgbLed.setPixelColor(i, rgbLed.Color(r, g, b));
  }
  rgbLed.show();
}

static void runRgbLedTest() {
  runtimeLog("LED test: RED -> GREEN -> YELLOW");
  setRgbColor(255, 0, 0);
  delay(400);
  setRgbColor(0, 255, 0);
  delay(400);
  setRgbColor(255, 180, 0);
  delay(500);
  setRgbColor(0, 0, 0);
  runtimeLog("LED test done.");
}

static bool bridgeFifoPush(float weight) {
  if (bridge.fifoCount >= BridgeRuntime::kMaxVehicles) return false;
  bridge.fifo[bridge.fifoTail] = weight;
  bridge.fifoTail = (bridge.fifoTail + 1) % BridgeRuntime::kMaxVehicles;
  bridge.fifoCount++;
  return true;
}

static bool bridgeFifoPop(float& weight) {
  if (bridge.fifoCount == 0) return false;
  weight = bridge.fifo[bridge.fifoHead];
  bridge.fifoHead = (bridge.fifoHead + 1) % BridgeRuntime::kMaxVehicles;
  bridge.fifoCount--;
  return true;
}

static void setBarrierOpen(bool open) {
  if (bridge.barrierOpen == open) return;
  bridge.barrierOpen = open;
  if (open) {
    servoOpen();
    runtimeLog("BARIE -> OPEN");
  } else {
    servoClose();
    runtimeLog("BARIE -> CLOSE");
  }
}

static void bridgeApplyLight() {
  if (bridge.localGreen && bridge.phase == BRIDGE_ACTIVE) {
    setRgbColor(0, 255, 0);     // XANH: tram nay duoc quyen cho xe qua
  } else if (!bridge.localGreen && bridge.phase == BRIDGE_WAIT_DRAIN) {
    setRgbColor(255, 180, 0);   // VANG: nhan WAIT tu peer, dang cho lenh XANH
  } else {
    setRgbColor(255, 0, 0);     // DO: tram nay dang xa xe HOAC dang cho luot kia
  }
}

static float bridgeTimeRemainSec() {
  if (bridge.phase != BRIDGE_ACTIVE) return 0.0f;
  float elapsed = (millis() - bridge.phaseStartMs) / 1000.0f;
  float remain = bridge.windowSec - elapsed;
  return remain > 0.0f ? remain : 0.0f;
}

static void drawWaitCapacityScreen() {
  tft.setTextDatum(TL_DATUM);
  tft.fillRect(0, 0, tft.width(), 28, 0x001F); // dark blue header
  tft.setTextColor(TFT_WHITE, 0x001F);
  tft.drawString("CHO TRONG TAI CAU", 8, 6, 2);
  tft.drawFastHLine(0, 28, tft.width(), TFT_BLACK);
  tft.fillRect(0, 29, tft.width(), tft.height() - 29, TFT_WHITE);

  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString("Xe da thanh toan, dang cho vao cau", 8, 34, 1);

  tft.setTextColor(TFT_RED, TFT_WHITE);
  tft.drawString("Tren cau: " + String((int)bridge.bridgeWeight) +
                 "/" + String((int)bridge.maxWeight) + "g", 8, 50, 2);

  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString("Xe cho vao: " + String((int)waitingEntry.vehicleWeight) + "g", 8, 78, 2);

  float need = (bridge.bridgeWeight + waitingEntry.vehicleWeight) - bridge.maxWeight;
  if (need > 0) {
    tft.setTextColor(0xFD20, TFT_WHITE); // orange
    tft.drawString("Cho " + String((int)need) + "g ra khoi cau...", 8, 106, 2);
  }
  tft.setTextColor(TFT_DARKGREEN, TFT_WHITE);
  tft.drawString("Barite tu dong mo khi du trong tai", 8, 150, 1);
}

static void drawBridgePanel(bool forceFull) {
  if (pendingPayment.active) return;
  if (waitingEntry.active) { drawWaitCapacityScreen(); return; }

  uint32_t now = millis();
  if (!forceFull && (now - bridge.lastTftMs) < 350) return;
  bridge.lastTftMs = now;

  tft.setTextDatum(TL_DATUM);
  // isGreen: dang XANH va nhan xe
  // isYellow: nhan WAIT tu peer, dang chuan bi nhan quyen XANH
  bool isGreen  = bridge.localGreen && (bridge.phase == BRIDGE_ACTIVE);
  bool isYellow = !bridge.localGreen && (bridge.phase == BRIDGE_WAIT_DRAIN);

  // === HEADER: colored background ===
  uint16_t hdrColor = isGreen ? TFT_DARKGREEN : (isYellow ? 0xFD20 : TFT_RED);
  if (forceFull) tft.fillScreen(TFT_WHITE);
  tft.fillRect(0, 0, tft.width(), 28, hdrColor);
  tft.setTextColor(TFT_WHITE, hdrColor);
  String hdrDir = isGreen ? ">> XANH <<" : (isYellow ? ">> VANG <<" : ">> DO <<");
  String hdrText = String("TRAM ") + cfg.stationId + "   " + hdrDir;
  tft.drawString(hdrText, 8, 6, 2);
  tft.drawFastHLine(0, 28, tft.width(), TFT_BLACK);

  // === WEIGHT (font 4 = large) ===
  tft.fillRect(0, 29, tft.width(), 55, TFT_WHITE);
  String weightStr;
  uint32_t livePrice = 0;
  if (!loadcellReady) {
    weightStr = "-- g";
    tft.setTextColor(TFT_LIGHTGREY, TFT_WHITE);
  } else if (lastLoadcellUnits < paymentCfg.minDetectWeight) {
    weightStr = "0 g";
    tft.setTextColor(TFT_LIGHTGREY, TFT_WHITE);
  } else {
    weightStr = String((int)lastLoadcellUnits) + " g";
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    livePrice = paymentAmountForWeight(lastLoadcellUnits);
  }
  tft.drawString(weightStr, 8, 32, 4);

  // === PRICE ===
  tft.setTextColor(livePrice > 0 ? TFT_DARKGREEN : TFT_LIGHTGREY, TFT_WHITE);
  tft.drawString(String("GIA: ") + fmtPrice(livePrice), 8, 62, 2);

  tft.drawFastHLine(0, 82, tft.width(), TFT_LIGHTGREY);

  // === BRIDGE INFO (compact) ===
  tft.fillRect(0, 83, tft.width(), 55, TFT_WHITE);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString("Cau: " + String((int)bridge.bridgeWeight) + "/" + String((int)bridge.maxWeight) + "g", 8, 86, 1);
  tft.drawString("Xe: " + String(bridge.fifoCount), 175, 86, 1);

  float remain = bridgeTimeRemainSec();
  if (bridge.phase == BRIDGE_ACTIVE) {
    tft.setTextColor(remain < 10.0f ? TFT_RED : TFT_BLACK, TFT_WHITE);
    tft.drawString("Con lai: " + String((int)remain) + "s", 8, 98, 2);
  } else {
    tft.setTextColor(TFT_RED, TFT_WHITE);
    tft.drawString("Cho xe ra khoi cau...", 8, 98, 2);
  }

  tft.drawFastHLine(0, 120, tft.width(), TFT_LIGHTGREY);

  // === STATUS ROW (compact font 1) ===
  tft.fillRect(0, 121, tft.width(), 16, TFT_WHITE);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  String wSt = (wifiStatusText() == "CONNECTED") ? "W:OK" : "W:--";
  String lSt = bridgePeerAlive ? "Lnk:OK" : "Lnk:--";
  String mSt = mqttConnected ? "M:OK" : "M:--";
  tft.drawString(wSt + "  " + lSt + "  " + mSt, 8, 123, 1);

  tft.drawFastHLine(0, 137, tft.width(), TFT_BLACK);

  // === ACTION AREA ===
  tft.fillRect(0, 138, tft.width(), tft.height() - 138, TFT_WHITE);
  bool canInvite = isGreen && (bridge.phase == BRIDGE_ACTIVE) &&
                   loadcellReady && (bridge.bridgeWeight < bridge.maxWeight) &&
                   !sensorBarieActive;

  if (!isGreen) {
    tft.setTextColor(TFT_RED, TFT_WHITE);
    tft.drawString("Den DO - Cho luot kia", 8, 150, 2);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawString("Khong cho xe qua", 8, 174, 1);
  } else if (bridge.phase == BRIDGE_WAIT_DRAIN) {
    tft.setTextColor(TFT_RED, TFT_WHITE);
    tft.drawString("Cho xe ra khoi cau...", 8, 150, 2);
  } else if (!loadcellReady) {
    tft.setTextColor(TFT_RED, TFT_WHITE);
    tft.drawString("Loadcell chua san sang", 8, 150, 2);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawString("Go: LC REINIT tren Serial", 8, 174, 1);
  } else if (pendingBarieEntryMs > 0) {
    tft.setTextColor(TFT_DARKGREEN, TFT_WHITE);
    tft.drawString("Xe da len can!", 8, 150, 2);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawString("Dang tinh tien, cho QR...", 8, 174, 1);
  } else if (sensorOverloadActive) {
    tft.setTextColor(TFT_RED, TFT_WHITE);
    tft.drawString("QUA TAI CAU!", 8, 150, 2);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawString("Cho xe ra khoi cau roi moi vao", 8, 174, 1);
    tft.drawString(String("Tren cau: ") + String((int)bridge.bridgeWeight) +
                   "/" + String((int)bridge.maxWeight) + "g", 8, 190, 1);
  } else if (bridge.barrierOpen) {
    tft.setTextColor(TFT_DARKGREEN, TFT_WHITE);
    tft.drawString("THANH TOAN OK!", 8, 150, 2);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawString("Barite da mo - moi xe vao cau", 8, 174, 1);
  } else if (lastLoadcellUnits >= paymentCfg.minDetectWeight) {
    tft.setTextColor(TFT_DARKGREEN, TFT_WHITE);
    tft.drawString("Dang can - cho on dinh...", 8, 150, 2);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawString("He thong tu tinh gia va hien QR", 8, 174, 1);
  } else if (sensorBarieActive) {
    tft.setTextColor(0xFD20, TFT_WHITE); // orange
    tft.drawString("Xe van tren can...", 8, 150, 2);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawString("Cho xe ra khoi can roi moi xe vao", 8, 174, 1);
  } else if (canInvite) {
    tft.setTextColor(TFT_DARKGREEN, TFT_WHITE);
    tft.drawString("Den XANH - Moi xe vao", 8, 150, 2);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawString("Len can, tu dong tinh tien + QR", 8, 174, 1);
  } else {
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawString("Dang xu ly...", 8, 150, 2);
  }
}

static void bridgeResetRuntime() {
  bridge.phase = BRIDGE_ACTIVE;
  bridge.localGreen = startupLocalFirst;
  bridge.phaseStartMs = millis();
  bridge.bridgeWeight = 0.0f;
  bridge.fifoHead = 0;
  bridge.fifoTail = 0;
  bridge.fifoCount = 0;
  pendingPayment.active = false;
  setBarrierOpen(false);
  bridgeApplyLight();
  runtimeLog("BRIDGE: reset runtime");
}

static void bridgeSwitchDirectionIfNeeded() {
  // Chi xu ly khi tram XANH dang xa xe va cau da trong
  if (bridge.localGreen && bridge.phase == BRIDGE_WAIT_DRAIN && bridge.fifoCount == 0) {
    if (waitingEntry.active) {
      waitingEntry.active = false;
      Serial.println("WAIT_ENTRY: huy - doi chieu, xe phai can lai");
    }
    if (pendingPayment.active) {
      pendingPayment.active = false;
      Serial.println("PAYMENT: huy - doi chieu, QR het hieu luc");
    }
    sensorOverloadActive = false;

    bridge.localGreen = false;
    bridge.phase = BRIDGE_ACTIVE;
    bridge.phaseStartMs = millis();
    bridgeApplyLight(); // DO

    if (bridgePeerAlive) {
      String peerId = (cfg.stationId == "A") ? "B" : "A";
      bridgeUartSendLine(String("SWITCH:") + peerId);
      Serial.println(String("BRIDGE: cau trong, chuyen DO, gui SWITCH -> tram ") + peerId);
    } else {
      // Standalone: tu reset XANH
      bridge.localGreen = true;
      bridge.phaseStartMs = millis();
      bridgeApplyLight();
      Serial.println("BRIDGE: standalone, reset XANH");
    }
    if (!pendingPayment.active) drawBridgePanel(true);
  }
  // Neu dang DO hoac VANG-cho: khong tu chuyen, doi SWITCH tu peer
}

static void bridgeTick() {
  static uint32_t lastWaitResendMs = 0;

  // Chi tram XANH moi tu chuyen sang VANG khi het gio
  if (bridge.localGreen && bridge.phase == BRIDGE_ACTIVE && bridgeTimeRemainSec() <= 0.0f) {
    bridge.phase = BRIDGE_WAIT_DRAIN;
    bridgeApplyLight(); // DO: localGreen=true nhung WAIT_DRAIN -> do theo logic moi
    Serial.println("BRIDGE: het xanh -> DO, xa xe roi gui SWITCH cho peer");
    lastWaitResendMs = millis(); // khoi dong timer gui lai WAIT
    // Thong bao peer chuan bi (chuyen VANG)
    if (bridgePeerAlive) {
      String peerId = (cfg.stationId == "A") ? "B" : "A";
      bridgeUartSendLine(String("WAIT:") + peerId);
      Serial.println(String("BRIDGE: gui WAIT -> tram ") + peerId + " chuyen VANG");
    }
  }

  // Gui lai WAIT moi 2s trong khi dang xa xe - tranh mat goi UART khien tram kia ket do
  if (bridge.localGreen && bridge.phase == BRIDGE_WAIT_DRAIN && bridgePeerAlive) {
    if (millis() - lastWaitResendMs >= 2000) {
      lastWaitResendMs = millis();
      String peerId = (cfg.stationId == "A") ? "B" : "A";
      bridgeUartSendLine(String("WAIT:") + peerId);
    }
  }

  bridgeSwitchDirectionIfNeeded();
  // Auto-commit khi xe dang cho va cau da co cho
  if (waitingEntry.active && !pendingPayment.active &&
      (bridge.bridgeWeight + waitingEntry.vehicleWeight) <= bridge.maxWeight) {
    Serial.println("WAIT_ENTRY: du trong tai, mo barite cho xe vao");
    float w = waitingEntry.vehicleWeight;
    waitingEntry.active = false;
    bridgeCommitEntry("WAIT_ENTRY", w);
  }
  if (!pendingPayment.active) {
    drawBridgePanel(false);
  }
}

static void bridgeCommitEntry(const char* source, float vehicleWeight) {
  float nextWeight = bridge.bridgeWeight + vehicleWeight;
  if (nextWeight > bridge.maxWeight) {
    runtimeLog(String("OVERLOAD: blocked entry from ") + source +
               " current=" + String(bridge.bridgeWeight, 1) +
               " next=" + String(vehicleWeight, 1) +
               " max=" + String(bridge.maxWeight, 1));
    setBarrierOpen(false);
    return;
  }

  if (!bridgeFifoPush(vehicleWeight)) {
    runtimeLog("ENTRY blocked: FIFO full");
    return;
  }

  setBarrierOpen(true);
  bridge.bridgeWeight = nextWeight;
  runtimeLog(String("ENTER from ") + source +
             " weight=" + String(vehicleWeight, 1) +
             " bridge=" + String(bridge.bridgeWeight, 1));
  mqttPublishStatus("enter");
}

static void bridgeTryEntry(const char* source) {
  if (!bridge.localGreen || bridge.phase != BRIDGE_ACTIVE) {
    Serial.println(String("[ENTRY BLOCK] ") + source +
                   ": den=" + (bridge.localGreen ? "XANH" : "DO") +
                   " phase=" + (bridge.phase == BRIDGE_ACTIVE ? "ACTIVE" : "WAIT_DRAIN"));
    return;
  }
  if (!loadcellReady) {
    Serial.println(String("[ENTRY BLOCK] ") + source + ": loadcell chua san sang");
    return;
  }

  // Doc can voi timeout 300ms; neu HX711 dang chuyen doi (is_ready=false ngay sau read)
  // readLoadcellUnits se cho san sang. Neu van NaN -> dung lastLoadcellUnits da smooth.
  float vehicleWeight = readLoadcellUnits(5);
  if (isnan(vehicleWeight)) {
    if (!isnan(lastLoadcellUnits) && lastLoadcellUnits > 0.0f) {
      vehicleWeight = lastLoadcellUnits;
      Serial.println(String("[LC] bridgeTryEntry: dung gia tri smooth=") + String(vehicleWeight, 1));
    } else {
      Serial.println(String("[ENTRY BLOCK] ") + source + ": doc can that bai (NaN)");
      return;
    }
  }
  if (vehicleWeight < paymentCfg.minDetectWeight) {
    Serial.println(String("[ENTRY BLOCK] ") + source +
                   ": trong luong " + String(vehicleWeight, 1) + "g < nguong " +
                   String(paymentCfg.minDetectWeight, 1) + "g");
    return;
  }

  // Kiem tra qua tai TRUOC khi thanh toan - tranh xe da tra tien ma ko vao duoc
  if ((bridge.bridgeWeight + vehicleWeight) > bridge.maxWeight) {
    Serial.println(String("ENTRY OVERLOAD: cau=") + String((int)bridge.bridgeWeight) +
                   "g + xe=" + String((int)vehicleWeight) + "g > max=" + String((int)bridge.maxWeight) + "g");
    sensorOverloadActive = true;
    drawBridgePanel(true);
    return;
  }
  sensorOverloadActive = false;

  if (paymentCfg.enabled) {
    startPendingPayment(vehicleWeight, source);
    return;
  }

  bridgeCommitEntry(source, vehicleWeight);
}

static void bridgeTryExit(const char* source) {
  float vehicleWeight = 0.0f;
  if (!bridgeFifoPop(vehicleWeight)) {
    runtimeLog(String("EXIT ignored (") + source + "): no vehicle on bridge");
    return;
  }

  bridge.bridgeWeight -= vehicleWeight;
  if (bridge.bridgeWeight < 0.0f) bridge.bridgeWeight = 0.0f;
  setBarrierOpen(false);
  runtimeLog(String("EXIT from ") + source +
             " weight=" + String(vehicleWeight, 1) +
             " bridge=" + String(bridge.bridgeWeight, 1));

  mqttPublishStatus("exit");

  bridgeSwitchDirectionIfNeeded();
}

static String buildVietQrPayload(uint32_t amount, const String& noteOverride) {
  String gui = tlv("00", "A000000727");
  String beneficiaryInfo = tlv("00", cfg.bankBin) + tlv("01", cfg.accountNo);
  String merchantAccountInfo = gui + tlv("01", beneficiaryInfo) + tlv("02", "QRIBFTTA");

  String payload;
  payload.reserve(220);
  String receiverName = cfg.accountName;
  if (receiverName.length() == 0) {
    receiverName = "TPBANK";
  }

  payload += tlv("00", "01");                // Payload format indicator
  payload += tlv("01", "12");                // Dynamic QR
  payload += tlv("38", merchantAccountInfo);  // VietQR merchant account info
  payload += tlv("53", "704");               // Currency: VND
  payload += tlv("54", toAmountNoDecimal(amount));
  payload += tlv("58", "VN");
  payload += tlv("59", receiverName);
  payload += tlv("60", cfg.city);

  String finalNote = noteOverride;
  if (finalNote.length() == 0) {
    finalNote = cfg.note;
  }
  payload += tlv("62", tlv("08", finalNote));

  String toCrc = payload + "6304";
  char crcHex[5];
  snprintf(crcHex, sizeof(crcHex), "%04X", crc16CCITT(toCrc));
  return toCrc + String(crcHex);
}

static void drawHeader(uint32_t amount, const String& noteValue) {
  tft.fillScreen(TFT_WHITE);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString("VietQR Payment", 8, 6, 2);
  tft.drawFastHLine(0, 24, tft.width(), TFT_BLACK);

  tft.setTextColor(TFT_DARKGREEN, TFT_WHITE);
  tft.drawString("Amount: " + String(amount) + " VND", 8, 30, 2);

  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString("Bank:" + cfg.bankBin + " STK:" + cfg.accountNo, 8, 46, 1);

  String noteLine = "Note:" + noteValue;
  if (noteLine.length() > 34) {
    noteLine = noteLine.substring(0, 34);
  }
  tft.drawString(noteLine, 8, 56, 1);
}

static void drawQr(const String& payload, uint32_t amount, const String& noteValue) {
  drawHeader(amount, noteValue);

  const uint8_t qrVersion = 8;
  uint8_t* qrData = new uint8_t[qrcode_getBufferSize(qrVersion)];
  if (qrData == nullptr) {
    tft.setTextColor(TFT_RED, TFT_WHITE);
    tft.drawString("QR buffer alloc failed", 8, 58, 2);
    return;
  }

  QRCode qr;
  qrcode_initText(&qr, qrData, qrVersion, ECC_LOW, payload.c_str());

  const int qrSize = qr.size;
  const int margin = 10;
  int scale = (tft.width() - margin * 2) / qrSize;
  if (scale < 1) scale = 1;

  const int qrPixelSize = qrSize * scale;
  const int x0 = (tft.width() - qrPixelSize) / 2;
  const int y0 = 72;

  tft.fillRect(x0 - 2, y0 - 2, qrPixelSize + 4, qrPixelSize + 4, TFT_WHITE);
  for (int y = 0; y < qrSize; y++) {
    for (int x = 0; x < qrSize; x++) {
      uint16_t color = qrcode_getModule(&qr, x, y) ? TFT_BLACK : TFT_WHITE;
      tft.fillRect(x0 + x * scale, y0 + y * scale, scale, scale, color);
    }
  }

  tft.setTextColor(TFT_DARKGREEN, TFT_WHITE);
  String infoStr = "Can: " + String((int)pendingPayment.vehicleWeight) +
                   "g  |  Gia: " + fmtPrice(pendingPayment.amount);
  tft.drawString(infoStr, 8, 285, 2);

  delete[] qrData;
}

static bool parseAmount(const String& input, uint32_t& amount) {
  String digits;
  digits.reserve(input.length());

  for (size_t i = 0; i < input.length(); i++) {
    char c = input[i];
    if (c >= '0' && c <= '9') {
      digits += c;
    }
  }

  if (digits.length() == 0) return false;

  unsigned long parsed = digits.toInt();
  if (parsed == 0) return false;

  amount = (uint32_t)parsed;
  return true;
}

static void printInstructions() {
  Serial.println();
  Serial.println("=== GATE IOT VIETQR ===");
  Serial.println("Nhap so tien VND hoac dung command UART.");
  Serial.println("Co the nhap 150,000 hoac 150.000, he thong tu loc so.");
  printHelp();
  printConfig();
  Serial.println();
}

static void showQrForAmount(uint32_t amount, const String& noteOverride) {
  String finalNote = noteOverride;
  if (finalNote.length() == 0) {
    finalNote = cfg.note;
  }

  String payload = buildVietQrPayload(amount, finalNote);

  Serial.print("Amount: ");
  Serial.println(amount);
  Serial.print("VietQR payload: ");
  Serial.println(payload);

  drawQr(payload, amount, finalNote);
  Serial.println("QR da hien thi len TFT. Nhap so tien moi de cap nhat.");
}

static bool handleSetCommand(const String& line) {
  String upper = line;
  upper.toUpperCase();

  if (upper.startsWith("SET BANK ")) {
    String v = line.substring(9);
    v.trim();
    if (v.length() != 6 || !isDigitsOnly(v)) {
      Serial.println("BANK BIN khong hop le. Can dung 6 chu so. Vi du 970423.");
      return true;
    }
    cfg.bankBin = v;
    Serial.println(saveConfigField("bank", cfg.bankBin) ? "Da luu BANK BIN." : "Loi luu BANK BIN.");
    printConfig();
    return true;
  }

  if (upper.startsWith("SET STK ")) {
    String v = line.substring(8);
    v.trim();
    if (v.length() == 0) {
      Serial.println("STK khong duoc de trong.");
      return true;
    }
    cfg.accountNo = v;
    Serial.println(saveConfigField("stk", cfg.accountNo) ? "Da luu STK." : "Loi luu STK.");
    printConfig();
    return true;
  }

  if (upper.startsWith("SET NAME ")) {
    String v = line.substring(9);
    v.trim();
    if (v.length() == 0) v = "TPBANK";
    cfg.accountName = v;
    Serial.println(saveConfigField("name", cfg.accountName) ? "Da luu NAME." : "Loi luu NAME.");
    printConfig();
    return true;
  }

  if (upper.startsWith("SET CITY ")) {
    String v = line.substring(9);
    v.trim();
    if (v.length() == 0) v = DEFAULT_CITY;
    v.toUpperCase();
    cfg.city = v;
    Serial.println(saveConfigField("city", cfg.city) ? "Da luu CITY." : "Loi luu CITY.");
    printConfig();
    return true;
  }

  if (upper.startsWith("SET NOTE ")) {
    String v = line.substring(9);
    v.trim();
    if (v.length() == 0) v = DEFAULT_NOTE;
    cfg.note = v;
    Serial.println(saveConfigField("note", cfg.note) ? "Da luu NOTE." : "Loi luu NOTE.");
    printConfig();
    return true;
  }

  if (upper.startsWith("SET STATION ")) {
    String v = upper.substring(12);
    v.trim();
    if (v != "A" && v != "B") {
      Serial.println("STATION khong hop le. Dung A hoac B.");
      return true;
    }
    cfg.stationId = v;
    Serial.println(saveConfigField("station", cfg.stationId) ? "Da luu STATION." : "Loi luu STATION.");
    printConfig();
    return true;
  }

  if (upper.startsWith("SET SHEET_URL ")) {
    // Giu nguyen case vi URL co ky tu hoa
    String v = line.substring(14);
    v.trim();
    if (v.length() < 10) {
      Serial.println("URL khong hop le.");
      return true;
    }
    cfg.sheetUrl = v;
    Serial.println(saveConfigField("sheet_url", cfg.sheetUrl)
                   ? "Da luu SHEET_URL." : "Loi luu SHEET_URL.");
    return true;
  }

  if (upper.startsWith("SET WIFI_SSID ")) {
    Serial.println("WIFI_SSID da fix cung trong firmware.");
    return true;
  }

  if (upper.startsWith("SET WIFI_PASS ")) {
    Serial.println("WIFI_PASS da fix cung trong firmware.");
    return true;
  }

  if (upper.startsWith("SET MQTT_HOST ")) {
    Serial.println("MQTT_HOST da fix cung trong firmware.");
    return true;
  }

  if (upper.startsWith("SET MQTT_PORT ")) {
    Serial.println("MQTT_PORT da fix cung trong firmware.");
    return true;
  }

  if (upper.startsWith("SET MQTT_USER ")) {
    Serial.println("MQTT_USER da fix cung trong firmware.");
    return true;
  }

  if (upper.startsWith("SET MQTT_PASS ")) {
    Serial.println("MQTT_PASS da fix cung trong firmware.");
    return true;
  }

  if (upper.startsWith("SET MQTT_SUB ")) {
    Serial.println("MQTT_SUB da fix cung trong firmware.");
    return true;
  }

  if (upper.startsWith("SET MQTT_PUB ")) {
    Serial.println("MQTT_PUB da fix cung trong firmware.");
    return true;
  }

  return false;
}

static bool handleCommandLine(const String& line) {
  if (line.length() == 0) return true;

  String upper = line;
  upper.toUpperCase();

  if (upper == "SHOW" || upper == "GET") {
    printConfig();
    return true;
  }

  if (upper == "HELP" || upper == "?") {
    printHelp();
    return true;
  }

  if (upper == "LEDTEST") {
    runRgbLedTest();
    return true;
  }

  if (upper == "LC SHOW") {
    loadcellShow();
    return true;
  }

  if (upper == "LC REINIT") {
    Serial.println("LOADCELL: reinit...");
    initLoadcell();
    return true;
  }

  if (upper == "LC TARE") {
    loadcellTare();
    return true;
  }

  if (upper == "LC RAW") {
    loadcellReadRaw(10);
    return true;
  }

  if (upper == "LC ZERO") {
    loadcellTare();
    return true;
  }

  if (upper.startsWith("LC OFFSET ")) {
    String o = line.substring(10);
    o.trim();
    int32_t offset = (int32_t) o.toInt();
    loadcellSetOffset(offset);
    return true;
  }

  if (upper.startsWith("LC READ")) {
    uint8_t samples = 5;
    if (line.length() > 7) {
      String s = line.substring(7);
      s.trim();
      int n = s.toInt();
      if (n >= 1 && n <= 30) samples = (uint8_t) n;
    }
    loadcellReadUnits(samples);
    return true;
  }

  if (upper.startsWith("LC SCALE ")) {
    String f = line.substring(9);
    f.trim();
    float factor = f.toFloat();
    loadcellSetScale(factor);
    return true;
  }

  if (upper.startsWith("LC CAL ")) {
    String w = line.substring(7);
    w.trim();
    float knownWeight = w.toFloat();
    loadcellCalibrate(knownWeight);
    return true;
  }

  if (upper == "LC CALIB") {
    runLoadcellCalibrationWizard();
    return true;
  }

  if (upper == "NET SHOW") {
    printNetworkConfig();
    return true;
  }

  if (upper == "PAY SHOW") {
    printPaymentConfig();
    return true;
  }

  if (upper.startsWith("PAY MODE ")) {
    Serial.println("PAY MODE da fix cung trong firmware.");
    printPaymentConfig();
    return true;
  }

  if (upper.startsWith("PAY DETECT ")) {
    Serial.println("PAY DETECT da fix cung trong firmware.");
    printPaymentConfig();
    return true;
  }

  if (upper.startsWith("PAY LIMIT1 ")) {
    Serial.println("PAY LIMIT1 da fix cung trong firmware.");
    printPaymentConfig();
    return true;
  }

  if (upper.startsWith("PAY LIMIT2 ")) {
    Serial.println("PAY LIMIT2 da fix cung trong firmware.");
    printPaymentConfig();
    return true;
  }

  if (upper.startsWith("PAY LIMIT3 ")) {
    Serial.println("PAY LIMIT3 da fix cung trong firmware.");
    printPaymentConfig();
    return true;
  }

  if (upper.startsWith("PAY PRICE1 ")) {
    Serial.println("PAY PRICE1 da fix cung trong firmware.");
    printPaymentConfig();
    return true;
  }

  if (upper.startsWith("PAY PRICE2 ")) {
    Serial.println("PAY PRICE2 da fix cung trong firmware.");
    printPaymentConfig();
    return true;
  }

  if (upper.startsWith("PAY PRICE3 ")) {
    Serial.println("PAY PRICE3 da fix cung trong firmware.");
    printPaymentConfig();
    return true;
  }

  if (upper == "BR SHOW") {
    Serial.println("--- BRIDGE STATUS ---");
    Serial.println(String("PHASE     : ") + (bridge.phase == BRIDGE_ACTIVE ? "ACTIVE" : "WAIT_DRAIN"));
    Serial.println(String("LOCAL     : ") + (bridge.localGreen ? "GREEN" : "RED"));
    Serial.println(String("WINDOW    : ") + String(bridge.windowSec, 1) + " s");
    Serial.println(String("REMAIN    : ") + String(bridgeTimeRemainSec(), 1) + " s");
    Serial.println(String("MAX WEIGHT: ") + String(bridge.maxWeight, 1));
    Serial.println(String("ON BRIDGE : ") + String(bridge.fifoCount));
    Serial.println(String("WEIGHT    : ") + String(bridge.bridgeWeight, 1));
    Serial.println(String("BARIE     : ") + (bridge.barrierOpen ? "OPEN" : "CLOSE"));
    Serial.println("---------------------");
    drawBridgePanel(true);
    return true;
  }

  if (upper.startsWith("BR MAX ")) {
    String v = line.substring(7);
    v.trim();
    float g = v.toFloat();
    if (g <= 0.0f) {
      Serial.println("BR MAX invalid");
      return true;
    }
    bridge.maxWeight = g;
    Serial.println(String("BRIDGE: max weight = ") + String(bridge.maxWeight, 1));
    drawBridgePanel();
    return true;
  }

  if (upper.startsWith("BR WIN ")) {
    String v = line.substring(7);
    v.trim();
    float s = v.toFloat();
    if (s <= 0.0f) {
      Serial.println("BR WIN invalid");
      return true;
    }
    bridge.windowSec = s;
    bridge.phaseStartMs = millis();
    Serial.println(String("BRIDGE: window = ") + String(bridge.windowSec, 1) + " s");
    drawBridgePanel();
    return true;
  }

  if (upper == "BR RESET") {
    bridgeResetRuntime();
    drawBridgePanel(true);
    return true;
  }

  if (upper == "TRIG IN") {
    bridgeTryEntry("UART");
    if (!pendingPayment.active) {
      drawBridgePanel();
    }
    return true;
  }

  if (upper == "TRIG OUT") {
    bridgeTryExit("UART");
    drawBridgePanel();
    return true;
  }

  if (upper.startsWith("LED ")) {
    String color = upper.substring(4);
    color.trim();
    if (color == "RED") {
      setRgbColor(255, 0, 0);
      Serial.println("LED = RED");
    } else if (color == "GREEN") {
      setRgbColor(0, 255, 0);
      Serial.println("LED = GREEN");
    } else if (color == "YELLOW") {
      setRgbColor(255, 180, 0);
      Serial.println("LED = YELLOW");
    } else if (color == "OFF") {
      setRgbColor(0, 0, 0);
      Serial.println("LED = OFF");
    } else {
      Serial.println("Mau khong hop le. Dung: LED RED|GREEN|YELLOW|OFF");
    }
    return true;
  }

  if (handleSetCommand(line)) {
    return true;
  }

  if (upper.startsWith("QR ")) {
    String amountPart = line.substring(3);
    amountPart.trim();
    uint32_t amount = 0;
    if (!parseAmount(amountPart, amount)) {
      Serial.println("So tien khong hop le. Vi du: QR 150000");
      return true;
    }
    showQrForAmount(amount);
    return true;
  }

  uint32_t amount = 0;
  if (parseAmount(line, amount)) {
    showQrForAmount(amount);
    return true;
  }

  Serial.println("Lenh khong hop le. Go HELP de xem huong dan.");
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(200);

  loadConfig();
  prefs.begin("vietqr", true);
  loadcellScaleFactor = prefs.getFloat("lc_scale", LOADCELL_CAL_FACTOR_DEFAULT);
  loadcellHasOffset = prefs.isKey("lc_offset");
  loadcellOffset = (int32_t) prefs.getLong("lc_offset", 0);
  prefs.end();

  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);

  rgbLed.begin();
  setRgbColor(0, 0, 0);

  gateServo.setPeriodHertz(50);
  gateServo.attach(SERVO_PIN, 500, 2400);
  servoClose();

  initLoadcell();

  initInputs();

  tft.init();
  tft.setRotation(0);

  // MQTT buffer phai dat truoc khi connect - SePay payload ~600 bytes, default 256 bi drop
  mqttClient.setBufferSize(1024);

  startupShowWiFiConnection();

  bridgeUart.begin(BRIDGE_UART_BAUD, SERIAL_8N1, BRIDGE_UART_RX_PIN, BRIDGE_UART_TX_PIN);
  bridgeUartStartupPingCheck();
  startupChooseInitialDirection();

  bridgeResetRuntime();
  drawBridgePanel(true);

  printInstructions();
  runRgbLedTest();
  bridgeApplyLight();
}

void loop() {
  inputBarie.check();
  inputCau.check();
  inputExit.check();
  inputThuCong.check();
  updateLoadcell();
  bridgeUartTick();
  mqttTick();

  if (pendingPayment.active && (millis() - pendingPayment.createdMs > 120000)) {
    Serial.println("PAYMENT timeout: auto cancel after 120s");
    pendingPayment.active = false;
    drawBridgePanel(true);
  }

  // IO16 delayed trigger: sau 700ms tu luc sensor phat hien xe
  if (pendingBarieEntryMs > 0 && !pendingPayment.active) {
    if (millis() - pendingBarieEntryMs >= 700) {
      pendingBarieEntryMs = 0;
      Serial.println("IO16: doc can sau 700ms...");
      bridgeTryEntry("IO16");
      if (!pendingPayment.active) drawBridgePanel();
    }
  } else if (pendingBarieEntryMs > 0 && pendingPayment.active) {
    pendingBarieEntryMs = 0; // payment da active (tu auto-detect), huy timer
  }

  bridgeTick();

  if (Serial.available()) {
    processSerialIfAvailable();
  }
}