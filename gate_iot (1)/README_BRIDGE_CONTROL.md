# Bridge Control Design (2 Tram)

## Muc tieu bai toan
Xay dung logic dieu pho ixe qua cau voi 2 tram A-B.
Tai 1 thoi diem, chi 1 chieu duoc phep cho xe len cau.

Dieu kien chinh:
- Cau co tai trong toi da: MAX_WEIGHT.
- Moi xe co trong luong uoc tinh tu loadcell.
- Xe len cau theo FIFO (vao truoc, ra truoc).
- Khong gioi han so xe co dinh; gioi han theo tai trong tuc thoi va cua so thoi gian N giay.
- Sensor tram doi dien xac nhan xe da qua cau va gui ve qua UART.
- Chua tinh den thanh toan o giai doan nay.

## Thanh phan he thong
Moi tram co:
- Loadcell + HX711 de uoc tinh trong luong xe vao.
- Sensor vao/ra local (tuy vi tri dat).
- Den giao thong: do/xanh.
- Servo barie.
- MCU ESP32-S3.
- UART link sang tram doi dien.

He thong gom 2 node:
- Node A (tram A)
- Node B (tram B)

## Nguyen tac dieu phoi
1. Mutual exclusion theo huong
- Chi mot huong ACTIVE tai moi thoi diem.
- Tram ACTIVE: den xanh, co quyen cho xe vao.
- Tram con lai: den do, cam vao.

2. Gioi han tai trong cau
- Theo doi bien bridgeWeight = tong trong luong xe dang tren cau.
- Chi cho xe vao neu:
  - bridgeWeight + vehicleWeight <= MAX_WEIGHT

3. FIFO tren cau
- Khi xe duoc cho vao cau, tao ban ghi vao queue bridgeQueue.
- Ban ghi gom:
  - ticketId
  - origin (A/B)
  - weight
  - tEnter
- Khi sensor doi dien bao xe da qua, pop phan tu dau queue (FIFO).

4. Dispatch theo cua so N giay (khong gioi han X xe)
- Moi chu ky ACTIVE co cua so dispatch N giay.
- Trong N giay:
  - Neu con tai trong, cho xe vao ngay.
  - Neu cau dang day tai trong, cho doi.
  - Moi khi co 1 xe xuong (nhan EXIT), neu van con thoi gian N thi cho xe tiep theo vao ngay.
- Het N giay:
  - Tram ACTIVE doi den do (ngung cho xe moi).
  - Tram doi dien doi den vang (cho trang thai chuyen tiep).
  - Doi tat ca xe tren cau xuong het.
  - Sau do tram doi dien chuyen xanh de mo chu ky tiep theo.

5. Chuyen huong
- Dieu kien chuyen huong chuan:
  - Da het cua so N giay cua huong hien tai.
  - bridgeQueue rong (khong con xe tren cau).
- Mau den khi chuyen:
  - Tram dang ACTIVE: xanh -> do.
  - Tram doi dien: do -> vang (cho) -> xanh.

## Giao tiep UART giua 2 tram
Can protocol ngan gon, co ACK:

Frame de xuat:
- HELLO:<stationId>:<seq>
- ENTER:<ticketId>:<weight>:<origin>:<seq>
- EXIT:<ticketId>:<origin>:<seq>
- ACK:<seq>
- HEARTBEAT:<stationId>:<queueSize>:<bridgeWeight>:<seq>

Quy tac:
- Moi ban tin co seq tang dan.
- Neu khong nhan ACK trong T_ack, retry toi da K lan.
- Mat link > T_link_timeout => fail-safe (ca 2 tram den do).

## State machine de xay dung
Trang thai de xuat:
- IDLE_SAFE
  - Khoi dong, dong bo thong tin, den do ca 2 ben.
- ACTIVE_A
  - Tram A xanh, tram B do.
- ACTIVE_B
  - Tram B xanh, tram A do.
- WAIT_DRAIN_TO_B
  - A da het N giay, A do, B vang, doi cau trong de chuyen B xanh.
- WAIT_DRAIN_TO_A
  - B da het N giay, B do, A vang, doi cau trong de chuyen A xanh.
- SWITCH_GUARD
  - Giai doan doi chuyen huong, chan vao moi, doi queue ve 0.
- FAULT
  - Loi sensor/UART, dua he thong ve den do an toan.

