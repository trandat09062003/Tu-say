/*
 * =================================================================================
 * DỰ ÁN: TỦ SẤY THÔNG MINH - ESP32 CONTROL & TEST DASHBOARD (TƯƠNG THÍCH ANDROID CŨ)
 * VI ĐIỀU KHIỂN: ESP32 DOIT DEV-KIT (30 PIN)
 * 
 * ĐÃ TỐI ƯU GIAO DIỆN WEB CHO ANDROID ĐỜI CŨ (ANDROID 4.4 -> 7.0 / CHROME CŨ):
 *   - Thay thế fetch() bằng XMLHttpRequest (XHR) cổ điển tương thích 100%.
 *   - Loại bỏ ES6 Arrow function (=>), Template String (``), padStart().
 *   - Sử dụng cú pháp ES5 chuẩn (var, function, chuỗi +) chạy mượt trên mọi điện thoại.
 * =================================================================================
 */

#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>

// 0: DS18B20 (Digital 1-Wire - GPIO 4) | 1: LM35 (Analog - GPIO 35) | 2: MAX31865 (SPI PT100)
#define SENSOR_TYPE_DS18B20  0
#define SENSOR_TYPE_LM35     1
#define SENSOR_TYPE_MAX31865 2

#define SENSOR_TYPE SENSOR_TYPE_DS18B20 // Mặc định dùng cảm biến kỹ thuật số DS18B20

#if SENSOR_TYPE == SENSOR_TYPE_DS18B20
  #include <OneWire.h>
  #include <DallasTemperature.h>
  #define PIN_DS18B20  4   // Dây Data DS18B20 nối D4 (GPIO 4), cần trở kéo lên 4.7kΩ tới 3.3V/5V
  static OneWire oneWireDS(PIN_DS18B20);
  static DallasTemperature ds18b20Sensors(&oneWireDS);
  static DeviceAddress ds18b20Addr;
  static bool ds18b20Found = false;
#elif SENSOR_TYPE == SENSOR_TYPE_LM35
  #define PIN_LM35     35  // Pad 20 PCB: GPIO 35 (LM35 Analog Input)
#elif SENSOR_TYPE == SENSOR_TYPE_MAX31865
  #include <Adafruit_MAX31865.h>
  #define MAX_CS   5
  #define MAX_DI   23
  #define MAX_DO   19
  #define MAX_CLK  18
  Adafruit_MAX31865 thermo = Adafruit_MAX31865(MAX_CS, MAX_DI, MAX_DO, MAX_CLK);
  #define RREF      430.0    
  #define RNOMINAL  100.0    
#endif

// ================= CẤU HÌNH CHÂN GPIO CHUẨN MẠCH PCB =================
#define PIN_SOI_DOT    26   // Pad 24 PCB: GPIO 26 (Triac sấy - Active HIGH)
#define PIN_QUAT       14   // Pad 26 PCB: GPIO 14 (Relay Quạt RL2 - Active LOW)
#define PIN_LOA        15   // Pad 3  PCB: GPIO 15 (Còi báo SP1 - Active LOW)
#define PIN_ZERO_CROSS 27   // Pad 25 PCB: GPIO 27 (Xung Zero Cross PC817)

#define PIN_KEY_UP     33   // Pad 22 PCB: GPIO 33 (Nút UP1 - Active LOW)
#define PIN_KEY_DOWN   32   // Pad 21 PCB: GPIO 32 (Nút DOWN1 - Active LOW)

// ================= WIFI & WEBSERVER (MẶC ĐỊNH TẮT ĐỂ ESP1 CHUYÊN TRÁCH I2C) =================
#define ENABLE_ESP1_WIFI 0   // 0: Tắt WiFi ESP1 (chỉ kết nối I2C), 1: Bật WiFi AP Tu_Say_Control

#if ENABLE_ESP1_WIFI
  const char* ap_ssid     = "Tu_Say_Control";
  const char* ap_password = "12345678";
  WebServer server(80);
#endif

// ================= BIẾN TRẠNG THÁI HỆ THỐNG =================
volatile bool zeroCrossed = false;
volatile unsigned long zeroCrossCount = 0;
uint8_t ds18b20DiagStatus = 0;

float currentTemp = 25.0;
float setTemp = 50.0;
int setTimeMin = 60;
long remainTimeSec = 0;

bool heaterEnable = false;    // Chế độ sấy tự động đang CHẠY hay DỪNG
int delayTriac = 10000;       // Độ trễ Triac (1000us = 100%, 10000us = TẮT)
int powerPercent = 0;
uint8_t maxPowerLimit = 40;   // Giới hạn công suất sấy tối đa (Mặc định 40%)

// --- CHẾ ĐỘ TEST PHẦN CỨNG THỦ CÔNG (MANUAL TEST) ---
bool manualTestMode = false;  // true: Đang ở chế độ test riêng từng linh kiện
bool testFanState   = false;  // Trạng thái test quạt (true=BẬT, false=TẮT)
int  testHeaterPwr  = 0;      // Công suất test sợi đốt (0%, 50%, 100%)

// Biến cho chế độ Test Băm Xung LED1 (GPIO 26 / PIN PWM)
bool testLedPwmMode  = false; // true: Đang băm xung test LED1
int  testLedDuty     = 0;     // Duty cycle % (0 -> 100)
bool testLedAutoFade = false; // Tự động băm xung tăng giảm (breathing effect)
int  fadeDir         = 2;     // Tốc độ thay đổi duty
unsigned long lastLedFadeTime = 0;