Event chinh:
- EVT_LOCAL_VEHICLE_READY
- EVT_REMOTE_EXIT_CONFIRMED
- EVT_BATCH_TIMEOUT
- EVT_WEIGHT_LIMIT_HIT
- EVT_BRIDGE_EMPTY
- EVT_UART_TIMEOUT
- EVT_FAULT_CLEAR

## Vi du tinh huong ban mo ta
Gia su:
- MAX_WEIGHT = 1000g
- Tren cau dang 3 xe, tong 900g

Xu ly:
1. Tram A dang ACTIVE, tram B RED.
2. Sensor B phat hien xe dau da qua, B gui EXIT ticket tuong ung ve A.
3. A pop FIFO, bridgeWeight giam.
4. Neu xe tiep theo o A thoa bridgeWeight + weight <= 1000g thi cho vao.
5. Lam lap lai den khi het cua so N giay hoac khong con xe cho.

Bien the theo rule moi:
1. Trong N giay cua tram A, khong can dat X xe toi da.
2. Neu cau day tai trong thi tam cho.
3. Khi 1 xe xuong (EXIT), neu van trong N giay thi cho xe tiep theo vao ngay.
4. Het N giay thi ngung cho xe moi, chuyen B sang vang va doi cau trong.
5. Cau trong xong thi B xanh va lap chu ky tuong tu.

## Fail-safe va anti-deadlock
- Neu khong co EXIT confirm trong T_exit_max:
  - Tam ngung cho xe moi.
  - Bao canh bao, cho phep che do thu cong.
- Neu UART mat ket noi:
  - Ep do ca 2 tram.
- Neu sensor mau thuan:
  - Danh dau FAULT, yeu cau reset logic.

## Ke hoach implement tung buoc
1. Buoc 1: Data model + queue FIFO bridgeQueue.
2. Buoc 2: State machine ACTIVE_A/ACTIVE_B/SWITCH.
3. Buoc 3: UART protocol + ACK + retry + heartbeat.
4. Buoc 4: Ghep loadcell vao dieu kien cho xe vao.
5. Buoc 5: Them fail-safe + log chan doan.
6. Buoc 6: Test scenario 2 tram bang simulator UART.

## Input can xac dinh them
- Chuan ticketId:
  - Tao tai tram vao hay dong bo 2 tram?
- Dieu kien xe da qua:
  - 1 sensor hay 2 sensor doi chieu?
- Neu xe dung giua cau qua lau thi xu ly ra sao?

## Rule chot theo yeu cau hien tai
- Khong dung gioi han so xe X.
- Dung gioi han tai trong MAX_WEIGHT + cua so thoi gian N.
- Con N giay va con tai trong thi cho xe vao.
- Xe xuong la bo sung xe moi ngay neu van con N.
- Het N giay thi stop admission, doi cau trong, chuyen huong.

// giai thich code main
#include <Arduino.h>              // Thư viện lõi của hệ sinh thái Arduino
#include <TFT_eSPI.h>             // Thư viện điều khiển màn hình màu TFT LCD
#include <qrcode.h>               // Thư viện tạo mã QR code
#include <Preferences.h>          // Thư viện lưu trữ dữ liệu vào bộ nhớ Flash (giữ dữ liệu khi mất điện)
#include <Adafruit_NeoPixel.h>    // Thư viện điều khiển dải LED RGB (đèn tín hiệu giao thông)
#include <AceButton.h>            // Thư viện xử lý nút bấm/cảm biến (chống nhiễu - debounce)
#include <ESP32Servo.h>           // Thư viện điều khiển động cơ Servo cho ESP32
#include <HX711.h>                // Thư viện đọc tín hiệu từ module cân Loadcell
#include <WiFi.h>                 // Thư viện kết nối WiFi
#include <WiFiClientSecure.h>     // Thư viện tạo kết nối WiFi bảo mật (HTTPS)
#include <HTTPClient.h>           // Thư viện gửi HTTP Request (dùng để gọi API Google Sheets)
#include <PubSubClient.h>         // Thư viện giao thức MQTT (nhận thông báo thanh toán)
#include <ArduinoJson.h>          // Thư viện xử lý chuỗi JSON
#include <time.h>                 // Thư viện thời gian để lấy giờ thực tế (NTP)

using namespace ace_button;       // Sử dụng không gian tên của thư viện nút bấm

// --- KHỞI TẠO CÁC ĐỐI TƯỢNG PHẦN CỨNG ---
TFT_eSPI tft = TFT_eSPI();        // Đối tượng màn hình
Preferences prefs;                // Đối tượng lưu trữ cài đặt
Servo gateServo;                  // Đối tượng điều khiển thanh chắn (Barrier)
HX711 loadcell;                   // Đối tượng cảm biến cân nặng
WiFiClient wifiClient;            // Kết nối WiFi cơ bản cho MQTT
PubSubClient mqttClient(wifiClient); // Đối tượng MQTT
HardwareSerial bridgeUart(1);     // Cổng Serial 1 dùng để 2 trạm A và B giao tiếp với nhau

// --- KHAI BÁO CHÂN (PIN) PHẦN CỨNG ---
static const uint8_t RGB_LED_PIN = 42;      // Chân điều khiển LED RGB
static const uint8_t RGB_LED_COUNT = 7;     // Số lượng bóng LED RGB
Adafruit_NeoPixel rgbLed(RGB_LED_COUNT, RGB_LED_PIN, NEO_GRB + NEO_KHZ800); // Khởi tạo dải LED

static const uint8_t SERVO_PIN = 2;         // Chân cắm Servo (Barrier)
static const uint8_t SERVO_OPEN_ANGLE = 90; // Góc mở Barrier (90 độ)
static const uint8_t SERVO_CLOSE_ANGLE = 0; // Góc đóng Barrier (0 độ)

static const uint8_t LOADCELL_DOUT_PIN = 4; // Chân dữ liệu cân Loadcell
static const uint8_t LOADCELL_SCK_PIN = 5;  // Chân xung nhịp cân Loadcell
static const float LOADCELL_CAL_FACTOR_DEFAULT = 1.0f; // Hệ số chia mặc định của cân

static const uint8_t BRIDGE_UART_RX_PIN = 8;  // Chân nhận tín hiệu UART nối với trạm kia
static const uint8_t BRIDGE_UART_TX_PIN = 18; // Chân phát tín hiệu UART nối với trạm kia
static const uint32_t BRIDGE_UART_BAUD = 115200; // Tốc độ truyền UART

// --- CÁC BIẾN TRẠNG THÁI TOÀN CỤC ---
static uint32_t lastLoadcellMs = 0;           // Thời gian lần cuối đọc cân
static float lastLoadcellUnits = 0.0f;        // Cân nặng lần cuối đọc được
static bool loadcellReady = false;            // Trạng thái cân đã sẵn sàng chưa
static float loadcellScaleFactor = LOADCELL_CAL_FACTOR_DEFAULT; // Hệ số hiệu chuẩn cân
static int32_t loadcellOffset = 0;            // Điểm 0 của cân (Tare)
static bool loadcellHasOffset = false;        // Đã lưu điểm 0 chưa

static uint32_t pendingBarieEntryMs = 0;      // Hẹn giờ chờ xe ổn định trên cân
static bool sensorBarieActive = false;        // Có xe đang nằm trên cân hay không
static bool sensorOverloadActive = false;     // Trạng thái cảnh báo quá tải cầu

static bool bridgePeerAlive = false;          // Trạm đối diện (peer) có đang hoạt động không
static uint32_t bridgeLastPeerRxMs = 0;       // Thời điểm cuối cùng nhận tin từ trạm kia
static uint32_t bridgeLastPingMs = 0;         // Thời điểm cuối cùng gửi Ping kiểm tra
static String bridgeRxLine;                   // Bộ đệm chứa chuỗi nhận từ UART

static bool startupRoleLocked = false;        // Đã chốt quyền Xanh/Đỏ lúc khởi động chưa
static bool startupLocalFirst = false;        // Trạm này có được đi trước (Xanh) lúc bật máy không

static bool mqttEnabled = true;               // Bật/tắt tính năng MQTT
static bool mqttConnected = false;            // Trạng thái kết nối MQTT
static uint32_t lastWifiRetryMs = 0;          // Thời gian lần cuối thử kết nối lại WiFi
static uint32_t lastMqttRetryMs = 0;          // Thời gian lần cuối thử kết nối lại MQTT

static const bool RUNTIME_VERBOSE_LOG = false; // Bật/tắt in log chi tiết ra Serial

// Hàm in log nếu RUNTIME_VERBOSE_LOG = true
static void runtimeLog(const char* msg) { if (RUNTIME_VERBOSE_LOG) Serial.println(msg); }
static void runtimeLog(const String& msg) { if (RUNTIME_VERBOSE_LOG) Serial.println(msg); }