unsigned long lastTempRead = 0;
unsigned long lastSecondTick = 0;
unsigned long lastButtonCheck = 0;

// ================= CẤU TRÚC DỮ LIỆU I2C GIỮA ESP1 VÀ ESP2 =================
struct __attribute__((packed)) DryingData {
  float currentTemp;
  float setTemp;
  uint16_t setTimeMin;
  uint32_t remainTimeSec;
  uint8_t heaterEnable;
  uint8_t powerPercent;
  uint8_t statusError;
  uint8_t testLedPwm;
};

struct __attribute__((packed)) CommandData {
  uint8_t cmd;
  float valFloat;
  int valInt;
};

// ================= HÀM XỬ LÝ LỆNH VÀ DỮ LIỆU QUA I2C (SLAVE 0x08) =================
void receiveI2CCommand(int bytes) {
  if (bytes >= sizeof(CommandData)) {
    CommandData cmdRecv;
    uint8_t* ptr = (uint8_t*)&cmdRecv;
    for (size_t i = 0; i < sizeof(CommandData) && Wire.available(); i++) {
      ptr[i] = Wire.read();
    }
    // Dọn dẹp bộ đệm thừa nếu có
    while (Wire.available()) Wire.read();

    Serial.printf("[ESP1 I2C RECV] Cmd: %d, valFloat: %.1f, valInt: %d\n", cmdRecv.cmd, cmdRecv.valFloat, cmdRecv.valInt);

    if (cmdRecv.cmd == 1) {        // Set Temp
      setTemp = cmdRecv.valFloat;
      beep(30);
    } else if (cmdRecv.cmd == 2) { // Set Time
      setTimeMin = cmdRecv.valInt;
      if (heaterEnable) remainTimeSec = (long)setTimeMin * 60;
      beep(30);
    } else if (cmdRecv.cmd == 3) { // Toggle Auto
      toggleAutoDrying();
    } else if (cmdRecv.cmd == 4) { // Test LED PWM
      manualTestMode = true;
      heaterEnable = false;
      testLedPwmMode = true;
      testLedAutoFade = false;
      testLedDuty = cmdRecv.valInt;
      if (testLedDuty <= 0) {
        testLedDuty = 0;
        testLedPwmMode = false;
        digitalWrite(PIN_SOI_DOT, LOW);
      }
      powerPercent = testLedDuty;
      beep(40);
    } else if (cmdRecv.cmd == 5) { // Test LED Fade
      manualTestMode = true;
      heaterEnable = false;
      testLedPwmMode = true;
      testLedAutoFade = true;
      testLedDuty = 0;
      powerPercent = 50;
      beep(40);
    } else if (cmdRecv.cmd == 6) { // Test Fan
      manualTestMode = true;
      heaterEnable = false;
      setFanState(cmdRecv.valInt == 1);
      beep(40);
    } else if (cmdRecv.cmd == 7) { // Test Buzzer
      beep(200);
    } else if (cmdRecv.cmd == 8) { // Stop All Test
      manualTestMode = false;
      testLedPwmMode = false;
      testLedAutoFade = false;
      testLedDuty = 0;
      testHeaterPwr = 0;
      setFanState(false);
      digitalWrite(PIN_SOI_DOT, LOW);
      delayTriac = 10000;
      powerPercent = 0;
      beep(100);
    } else if (cmdRecv.cmd == 9) { // Test Sợi Đốt 100% (High DC kích trực tiếp Triac)
      manualTestMode = true;
      heaterEnable = false;
      testLedPwmMode = false;
      digitalWrite(PIN_SOI_DOT, HIGH); // Kích 100% HIGH
      powerPercent = 100;
      beep(60);
    } else if (cmdRecv.cmd == 10) { // Giới hạn công suất tối đa
      maxPowerLimit = (uint8_t)cmdRecv.valInt;
      if (maxPowerLimit < 10) maxPowerLimit = 10;
      if (maxPowerLimit > 100) maxPowerLimit = 100;
      beep(40);
    }
  }
}

void requestI2CData() {
  DryingData sendData;
  sendData.currentTemp = currentTemp;
  sendData.setTemp = setTemp;
  sendData.setTimeMin = setTimeMin;
  sendData.remainTimeSec = remainTimeSec;
  sendData.heaterEnable = heaterEnable ? 1 : 0;
  sendData.powerPercent = powerPercent;

  if (currentTemp > 160.0) {
    sendData.statusError = 1; // Báo động quá nhiệt
  } else if (currentTemp == -127.0) {
    sendData.statusError = (ds18b20DiagStatus != 0) ? ds18b20DiagStatus : 2; // Lỗi cảm biến DS18B20
  } else {
    sendData.statusError = 0; // Bình thường
  }

  sendData.testLedPwm = testLedPwmMode ? 1 : 0;

  Wire.write((uint8_t*)&sendData, sizeof(sendData));
}

// ================= HÀM BẬT / TẮT QUẠT CHUẨN ĐIỆN TỬ (FIX A1015 5V) =================
void setFanState(bool turnOn) {
  testFanState = turnOn;
  if (turnOn) {
    pinMode(PIN_QUAT, OUTPUT);
    digitalWrite(PIN_QUAT, LOW);  // Kích LOW (0V) -> Transistor A1015 dẫn -> BẬT Quạt
  } else {
    digitalWrite(PIN_QUAT, HIGH);
    pinMode(PIN_QUAT, INPUT);     // Chuyển High-Z -> Cắt hoàn toàn cực B A1015 -> TẮT Quạt 100%
  }
}