// --- CẤU HÌNH NGÂN HÀNG MẶC ĐỊNH ---
static const char* DEFAULT_BANK_BIN = "970418";    // Mã BIN ngân hàng (BIDV)
static const char* DEFAULT_ACCOUNT_NO = "96247TUG2211"; // Số tài khoản
static const char* DEFAULT_ACCOUNT_NAME = "BIDV";  // Tên chủ thẻ
static const char* DEFAULT_CITY = "HANOI";         // Thành phố
static const char* DEFAULT_NOTE = "GATEIOT";       // Nội dung chuyển khoản mặc định

// Cấu trúc lưu toàn bộ cấu hình hệ thống
struct RuntimeConfig {
  String bankBin, accountNo, accountName, city, note, stationId; // Thông tin ngân hàng & Trạm
  String wifiSsid, wifiPass, mqttHost;                           // Thông tin mạng
  uint16_t mqttPort;
  String mqttUser, mqttPass, mqttSubTopic, mqttPubTopic, sheetUrl; // Thông tin Cloud
};
RuntimeConfig cfg;

// Cấu trúc lưu bảng giá thu phí
struct PaymentConfig {
  bool enabled = true;             // Bật thu phí không
  float minDetectWeight = 5.0f;    // Ngưỡng phát hiện có xe (5g)
  float limit1 = 330.0f;           // Mức cân nặng 1
  float limit2 = 660.0f;           // Mức cân nặng 2
  float limit3 = 1000.0f;          // Mức cân nặng 3
  uint32_t price1 = 10000;         // Giá tiền mức 1
  uint32_t price2 = 20000;         // Giá tiền mức 2
  uint32_t price3 = 30000;         // Giá tiền mức 3
};

// Cấu trúc lưu phiên thanh toán đang chờ xử lý
struct PendingPayment {
  bool active = false;             // Có đang chờ quét mã không
  float vehicleWeight = 0.0f;      // Cân nặng xe đang chờ
  uint32_t amount = 0;             // Số tiền cần thanh toán
  String code;                     // Mã đơn hàng (để quét QR)
  uint32_t createdMs = 0;          // Thời gian tạo mã (để đếm ngược hết hạn)
};

PaymentConfig paymentCfg;
PendingPayment pendingPayment;

// Cấu trúc chờ vảo cầu (nếu cầu đang quá tải)
struct WaitingEntry {
  bool active = false;
  float vehicleWeight = 0.0f;
} waitingEntry;

// --- CÁC CHÂN CẢM BIẾN ---
static const uint8_t SENSOR_BARIE_PIN = 16;  // Cảm biến xe lên bàn cân
static const uint8_t SENSOR_CAU_PIN = 15;    // Cảm biến xe đi qua barrier
static const uint8_t SENSOR_EXIT_PIN = 17;   // Cảm biến xe ra khỏi cầu
static const uint8_t BUTTON_THU_CONG_PIN = 7;// Nút bấm cứng (thao tác thủ công)

// Trạng thái của Cầu
enum BridgePhase : uint8_t {
  BRIDGE_ACTIVE = 0,       // Trạng thái hoạt động bình thường (Xanh/Đỏ)
  BRIDGE_WAIT_DRAIN = 1,   // Đang màu Vàng (Chờ xe trên cầu thoát hết để đảo chiều)
};

// Cấu trúc quản lý trạng thái Giao thông trên cầu
struct BridgeRuntime {
  float maxWeight = 1000.0f;         // Tải trọng tối đa của cầu (1000g cho mô hình)
  float windowSec = 120.0f;          // Thời gian 1 chu kỳ đèn Xanh (120s)
  bool localGreen = true;            // Trạm này có đang đèn Xanh không
  BridgePhase phase = BRIDGE_ACTIVE; // Giai đoạn của cầu
  uint32_t phaseStartMs = 0;         // Mốc thời gian bắt đầu đèn

  bool barrierOpen = false;          // Barrier có đang mở không
  float bridgeWeight = 0.0f;         // Tổng cân nặng các xe HIỆN TẠI đang ở trên cầu
  static const uint8_t kMaxVehicles = 20; // Chứa tối đa 20 xe
  float fifo[kMaxVehicles];          // Mảng lưu danh sách cân nặng từng xe đang trên cầu
  uint8_t fifoHead = 0;              // Đầu mảng (xe ra)
  uint8_t fifoTail = 0;              // Cuối mảng (xe vào)
  uint8_t fifoCount = 0;             // Tổng số xe trên cầu

  uint32_t lastTftMs = 0;            // Thời gian cập nhật màn hình lần cuối
};
static BridgeRuntime bridge;

// Định danh các nút bấm/cảm biến
enum InputId : uint8_t {
  INPUT_BARIE = 1,
  INPUT_CAU = 2,
  INPUT_THU_CONG = 3,
  INPUT_EXIT = 4,
};

// Cấu hình chống nhiễu cho các nút bấm
ButtonConfig inputConfig;       
ButtonConfig pulseSensorConfig; 
ButtonConfig btnThuCongConfig;
AceButton inputBarie(&pulseSensorConfig, SENSOR_BARIE_PIN, HIGH, INPUT_BARIE);
AceButton inputCau(&inputConfig, SENSOR_CAU_PIN, HIGH, INPUT_CAU);
AceButton inputExit(&pulseSensorConfig, SENSOR_EXIT_PIN, HIGH, INPUT_EXIT);
AceButton inputThuCong(&btnThuCongConfig, BUTTON_THU_CONG_PIN, LOW, INPUT_THU_CONG);

// Khai báo trước các hàm sẽ định nghĩa bên dưới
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

// Hàm đọc lệnh từ cổng Serial (để điều khiển qua máy tính)
static void processSerialIfAvailable() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') { // Nhấn Enter
      String line = serialLineBuf;
      serialLineBuf = "";
      line.trim();
      if (line.length() > 0) handleCommandLine(line);
      return;
    }
    if (serialLineBuf.length() < 128) serialLineBuf += c;
  }
}

// Định dạng tiền tệ hiển thị lên màn hình
static String fmtPrice(uint32_t v) {
  if (v == 0) return "--";
  if (v % 1000 == 0) return String(v / 1000) + "k d";
  return String(v) + " d";
}

// Khai báo cấu hình cứng (Không đổi được bằng Serial)
static const char* FIXED_WIFI_SSID = "doantotnghiep"; 
static const char* FIXED_WIFI_PASS = "123456789";
// ... (Các cấu hình FIXED_MQTT giữ nguyên)
static const char* FIXED_SHEET_URL = "https://script.google.com/macros/s/..."; // API Google Sheets

// Hàm sinh Topic MQTT tự động
static String buildFixedMqttSubTopic() {
  return String("esp32/") + "esp32_sim_01" + "/payment";
}

// Hàm gói dữ liệu TLV (Tag-Length-Value) theo chuẩn VietQR
static String tlv(const char* tag, const String& value) {
  char lenBuf[3];
  snprintf(lenBuf, sizeof(lenBuf), "%02d", value.length()); // Tính độ dài chuỗi
  return String(tag) + String(lenBuf) + value; // Trả về định dạng: Tag + Length + Value
}

// Hàm tính mã kiểm tra lỗi CRC16 cho VietQR
static uint16_t crc16CCITT(const String& data) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < data.length(); i++) {
    crc ^= (uint16_t)((uint8_t)data[i]) << 8;
    for (uint8_t b = 0; b < 8; b++) {
      if (crc & 0x8000) crc = (crc << 1) ^ 0x1021;
      else crc <<= 1;
    }
  }
  return crc;
}

// Các hàm phụ trợ kiểm tra chuỗi số
static String toAmountNoDecimal(uint32_t amount) { return String(amount); }
static bool isDigitsOnly(const String& s) { /*...*/ return true; }

// Hàm Load cấu hình đã lưu trong Flash (bộ nhớ trong ESP32)
static void loadConfig() {
  prefs.begin("vietqr", true); // Mở vùng nhớ tên 'vietqr', true = chế độ chỉ đọc
  cfg.bankBin = prefs.getString("bank", DEFAULT_BANK_BIN); // Lấy mã ngân hàng, nếu không có lấy mặc định
  cfg.accountNo = prefs.getString("stk", DEFAULT_ACCOUNT_NO);
  // ... Lấy các thông tin khác ...
  prefs.end(); // Đóng vùng nhớ
}

// Các hàm lưu cấu hình vào Flash (prefs.put...)
static bool saveConfigField(const char* key, const String& value) { /*...*/ return true; }
// ... (ẩn bớt các hàm saveConfig tương tự)