// ================= HÀM BẬT / TẮT CÒI (FIX A1015 5V) =================
void setBuzzerState(bool turnOn) {
  if (turnOn) {
    pinMode(PIN_LOA, OUTPUT);
    digitalWrite(PIN_LOA, LOW);   // Kêu còi
  } else {
    digitalWrite(PIN_LOA, HIGH);
    pinMode(PIN_LOA, INPUT);      // Tắt còi 100%
  }
}

void beep(int ms) {
  setBuzzerState(true);
  delay(ms);
  setBuzzerState(false);
}

// ================= NGẮT ZERO CROSS =================
void IRAM_ATTR zeroCrossISR() {
  zeroCrossed = true;
  zeroCrossCount++;
}

// ================= BẬT / TẮT CHẾ ĐỘ SẤY TỰ ĐỘNG =================
void toggleAutoDrying() {
  manualTestMode = false; // Thoát chế độ test thủ công khi sấy tự động
  testLedPwmMode = false;
  testLedAutoFade = false;
  testLedDuty = 0;
  heaterEnable = !heaterEnable;

  if (heaterEnable) {
    remainTimeSec = (long)setTimeMin * 60;
    setFanState(true);    // Bật Quạt
    beep(150);
  } else {
    remainTimeSec = 0;
    setFanState(false);   // Tắt Quạt
    digitalWrite(PIN_SOI_DOT, LOW); // Tắt Sợi đốt
    delayTriac = 10000;
    powerPercent = 0;
    beep(100); delay(80); beep(100);
  }
}

// ================= ĐỌC NÚT NHẤN VẬT LÝ (CHỐNG NHIỄU EMI 220V) =================
static unsigned long dualButtonPressStart = 0;

void readPhysicalButtons() {
  if (millis() - lastButtonCheck > 200) {
    bool upPressed   = (digitalRead(PIN_KEY_UP) == LOW);
    bool downPressed = (digitalRead(PIN_KEY_DOWN) == LOW);

    // Bắt buộc giữ 2 nút cùng lúc >1.5 giây mới bật/tắt (Triệt tiêu 100% nhiễu EMI Triac)
    if (upPressed && downPressed) {
      if (dualButtonPressStart == 0) {
        dualButtonPressStart = millis();
      } else if (millis() - dualButtonPressStart >= 1500) {
        toggleAutoDrying();
        dualButtonPressStart = 0;
        lastButtonCheck = millis() + 600;
        return;
      }
    } else {
      dualButtonPressStart = 0;
    }

    // Nút UP1: Tăng nhiệt độ
    if (upPressed && !downPressed) {
      setTemp += 1.0;
      if (setTemp > 150.0) setTemp = 150.0;
      beep(40);
      lastButtonCheck = millis();
    }

    // Nút DOWN1: Giảm nhiệt độ
    if (downPressed && !upPressed) {
      setTemp -= 1.0;
      if (setTemp < 25.0) setTemp = 25.0;
      beep(40);
      lastButtonCheck = millis();
    }
  }
}

#if SENSOR_TYPE == SENSOR_TYPE_DS18B20
// --- GIAO TIẾP DS18B20 DÙNG THƯ VIỆN CHUẨN DALLASTEMPERATURE & ONEWIRE ---
#endif

// ================= ĐỌC NHIỆT ĐỘ CẢM BIẾN =================
void readTemperature() {
  if (millis() - lastTempRead >= 800) {
    lastTempRead = millis();

#if SENSOR_TYPE == SENSOR_TYPE_DS18B20
    static uint8_t failCnt = 0;
    float readVal = ds18b20Found ? ds18b20Sensors.getTempC(ds18b20Addr) : ds18b20Sensors.getTempCByIndex(0);

    if (readVal > -55.0 && readVal < 125.0 && readVal != 85.0) {
      currentTemp = readVal;
      ds18b20DiagStatus = 0; // Đọc tốt
      failCnt = 0;
    } else {
      failCnt++;
      if (failCnt >= 4) { // Bắt buộc hỏng liên tục 4 lần (>3.2 giây) mới báo lỗi -127
        currentTemp = -127.0;
        ds18b20DiagStatus = 2; // Lỗi mất kết nối cảm biến
      }
    }
    ds18b20Sensors.requestTemperatures();
#elif SENSOR_TYPE == SENSOR_TYPE_LM35
    long sumAnalog = 0;
    for (int i = 0; i < 10; i++) {
      sumAnalog += analogRead(PIN_LM35);
      delayMicroseconds(30);
    }
    int rawAnalog = sumAnalog / 10;
    float mv = (rawAnalog / 4095.0) * 3300.0;
    currentTemp = mv / 10.0;
#elif SENSOR_TYPE == SENSOR_TYPE_MAX31865
    uint8_t fault = thermo.readFault();
    if (fault) {
      thermo.clearFault();
      Serial.printf("[TEMP MAX31865 ERROR] Fault code: 0x%02X\n", fault);
    } else {
      currentTemp = thermo.temperature(RNOMINAL, RREF);
    }
#endif

    // In Log Serial kiểm tra hoạt động cảm biến định kỳ mỗi 2 giây (2000ms)
    static unsigned long lastTempLog = 0;
    if (millis() - lastTempLog >= 2000) {
      lastTempLog = millis();
#if SENSOR_TYPE == SENSOR_TYPE_DS18B20
      if (currentTemp <= -100.0) {
        Serial.printf("[TEMP LOG DS18B20 - GPIO %d] 🔴 LỖI: Chưa kết nối cảm biến DS18B20 hoặc thiếu trở kéo 4.7kΩ!\n", PIN_DS18B20);
      } else {
        Serial.printf("[TEMP LOG DS18B20 - GPIO %d] 🟢 Nhiệt độ Digital: %.2f °C\n", PIN_DS18B20, currentTemp);
      }
#elif SENSOR_TYPE == SENSOR_TYPE_LM35
      Serial.printf("[TEMP LOG LM35 - GPIO %d] Nhiệt độ Analog: %.1f °C\n", PIN_LM35, currentTemp);
#elif SENSOR_TYPE == SENSOR_TYPE_MAX31865
      Serial.printf("[TEMP LOG PT100] Cảm biến MAX31865 | Nhiệt độ: %.1f °C\n", currentTemp);
#endif
    }

    // An toàn: Ngắt nếu quá nhiệt (> 160°C)
    if (currentTemp > 160.0 && heaterEnable) {
      toggleAutoDrying();
      beep(800);
    }
  }
}