// Các hàm in cấu hình ra màn hình Serial để debug
static void printConfig() { /*...*/ }
static void printNetworkConfig() { /*...*/ }
static void printPaymentConfig() { /*...*/ }
static void printHelp() { /* In menu trợ giúp */ }

// --- ĐIỀU KHIỂN SERVO ---
static void setServoAngle(uint8_t angle) { gateServo.write(angle); }
static void servoOpen() { setServoAngle(SERVO_OPEN_ANGLE); } // Mở Barie
static void servoClose() { setServoAngle(SERVO_CLOSE_ANGLE); } // Đóng Barie

// --- XỬ LÝ LOADCELL (CÂN NẶNG) ---
static void initLoadcell() {
  loadcell.begin(LOADCELL_DOUT_PIN, LOADCELL_SCK_PIN); // Khởi tạo chân giao tiếp
  // ... Chờ cân sẵn sàng ...
  loadcell.set_scale(loadcellScaleFactor); // Cài đặt hệ số chia (đã hiệu chuẩn)
  if (loadcellHasOffset) loadcell.set_offset(loadcellOffset); // Load điểm 0
  else { loadcell.tare(); loadcellOffset = loadcell.get_offset(); } // Trừ bì lấy điểm 0 mới
  loadcellReady = true;
}

static float readLoadcellUnits(uint8_t samples = 5) {
  // Lấy giá trị cân thực tế sau khi tính toán
  if (!loadcellReady) return NAN; // Lỗi thì trả về NaN (Not a Number)
  // ...
  return loadcell.get_units(samples); 
}

// Hàm update cân nặng liên tục
static void updateLoadcell() {
  if (!loadcellReady) return;
  uint32_t now = millis();
  if (now - lastLoadcellMs < 300) return; // Mỗi 300ms mới đọc 1 lần
  lastLoadcellMs = now;

  float units = readLoadcellUnits(3);
  if (isnan(units)) return;

  // Lọc nhiễu: Chỉ cập nhật khi thay đổi lớn hơn 5g
  if (fabs(units - lastLoadcellUnits) >= 5.0f) lastLoadcellUnits = units;

  // Logic tự động kích hoạt khi có xe lên cân
  bool aboveThreshold = (lastLoadcellUnits >= paymentCfg.minDetectWeight); // Nặng hơn 5g
  // ... Các logic chống nhiễu (settle) để chắc chắn xe đã đỗ yên ...
  if (aboveThreshold) {
    if (/*Đã ổn định*/ true) bridgeTryEntry("LOADCELL"); // Thử cho xe vào (Tính tiền)
  }
}

// Các hàm hiển thị và hiệu chuẩn cân Loadcell (Tare, Calibrate)
static void loadcellShow() { /*...*/ }
static bool loadcellTare() { /* Chỉnh cân về 0 */ return true; }
// ... (Bỏ qua hiển thị chi tiết các hàm Calibrate qua Serial vì quá dài)

// Hàm tính phí dựa vào cân nặng
static uint32_t paymentAmountForWeight(float weight) {
  if (weight <= 0.0f) return 0;
  if (weight <= paymentCfg.limit1) return paymentCfg.price1; // Mức 1
  if (weight <= paymentCfg.limit2) return paymentCfg.price2; // Mức 2
  if (weight <= paymentCfg.limit3) return paymentCfg.price3; // Mức 3
  return 0;
}

// Sinh mã đơn hàng ngẫu nhiên (Ví dụ: DH1A2B3C4D)
static String createPaymentCode() { /* Dùng esp_random() */ return "DH12345678"; }

// --- GIAO TIẾP UART GIỮA 2 TRẠM ---
static void bridgeUartSendLine(const String& line) { bridgeUart.println(line); } // Gửi tin nhắn

static void bridgeUartHandleLine(const String& line) {
  // Hàm này xử lý các lệnh mà Trạm kia gửi sang
  String upper = line; upper.trim(); upper.toUpperCase();
  if (upper.startsWith("PING")) { /* Trả lời PONG để báo tớ còn sống */ return; }
  if (upper.startsWith("START:")) { /* Chốt trạm nào xanh trước khi mới bật máy */ return; }
  if (upper.startsWith("EXIT:")) { /* Nhận báo cáo xe đã ra khỏi cầu ở trạm kia */ bridgeTryExit("UART_PEER"); return; }
  if (upper.startsWith("WAIT:")) { /* Trạm kia báo hết giờ xanh, kêu trạm này đổi sang Vàng chờ */ bridge.phase = BRIDGE_WAIT_DRAIN; return; }
  if (upper.startsWith("SWITCH:")) { /* Trạm kia đã nhường đường, trạm này chuyển thành Xanh */ bridge.localGreen = true; return; }
}

static void bridgeUartTick() {
  // Đọc dữ liệu từ Serial 1 và phân tích
  while (bridgeUart.available()) {
    char ch = (char) bridgeUart.read();
    if (ch == '\n' || ch == '\r') { /* Nhận đủ 1 dòng thì gọi bridgeUartHandleLine */ }
  }
}

// --- KẾT NỐI WIFI VÀ MQTT ---
static void startupShowWiFiConnection() {
  // Kết nối WiFi và vẽ giao diện chờ lên màn hình TFT
  WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
  // ... Đợi kết nối ...
  // Lấy giờ thật từ Internet (NTP) để ghi log
  configTime(7 * 3600, 0, "pool.ntp.org", "time.google.com"); 
}

// Bắn thông điệp báo trạng thái hệ thống lên MQTT
static void mqttPublishStatus(const char* eventName) { /* Đóng gói JSON và gửi Publish */ }

// --- LOG DỮ LIỆU LÊN GOOGLE SHEETS ---
struct SheetLogTask { /* Biến lưu data gửi lên sheet */ };

static void sheetLogTaskFn(void* param) {
  // Chạy ngầm trong FreeRTOS (không làm đơ hệ thống chính)
  // Tạo HTTP POST đẩy data (giờ, cân nặng, mã xe) lên link Web App của Google Apps Script
  SheetLogTask* d = (SheetLogTask*)param;
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http; http.begin(client, d->sheetUrl);
  // ... Gửi JSON ...
  http.POST(body);
  http.end(); vTaskDelete(NULL); // Hủy task khi xong
}

static void logToSheets(float weight, uint32_t amount, const String& code, const char* source) {
  // Hàm mồi để gọi SheetLogTaskFn
  xTaskCreate(sheetLogTaskFn, "sheetLog", 8192, d, 1, NULL); 
}

// --- XỬ LÝ KẾT QUẢ THANH TOÁN MQTT (TỪ SEPAY) ---
static void handleMqttPaymentPayload(const char* topic, const uint8_t* payload, unsigned int length) {
  // Khi ngân hàng báo có tiền, SePay bắn MQTT về, hàm này sẽ phân tích JSON
  JsonDocument doc; deserializeJson(doc, payload, length);
  
  // So khớp mã đơn hàng (code) và số tiền (transferAmount)
  // ...
  
  if (transferAmount < pendingPayment.amount) return; // Thiếu tiền -> Bỏ qua

  // Nếu cầu quá tải
  if ((bridge.bridgeWeight + pendingPayment.vehicleWeight) > bridge.maxWeight) {
    waitingEntry.active = true; // Chuyển trạng thái xe vào chờ mỏi mòn cho đến khi cầu trống
    return;
  }

  // Nếu đủ điều kiện -> XÁC NHẬN THANH TOÁN THÀNH CÔNG
  bridgeCommitEntry("MQTT_PAY", pendingPayment.vehicleWeight); // Cho xe vào cầu (Lưu vào mảng)
  logToSheets(logWeight, logAmount, logCode, "MQTT_PAY");      // Ghi log doanh thu
}

// Khởi tạo quy trình quét mã thanh toán
static void startPendingPayment(float vehicleWeight, const char* source) {
  uint32_t amount = paymentAmountForWeight(vehicleWeight);
  pendingPayment.active = true;
  pendingPayment.code = createPaymentCode(); // Tạo mã
  showQrForAmount(amount, pendingPayment.code); // Hiển thị QR lên TFT
}

// --- XỬ LÝ NÚT BẤM VÀ CẢM BIẾN (IR) ---
static void handleInputEvent(AceButton* button, uint8_t eventType, uint8_t buttonState) {
  if (eventType == AceButton::kEventPressed) {
    uint8_t id = button->getId();
    if (id == INPUT_BARIE) {
      // Cảm biến đầu cầu phát hiện xe
    } else if (id == INPUT_CAU) {
      // Cảm biến sau barrier phát hiện xe -> Đóng barrier lại
      setBarrierOpen(false); 
    } else if (id == INPUT_EXIT) {
      // Cảm biến đuôi cầu báo xe đã thoát -> Bắn UART qua trạm kia báo EXIT
      bridgeUartSendLine(String("EXIT:") + cfg.stationId);
    } else if (id == INPUT_THU_CONG) {
      // Nút bấm tay: Nhấn 1 cái để Xác nhận trả tiền mặt ngay lập tức
      if (pendingPayment.active) { bridgeCommitEntry("BTN7_CASH", ...); }
    }
  } else if (eventType == AceButton::kEventLongPressed) {
    // Nhấn giữ nút 5 giây để điều khiển luồng thủ công
  }
}