#if ENABLE_ESP1_WIFI
// ================= REST API TRẢ VỀ DỮ LIỆU JSON =================
void handleApiData() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  String json = "{";
  json += "\"currentTemp\":" + String(currentTemp, 1) + ",";
  json += "\"setTemp\":" + String(setTemp, 1) + ",";
  json += "\"setTimeMin\":" + String(setTimeMin) + ",";
  json += "\"remainTimeSec\":" + String(remainTimeSec) + ",";
  json += "\"heaterEnable\":" + String(heaterEnable ? 1 : 0) + ",";
  json += "\"powerPercent\":" + String(powerPercent) + ",";
  json += "\"zeroCrossCount\":" + String(zeroCrossCount) + ",";
  json += "\"btnUp\":" + String(digitalRead(PIN_KEY_UP) == LOW ? 1 : 0) + ",";
  json += "\"btnDown\":" + String(digitalRead(PIN_KEY_DOWN) == LOW ? 1 : 0) + ",";
  json += "\"manualTest\":" + String(manualTestMode ? 1 : 0) + ",";
  json += "\"testFan\":" + String(testFanState ? 1 : 0) + ",";
  json += "\"testHeaterPwr\":" + String(testHeaterPwr) + ",";
  json += "\"testLedPwm\":" + String(testLedPwmMode ? 1 : 0) + ",";
  json += "\"testLedDuty\":" + String(testLedDuty) + ",";
  json += "\"testLedAutoFade\":" + String(testLedAutoFade ? 1 : 0);
  json += "}";
  server.send(200, "application/json", json);
}

// ================= REST API XỬ LÝ LỆNH TỪ WEB =================
void handleApiControl() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  if (server.hasArg("cmd")) {
    String cmd = server.arg("cmd");

    // 1. Lệnh Chế độ Sấy Tự Động
    if (cmd == "temp" && server.hasArg("val")) {
      setTemp = server.arg("val").toFloat();
      beep(30);
    } else if (cmd == "time" && server.hasArg("val")) {
      setTimeMin = server.arg("val").toInt();
      if (heaterEnable) remainTimeSec = (long)setTimeMin * 60;
      beep(30);
    } else if (cmd == "toggle_auto") {
      toggleAutoDrying();
    }

    // 2. Lệnh Test Thử Phần Cứng Riêng Lẻ (Nút BẬT & TẮT riêng biệt)
    else if (cmd == "test_fan_on") {
      manualTestMode = true;
      heaterEnable = false;
      setFanState(true); // BẬT QUẠT
      beep(50);
    } else if (cmd == "test_fan_off") {
      setFanState(false); // TẮT QUẠT 100%
      beep(50);
    } else if (cmd == "test_led_pwm" && server.hasArg("val")) {
      manualTestMode = true;
      heaterEnable = false;
      testLedPwmMode = true;
      testLedAutoFade = false;
      testLedDuty = server.arg("val").toInt();
      if (testLedDuty <= 0) {
        testLedDuty = 0;
        testLedPwmMode = false;
        digitalWrite(PIN_SOI_DOT, LOW);
      }
      powerPercent = testLedDuty;
      beep(50);
    } else if (cmd == "test_led_fade") {
      manualTestMode = true;
      heaterEnable = false;
      testLedPwmMode = true;
      testLedAutoFade = true;
      testLedDuty = 0;
      powerPercent = 50;
      beep(50);
    } else if (cmd == "test_heater" && server.hasArg("val")) {
      manualTestMode = true;
      heaterEnable = false;
      testLedPwmMode = false;
      testLedAutoFade = false;
      testHeaterPwr = server.arg("val").toInt();
      if (testHeaterPwr == 0) delayTriac = 10000;
      else if (testHeaterPwr == 50) delayTriac = 5000;
      else if (testHeaterPwr == 100) delayTriac = 1000;
      powerPercent = testHeaterPwr;
      beep(50);
    } else if (cmd == "test_beep") {
      beep(200);
    } else if (cmd == "stop_all_test") {
      manualTestMode = false;
      testLedPwmMode = false;
      testLedAutoFade = false;
      testLedDuty = 0;
      testHeaterPwr = 0;
      setFanState(false); // Tắt quạt 100%
      digitalWrite(PIN_SOI_DOT, LOW); // Tắt Triac / LED1
      delayTriac = 10000;
      powerPercent = 0;
      beep(100);
    }

    server.send(200, "text/plain", "OK");
  } else {
    server.send(400, "text/plain", "Bad Request");
  }
}