// --- GIAO DIỆN MÀN HÌNH TFT VÀ MÃ QR ---
static void drawBridgePanel(bool forceFull) {
  // Hàm này vẽ toàn bộ giao diện điều khiển giao thông (Báo Đỏ, Xanh, Vàng, số xe trên cầu)
  // ... (Gồm các lệnh tft.drawString, tft.fillRect)
}

static String buildVietQrPayload(uint32_t amount, const String& noteOverride) {
  // Hàm gộp các chuỗi TLV tạo thành Payload hoàn chỉnh chuẩn VietQR của VN
  // ...
  return toCrc + String(crcHex);
}

static void drawQr(const String& payload, uint32_t amount, const String& noteValue) {
  // Hàm sử dụng thư viện qrcode.h để vẽ từng điểm pixel (ô vuông đen/trắng) lên màn hình TFT
  // ...
}

// --- LOGIC GIAO THÔNG VÀ CẦU ---
static void bridgeTick() {
  // Hàm này chạy liên tục để kiểm tra thời gian đèn Xanh
  // Nếu hết giờ, nó tự đổi đèn Vàng, và gửi lệnh "WAIT" sang trạm kia
  // ...
  bridgeSwitchDirectionIfNeeded(); // Kiem tra xem cầu có trống không để nhường quyền (SWITCH)
}

static void bridgeCommitEntry(const char* source, float vehicleWeight) {
  // Hàm đẩy 1 xe vào mảng bộ nhớ (FIFO) khi xe chính thức lăn bánh lên cầu
  bridge.bridgeWeight += vehicleWeight; // Cộng dồn tải trọng cầu
  bridgeFifoPush(vehicleWeight);        // Lưu cân nặng xe này vào mảng
  setBarrierOpen(true);                 // Mở thanh chắn cho xe đi
}

// Hàm phân tích các lệnh cài đặt từ Serial (VD: SET BANK 970423)
static bool handleSetCommand(const String& line) { /*...*/ return true; }

// --- HÀM SETUP (CHẠY 1 LẦN KHI BẬT MÁY) ---
void setup() {
  Serial.begin(115200);           // Bật cổng theo dõi Log
  loadConfig();                   // Đọc cài đặt cũ
  rgbLed.begin();                 // Bật đèn giao thông
  gateServo.attach(SERVO_PIN, 500, 2400); // Kích hoạt Servo
  servoClose();                   // Đóng cổng ban đầu
  initLoadcell();                 // Khởi động cân
  tft.init();                     // Bật màn hình
  startupShowWiFiConnection();    // Bắt đầu kết nối WiFi
  bridgeUart.begin(115200, ...);  // Bật cổng nối với trạm kia
  startupChooseInitialDirection();// Lựa chọn xem trạm nào Xanh trước
}

// --- HÀM LOOP (CHẠY VÒNG LẶP LIÊN TỤC VĨNH VIỄN) ---
void loop() {
  inputBarie.check();             // Quét cảm biến Barie
  inputCau.check();               // Quét cảm biến qua cầu
  inputExit.check();              // Quét cảm biến ra khỏi cầu
  inputThuCong.check();           // Quét nút bấm thủ công
  updateLoadcell();               // Đọc cân nặng hiện tại
  bridgeUartTick();               // Quét tin nhắn từ trạm kia
  mqttTick();                     // Giữ kết nối và quét tin nhắn MQTT (Thanh toán)

  // Nếu có người quét mã nhưng sau 120s không trả tiền -> Tự động hủy mã
  if (pendingPayment.active && (millis() - pendingPayment.createdMs > 120000)) {
    pendingPayment.active = false;
    drawBridgePanel(true);
  }

  bridgeTick();                   // Kiểm tra và cập nhật luật giao thông (thời gian đèn)

  if (Serial.available()) {
    processSerialIfAvailable();   // Lắng nghe người dùng gõ phím từ máy tính
  }
}