// ================= GIAO DIỆN WEB ES5 TƯƠNG THÍCH MỌI DÒNG ANDROID CŨ =================
void handleRoot() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  String html = R"rawliteral(
<!DOCTYPE html>
<html lang="vi">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Điều Khiển & Test Tủ Sấy</title>
    <style>
        * { box-sizing: border-box; margin: 0; padding: 0; font-family: Arial, sans-serif; }
        body { background: #0f172a; color: #f8fafc; padding: 15px; display: flex; justify-content: center; }
        .box { width: 100%; max-width: 480px; }
        .card { background: #1e293b; border-radius: 12px; padding: 16px; margin-bottom: 14px; border: 1px solid #334155; }
        .title { font-size: 15px; font-weight: bold; color: #38bdf8; margin-bottom: 10px; text-transform: uppercase; border-bottom: 1px solid #334155; padding-bottom: 5px; }
        .temp-huge { font-size: 42px; font-weight: bold; color: #ff7675; text-align: center; margin: 8px 0; }
        .btn { padding: 12px; border: none; border-radius: 8px; font-size: 15px; font-weight: bold; cursor: pointer; color: white; }
        .btn:active { opacity: 0.8; }
        .btn-green { background: #22c55e; width: 100%; font-size: 18px; }
        .btn-red { background: #ef4444; width: 100%; font-size: 18px; }
        .btn-blue { background: #0284c7; flex: 1; }
        .btn-orange { background: #ea580c; flex: 1; }
        .btn-purple { background: #8b5cf6; width: 100%; margin-top: 6px; }
        .btn-test { padding: 10px 14px; font-size: 14px; font-weight: bold; border-radius: 8px; border: none; cursor: pointer; color: white; flex: 1; }
        .btn-on { background: #22c55e !important; }
        .btn-off { background: #ef4444 !important; }
        .row { display: flex; gap: 8px; margin-top: 8px; }
        .stat { background: #0f172a; padding: 10px; border-radius: 8px; text-align: center; flex: 1; }
        .label { font-size: 12px; color: #94a3b8; }
        .val { font-size: 18px; font-weight: bold; margin-top: 2px; }
    </style>
</head>
<body>
    <div class="box">
        <h2 style="text-align:center; color:#38bdf8; margin-bottom:12px;">🔥 TỦ SẤY THÔNG MINH</h2>

        <!-- TAB 1: SẤY TỰ ĐỘNG -->
        <div class="card">
            <div class="title">1. CHẾ ĐỘ SẤY TỰ ĐỘNG</div>
            
            <div class="temp-huge"><span id="currTemp">--</span> °C</div>
            <div style="text-align:center; font-size:12px; color:#94a3b8;">Nhiệt độ thực tế</div>

            <div class="row" style="margin-top:12px;">
                <div class="stat">
                    <div class="label">CÀI NHIỆT ĐỘ</div>
                    <div class="val"><span id="setTemp">50</span> °C</div>
                    <div class="row">
                        <button class="btn btn-blue" onclick="adjTemp(-1)">-1°</button>
                        <button class="btn btn-orange" onclick="adjTemp(+1)">+1°</button>
                    </div>
                </div>
                <div class="stat">
                    <div class="label">CÀI THỜI GIAN</div>
                    <div class="val"><span id="setTime">60</span> Phút</div>
                    <div class="row">
                        <button class="btn btn-blue" onclick="adjTime(-5)">-5m</button>
                        <button class="btn btn-orange" onclick="adjTime(+5)">+5m</button>
                    </div>
                </div>
            </div>

            <div style="margin-top:12px; text-align:center;">
                <div class="label">THỜI GIAN CÒN LẠI: <b id="remainTime" style="color:#38bdf8; font-size:16px;">00:00:00</b></div>
                <div style="margin-top:8px;">
                    <button id="btnAuto" class="btn btn-green" onclick="cmd('toggle_auto')">▶️ BẮT ĐẦU SẤY TỰ ĐỘNG</button>
                </div>
            </div>
        </div>

        <!-- TAB 2: TEST THỦ CÔNG RIÊNG LẺ LINH KIỆN -->
        <div class="card" style="border-color:#f59e0b;">
            <div class="title" style="color:#f59e0b;">2. TEST RIÊNG LẺ PHẦN CỨNG (NÚT RÕ RÀNG)</div>

            <!-- TEST BĂM XUNG LED1 -->
            <div style="margin-bottom:14px; background:#0f172a; padding:10px; border-radius:8px; border:1px solid #0284c7;">
                <div class="label" style="margin-bottom:6px; color:#38bdf8; font-weight:bold;">💡 TEST BĂM XUNG LED1 (GPIO 26 - Pad 24 / PIN PWM):</div>
                <div class="row">
                    <button class="btn-test btn-on" style="background:#0284c7;" onclick="cmdVal('test_led_pwm', 25)">💡 PWM 25%</button>
                    <button class="btn-test btn-on" style="background:#0284c7;" onclick="cmdVal('test_led_pwm', 50)">💡 PWM 50%</button>
                    <button class="btn-test btn-on" style="background:#0284c7;" onclick="cmdVal('test_led_pwm', 75)">💡 PWM 75%</button>
                    <button class="btn-test btn-on" style="background:#22c55e;" onclick="cmdVal('test_led_pwm', 100)">💡 PWM 100%</button>
                </div>
                <div class="row" style="margin-top:6px;">
                    <button class="btn-test btn-on" style="background:#8b5cf6;" onclick="cmd('test_led_fade')">🌀 TỰ ĐỘNG BĂM XUNG (BREATHING FADE)</button>
                    <button class="btn-test btn-off" onclick="cmdVal('test_led_pwm', 0)">⏹️ TẮT LED1</button>
                </div>
            </div>

            <!-- TEST QUẠT -->
            <div style="margin-bottom:14px;">
                <div class="label" style="margin-bottom:6px;">🌀 TEST QUẠT (GPIO 14 - Pad 26):</div>
                <div class="row">
                    <button class="btn-test btn-on" onclick="cmd('test_fan_on')">▶️ BẬT QUẠT</button>
                    <button class="btn-test btn-off" onclick="cmd('test_fan_off')">⏹️ TẮT QUẠT</button>
                </div>
            </div>

            <!-- TEST SỢI ĐỐT -->
            <div style="margin-bottom:14px;">
                <div class="label" style="margin-bottom:6px;">⚡ TEST SỢI ĐỐT TRIAC (GPIO 26 - Pad 24):</div>
                <div class="row">
                    <button class="btn-test btn-on" onclick="cmdVal('test_heater', 100)">⚡ SẤY 100%</button>
                    <button class="btn-test btn-on" style="background:#f59e0b;" onclick="cmdVal('test_heater', 50)">⚡ SẤY 50%</button>
                    <button class="btn-test btn-off" onclick="cmdVal('test_heater', 0)">⏹️ TẮT SỢI ĐỐT</button>
                </div>
            </div>

            <!-- TEST CÒI BÁO -->
            <div>
                <button class="btn btn-purple" onclick="cmd('test_beep')">🔔 KÊU CÒI BÍP (GPIO 15 - Pad 3)</button>
            </div>

            <div style="margin-top:12px;">
                <button class="btn btn-red" style="font-size:14px; padding:10px;" onclick="cmd('stop_all_test')">🛑 TẮT HẾT PHẦN CỨNG</button>
            </div>

            <!-- HIỂN THỊ THÔNG SỐ MONITOR -->
            <div class="row" style="margin-top:12px; font-size:12px;">
                <div class="stat">Zero-Cross: <b id="zcCount" style="color:#22c55e;">0</b></div>
                <div class="stat">Quạt: <b id="fanStatus" style="color:#22c55e;">TẮT</b></div>
                <div class="stat">LED1 PWM: <b id="ledPwmStatus" style="color:#38bdf8;">OFF</b></div>
                <div class="stat">Nút UP: <b id="btnUp">OFF</b></div>
                <div class="stat">Nút DOWN: <b id="btnDown">OFF</b></div>
            </div>
        </div>
    </div>

    <script>
        var currentSetTemp = 50;
        var currentSetTime = 60;

        function zeroPad(num) {
            return (num < 10 ? '0' : '') + num;
        }

        function update() {
            var xhr = new XMLHttpRequest();
            xhr.open('GET', '/api/data', true);
            xhr.onreadystatechange = function() {
                if (xhr.readyState === 4 && xhr.status === 200) {
                    try {
                        var d = JSON.parse(xhr.responseText);
                        document.getElementById('currTemp').innerHTML = d.currentTemp.toFixed(1);
                        document.getElementById('setTemp').innerHTML = d.setTemp.toFixed(1);
                        document.getElementById('setTime').innerHTML = d.setTimeMin;
                        currentSetTemp = d.setTemp;
                        currentSetTime = d.setTimeMin;

                        // Remaining time
                        var sec = d.remainTimeSec;
                        var h = Math.floor(sec / 3600);
                        var m = Math.floor((sec % 3600) / 60);
                        var s = sec % 60;
                        document.getElementById('remainTime').innerHTML = 
                            zeroPad(h) + ':' + zeroPad(m) + ':' + zeroPad(s);

                        // Auto drying button state
                        var btnAuto = document.getElementById('btnAuto');
                        if (d.heaterEnable === 1) {
                            btnAuto.className = 'btn btn-red';
                            btnAuto.innerHTML = '⏹️ DỪNG SẤY TỰ ĐỘNG';
                        } else {
                            btnAuto.className = 'btn btn-green';
                            btnAuto.innerHTML = '▶️ BẮT ĐẦU SẤY TỰ ĐỘNG';
                        }

                        // Monitoring info
                        document.getElementById('fanStatus').innerHTML = (d.testFan === 1 || d.heaterEnable === 1) ? 'BẬT' : 'TẮT';
                        document.getElementById('ledPwmStatus').innerHTML = (d.testLedPwm === 1) ? (d.testLedAutoFade === 1 ? 'FADE' : d.testLedDuty + '%') : 'OFF';
                        document.getElementById('zcCount').innerHTML = d.zeroCrossCount;
                        document.getElementById('btnUp').innerHTML = d.btnUp === 1 ? 'NHẤN' : 'KHÔNG';
                        document.getElementById('btnDown').innerHTML = d.btnDown === 1 ? 'NHẤN' : 'KHÔNG';
                    } catch(e) {}
                }
            };
            xhr.send();
        }

        function adjTemp(delta) {
            currentSetTemp += delta;
            cmdVal('temp', currentSetTemp);
        }

        function adjTime(delta) {
            currentSetTime += delta;
            cmdVal('time', currentSetTime);
        }

        function cmd(action) {
            var xhr = new XMLHttpRequest();
            xhr.open('GET', '/api/control?cmd=' + action, true);
            xhr.send();
        }

        function cmdVal(action, val) {
            var xhr = new XMLHttpRequest();
            xhr.open('GET', '/api/control?cmd=' + action + '&val=' + val, true);
            xhr.send();
        }

        setInterval(update, 500);
        update();
    </script>
</body>
</html>
)rawliteral";

  server.send(200, "text/html", html);
}
#endif

// ================= THUẬT TOÁN PID ĐIỀU KHIỂN NHIỆT ĐỘ SẤY DỊU NHẸ =================
float pidKp = 3.0;   // Giảm Kp từ 6.0 -> 3.0 để nhiệt tăng từ từ dịu nhẹ
float pidKi = 0.03;  // Hệ số tích phân Integral
float pidKd = 2.5;   // Hệ số vi phân Derivative chống vọt nhiệt

static float pidIntegral = 0.0;
static float pidLastError = 0.0;
static unsigned long lastPidTime = 0;

void computePID() {
  if (millis() - lastPidTime >= 400) { // Tính toán PID mỗi 400ms
    float dt = (millis() - lastPidTime) / 1000.0;
    lastPidTime = millis();

    if (!heaterEnable || currentTemp <= -50.0 || currentTemp >= 160.0) {
      pidIntegral = 0.0;
      pidLastError = 0.0;
      powerPercent = 0;
      delayTriac = 10000;
      return;
    }

    float error = setTemp - currentTemp;

    // Tích phân Integral với Anti-Windup clamp khống chế
    pidIntegral += error * dt;
    if (pidIntegral > 100.0) pidIntegral = 100.0;
    if (pidIntegral < -100.0) pidIntegral = -100.0;

    // Vi phân Derivative
    float derivative = (error - pidLastError) / dt;
    pidLastError = error;

    // Tổng đầu ra PID
    float output = (pidKp * error) + (pidKi * pidIntegral) + (pidKd * derivative);

    // GIỚI HẠN CÔNG SUẤT TỐI ĐA NẠP VÀO SỢI ĐỐT (Mặc định khống chế max 40%)
    if (output > maxPowerLimit) output = maxPowerLimit;
    
    // Nếu chưa tới nhiệt độ cài đặt, giữ công suất tối thiểu 5% để sấy liên tục không ngắt hẳn
    if (output < 5.0 && currentTemp < setTemp) output = 5.0;
    if (output < 0.0) output = 0.0;

    powerPercent = (uint8_t)output;

    // Quy đổi % công suất ra thời gian trễ mở Triac (delayTriac micro-giây)
    if (powerPercent > 0) {
      delayTriac = 10000 - (unsigned int)(powerPercent * 90);
    } else {
      delayTriac = 10000;
    }
  }
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

  // 1. Cấu hình I/O chân công suất
  pinMode(PIN_SOI_DOT, OUTPUT);
  digitalWrite(PIN_SOI_DOT, LOW);   // Tắt Sợi đốt (GPIO 26)

  setFanState(false);               // Tắt Quạt 100% (GPIO 14 High-Z)
  setBuzzerState(false);            // Tắt Còi 100% (GPIO 15 High-Z)

  // 2. Cấu hình 2 Nút bấm vật lý
  pinMode(PIN_KEY_UP, INPUT_PULLUP);
  pinMode(PIN_KEY_DOWN, INPUT_PULLUP);

  // 3. Ngắt Zero Cross
  pinMode(PIN_ZERO_CROSS, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_ZERO_CROSS), zeroCrossISR, RISING);

  // 4. Khởi tạo Cảm biến
#if SENSOR_TYPE == SENSOR_TYPE_DS18B20
  ds18b20Sensors.begin();
  ds18b20Found = ds18b20Sensors.getAddress(ds18b20Addr, 0);
  ds18b20Sensors.setWaitForConversion(true);
  if (ds18b20Found) {
    ds18b20Sensors.setResolution(ds18b20Addr, 12);
    ds18b20Sensors.requestTemperaturesByAddress(ds18b20Addr);
    float initVal = ds18b20Sensors.getTempC(ds18b20Addr);
    if (initVal > -55.0 && initVal < 125.0 && initVal != 85.0) {
      currentTemp = initVal;
      ds18b20DiagStatus = 0;
    }
  } else {
    ds18b20Sensors.requestTemperatures();
    float initVal = ds18b20Sensors.getTempCByIndex(0);
    if (initVal > -55.0 && initVal < 125.0 && initVal != 85.0) {
      currentTemp = initVal;
      ds18b20DiagStatus = 0;
    }
  }
  ds18b20Sensors.setWaitForConversion(false);
  ds18b20Sensors.requestTemperatures();
#elif SENSOR_TYPE == SENSOR_TYPE_LM35
  pinMode(PIN_LM35, INPUT);
#elif SENSOR_TYPE == SENSOR_TYPE_MAX31865
  thermo.begin(MAX31865_3WIRE);
#endif

  // 5. Cấu hình WiFi (Mặc định WIFI_OFF để chuyên trách làm I2C Slave)
#if ENABLE_ESP1_WIFI
  WiFi.mode(WIFI_AP);
  WiFi.softAP(ap_ssid, ap_password);
  Serial.print(F("ESP1 AP Started! IP: "));
  Serial.println(WiFi.softAPIP());
#else
  WiFi.mode(WIFI_OFF);
  Serial.println(F("[ESP1] WiFi OFF - Chạy chế độ thuần I2C Slave (Tiết kiệm điện & RF)"));
#endif

  // 6. Khởi tạo I2C Slave 0x08 (SDA=GPIO 21, SCL=GPIO 22 trên Header LCD JP2)
  pinMode(21, INPUT_PULLUP);
  pinMode(22, INPUT_PULLUP);
  Wire.begin((uint8_t)0x08, 21, 22, 100000U);
  Wire.onReceive(receiveI2CCommand);
  Wire.onRequest(requestI2CData);
  Serial.println(F("[ESP1 I2C] Slave started at address 0x08 (SDA=GPIO 21, SCL=GPIO 22)"));

  // 7. Khởi tạo REST API & WebServer (nếu bật WiFi)
#if ENABLE_ESP1_WIFI
  server.on("/", handleRoot);
  server.on("/api/data", handleApiData);
  server.on("/api/control", handleApiControl);
  server.begin();
#endif

  beep(200); // Tiếng bíp báo khởi động xong
}

// ================= VÒNG LẶP CHÍNH =================
void loop() {
#if ENABLE_ESP1_WIFI
  server.handleClient();
#endif
  readPhysicalButtons();
  readTemperature();

  // --- 1. SẤY TỰ ĐỘNG - ĐẾM NGƯỢC THỜI GIAN ---
  if (heaterEnable) {
    if (millis() - lastSecondTick >= 1000) {
      lastSecondTick = millis();
      if (remainTimeSec > 0) {
        remainTimeSec--;
      }
      if (remainTimeSec == 0) {
        heaterEnable = false;
        remainTimeSec = 0;
        setFanState(false);             // Tắt Quạt
        digitalWrite(PIN_SOI_DOT, LOW); // Tắt Sợi đốt (GPIO 26)
        delayTriac = 10000;
        powerPercent = 0;

        for (int i = 0; i < 3; i++) {
          beep(400); delay(200);
        }
      }
    }
  } else {
    remainTimeSec = 0;
  }

  // --- 2. THUẬT TOÁN ĐIỀU KHIỂN NHIỆT ĐỘ PID TỰ ĐỘNG (SẤY LIÊN TỤC MẠNH/YẾU) ---
  if (!manualTestMode && !testLedPwmMode) {
    if (heaterEnable) {
      setFanState(true); // Quạt luôn quay khi sấy
      computePID();      // Tính toán công suất PID 0% - 100%
    } else {
      setFanState(false);             // Tắt Quạt
      digitalWrite(PIN_SOI_DOT, LOW); // Tắt Sợi đốt
      powerPercent = 0;
      delayTriac = 10000;
    }
  }

  // --- 3. KÍCH MỞ TRIAC ĐỒNG BỘ PHA AC (ZERO-CROSS AC PHASE ANGLE CONTROL) ---
  static unsigned long lastZeroCrossTime = 0;

  if (zeroCrossed) {
    zeroCrossed = false;
    lastZeroCrossTime = millis();

    if (!testLedPwmMode && heaterEnable && powerPercent > 0) {
      if (powerPercent >= 98) {
        digitalWrite(PIN_SOI_DOT, HIGH); // Công suất 100% -> Mở rực rỡ 100%
      } else {
        delayMicroseconds(delayTriac);
        digitalWrite(PIN_SOI_DOT, HIGH);
        delayMicroseconds(1500); // Giữ xung kích 1.5ms để Triac mở chắc chắn & LED1 sáng mượt
        digitalWrite(PIN_SOI_DOT, LOW);
      }
    } else if (!testLedPwmMode && !heaterEnable && !manualTestMode) {
      digitalWrite(PIN_SOI_DOT, LOW);
    }
  }

  // --- 4. SOFTWARE PWM 100Hz KHI TEST BẰNG CÁP USB (KHÔNG CÓ ĐIỆN AC 220V ZERO-CROSS) ---
  bool isAcPluggedIn = (millis() - lastZeroCrossTime < 200);

  if (testLedPwmMode || (!isAcPluggedIn && heaterEnable)) {
    uint8_t duty = testLedPwmMode ? testLedDuty : powerPercent;

    if (testLedPwmMode && testLedAutoFade) {
      if (millis() - lastLedFadeTime >= 15) {
        lastLedFadeTime = millis();
        testLedDuty += fadeDir;
        if (testLedDuty >= 100) { testLedDuty = 100; fadeDir = -2; }
        if (testLedDuty <= 0)   { testLedDuty = 0;   fadeDir = 2; }
      }
      duty = testLedDuty;
    }

    unsigned long nowUs = micros();
    unsigned long cycleUs = nowUs % 10000;
    unsigned long highUs = (unsigned long)duty * 100;

    if (cycleUs < highUs) {
      digitalWrite(PIN_SOI_DOT, HIGH);
    } else {
      digitalWrite(PIN_SOI_DOT, LOW);
    }
  }
}
