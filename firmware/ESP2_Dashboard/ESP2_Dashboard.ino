/*
 * =================================================================================
 * DỰ ÁN: TỦ SẤY THÔNG MINH - ESP2 DASHBOARD UNIT
 * VI ĐIỀU KHIỂN: ESP32 DOIT DEV-KIT (30 PIN)
 * MÔ TẢ: Đảm nhận giao diện Dashboard WebServer hiển thị real-time & điều khiển.
 *        ESP2 tự phát ra WiFi SoftAP "Tu_Say_Dashboard" (IP 192.168.4.1).
 *        ESP2 là I2C Master, gửi/nhận dữ liệu với ESP1 (I2C Slave 0x08).
 * 
 * SƠ ĐỒ NỐI DÂY VẬT LÝ:
 *   - Nguồn ESP2: Nối trực tiếp nguồn từ Header 4 pin (cho LCD) sang VIN (+5V) và GND của ESP2.
 *   - SDA: Nối chân D21 (Header LCD) của ESP1 sang chân D13 (GPIO 13) của ESP2.
 *   - SCL: Nối chân D22 (Header LCD) của ESP1 sang chân D12 (GPIO 12) của ESP2.
 * =================================================================================
 */

#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>

// ================= CẤU HÌNH GIAO TIẾP I2C (ESP2 MASTER) =================
#define ESP2_SDA_PIN   13   // D13 (GPIO 13) nối SDA từ ESP1 (D21 Header LCD)
#define ESP2_SCL_PIN   12   // D12 (GPIO 12) nối SCL từ ESP1 (D22 Header LCD)
#define ESP1_I2C_ADDR  0x08

// ================= CẤU HÌNH WIFI PHÁT TRỰC TIẾP (SOFT-AP) =================
const char* ap_ssid      = "Tu_Say_Dashboard";
const char* ap_password  = "12345678";

WebServer server(80);

// ================= CẤU TRÚC DỮ LIỆU GIAO TIẾP I2C =================
struct __attribute__((packed)) DryingData {
  float currentTemp;      // Nhiệt độ hiện tại
  float setTemp;          // Nhiệt độ cài đặt
  uint16_t setTimeMin;    // Thời gian sấy cài đặt (phút)
  uint32_t remainTimeSec; // Thời gian còn lại (giây)
  uint8_t heaterEnable;   // 1: Đang sấy, 0: Dừng
  uint8_t powerPercent;   // Công suất sấy (%)
  uint8_t statusError;    // 0: Bình thường, 1: Qúa nhiệt, 2: Lỗi cảm biến
  uint8_t testLedPwm;     // 1: Đang test băm xung LED1
} dryingData;

struct __attribute__((packed)) CommandData {
  uint8_t cmd;            // 1: Temp, 2: Time, 3: Toggle, 4: LED PWM, 5: LED Fade, 6: Fan, 7: Buzzer, 8: Stop All
  float valFloat;
  int valInt;
};

unsigned long lastI2CPoll = 0;
bool i2cConnected = false;
uint8_t i2cErrCode = 0;

// ================= HÀM QUÉT DÒ THIẾT BỊ I2C TRÊN BUS =================
bool scanI2CBus() {
  Serial.println(F("\n--- [I2C BUS SCANNER] Đang tìm kiếm thiết bị trên bus I2C (SDA=D13, SCL=D12)... ---"));
  bool foundTarget = false;
  int nDevices = 0;
  for (byte address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    byte error = Wire.endTransmission();
    if (error == 0) {
      Serial.printf("  [+) Thấy thiết bị I2C tại địa chỉ 0x%02X", address);
      if (address == ESP1_I2C_ADDR) {
        Serial.print(F(" <--- ESP1 Control Unit!"));
        foundTarget = true;
      }
      Serial.println();
      nDevices++;
    }
  }
  if (nDevices == 0) {
    Serial.println(F("  [X] KHÔNG tìm thấy bất kỳ thiết bị I2C nào! Lỗi dây nối hoặc thiếu trở pull-up."));
  } else {
    Serial.printf("  [OK] Đã quét xong. Tổng số thiết bị tìm thấy: %d\n\n", nDevices);
  }
  return foundTarget;
}

// ================= GỬI LỆNH TỚI ESP1 QUA I2C =================
bool sendCommandToESP1(uint8_t cmd, float valFloat = 0, int valInt = 0) {
  CommandData sendData;
  sendData.cmd = cmd;
  sendData.valFloat = valFloat;
  sendData.valInt = valInt;

  Wire.beginTransmission(ESP1_I2C_ADDR);
  Wire.write((uint8_t*)&sendData, sizeof(sendData));
  uint8_t err = Wire.endTransmission();
  
  if (err == 0) {
    i2cConnected = true;
    i2cErrCode = 0;
    Serial.printf("[ESP2 I2C OK] Gửi lệnh Cmd=%d thành công!\n", cmd);
    return true;
  } else {
    i2cConnected = false;
    i2cErrCode = err;
    Serial.printf("[ESP2 I2C LỖI %d] Gửi lệnh Cmd=%d thất bại! (2=No ACK addr, 3=No ACK data, 4=Line Error)\n", err, cmd);
    return false;
  }
}

// ================= ĐỌC TRẠNG THÁI TỪ ESP1 QUA I2C =================
void requestDataFromESP1() {
  if (millis() - lastI2CPoll >= 250) {
    lastI2CPoll = millis();
    uint8_t bytesReceived = Wire.requestFrom(ESP1_I2C_ADDR, (uint8_t)sizeof(dryingData));
    if (bytesReceived >= sizeof(dryingData)) {
      uint8_t* ptr = (uint8_t*)&dryingData;
      for (size_t i = 0; i < sizeof(dryingData) && Wire.available(); i++) {
        ptr[i] = Wire.read();
      }
      while (Wire.available()) Wire.read();
      i2cConnected = true;
      i2cErrCode = 0;
    } else {
      i2cConnected = false;
      while (Wire.available()) Wire.read();
    }

    // In Log Serial chẩn đoán dữ liệu từ ESP1 sang Serial Monitor của ESP2 mỗi 2 giây (2000ms)
    static unsigned long lastSerialLog = 0;
    if (millis() - lastSerialLog >= 2000) {
      lastSerialLog = millis();
      if (i2cConnected) {
        const char* errStr = "";
        if (dryingData.statusError == 1) errStr = " [⚠️ QUÁ NHIỆT]";
        else if (dryingData.statusError == 2) errStr = " [🔴 MẤT XUNG PRESENCE D4 - Chưa nối GPIO4 hoặc mất GND/VCC]";
        else if (dryingData.statusError == 3) errStr = " [🔴 ĐỌC 0xFF 0xFF - Dây Data Hở/Treo cao]";
        else if (dryingData.statusError == 4) errStr = " [🔴 ĐỌC 0x00 0x00 - Dây Data Chập GND]";

        Serial.printf("[ESP2 READ ESP1 OK] Nhiệt độ: %.1f °C%s | Cài: %.1f °C | Thời gian còn: %u sec | Sấy: %s | Công suất: %d%% | Test LED1: %s\n",
                      dryingData.currentTemp,
                      errStr,
                      dryingData.setTemp,
                      dryingData.remainTimeSec,
                      (dryingData.heaterEnable ? "BẬT" : "TẮT"),
                      dryingData.powerPercent,
                      (dryingData.testLedPwm ? "BĂM XUNG PWM" : "TẮT"));
      } else {
        Serial.printf("[ESP2 READ ESP1 ERROR] 🔴 LỖI I2C: Không nhận được phản hồi từ ESP1 (ErrCode: %d)\n", i2cErrCode);
      }
    }
  }
}

// ================= REST API DATA (JSON) =================
void handleApiData() {
  String json = "{";
  json += "\"currentTemp\":" + String(dryingData.currentTemp, 1) + ",";
  json += "\"setTemp\":" + String(dryingData.setTemp, 1) + ",";
  json += "\"setTimeMin\":" + String(dryingData.setTimeMin) + ",";
  json += "\"remainTimeSec\":" + String(dryingData.remainTimeSec) + ",";
  json += "\"heaterEnable\":" + String(dryingData.heaterEnable) + ",";
  json += "\"powerPercent\":" + String(dryingData.powerPercent) + ",";
  json += "\"statusError\":" + String(dryingData.statusError) + ",";
  json += "\"testLedPwm\":" + String(dryingData.testLedPwm) + ",";
  json += "\"i2cConnected\":" + String(i2cConnected ? 1 : 0) + ",";
  json += "\"i2cErrCode\":" + String(i2cErrCode);
  json += "}";
  server.send(200, "application/json", json);
}

// ================= REST API CONTROL =================
void handleApiControl() {
  if (server.hasArg("cmd")) {
    String cmdStr = server.arg("cmd");
    if (cmdStr == "temp" && server.hasArg("val")) {
      float val = server.arg("val").toFloat();
      sendCommandToESP1(1, val, 0);
    } else if (cmdStr == "time" && server.hasArg("val")) {
      int val = server.arg("val").toInt();
      sendCommandToESP1(2, 0, val);
    } else if (cmdStr == "toggle") {
      sendCommandToESP1(3, 0, 0);
    } else if (cmdStr == "test_led_pwm" && server.hasArg("val")) {
      int val = server.arg("val").toInt();
      sendCommandToESP1(4, 0, val);
    } else if (cmdStr == "test_led_fade") {
      sendCommandToESP1(5, 0, 0);
    } else if (cmdStr == "test_fan_on") {
      sendCommandToESP1(6, 0, 1);
    } else if (cmdStr == "test_fan_off") {
      sendCommandToESP1(6, 0, 0);
    } else if (cmdStr == "test_beep") {
      sendCommandToESP1(7, 0, 0);
    } else if (cmdStr == "stop_all_test") {
      sendCommandToESP1(8, 0, 0);
    } else if (cmdStr == "test_heater_full") {
      sendCommandToESP1(9, 0, 0);
    } else if (cmdStr == "set_max_pwr" && server.hasArg("val")) {
      sendCommandToESP1(10, 0, server.arg("val").toInt());
    }
    server.send(200, "text/plain", "OK");
  } else {
    server.send(400, "text/plain", "Bad Request");
  }
}

// ================= REST API QUÉT I2C =================
void handleApiScanI2C() {
  bool found = scanI2CBus();
  if (found) {
    server.send(200, "text/plain", "FOUND 0x08");
  } else {
    server.send(200, "text/plain", "NOT FOUND");
  }
}

// ================= DASHBOARD UI HTML/CSS/JS =================
void handleRoot() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html lang="vi">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Dashboard Tủ Sấy Thông Minh</title>
    <style>
        :root {
            --bg-color: #0f172a;
            --card-bg: #1e293b;
            --primary: #38bdf8;
            --danger: #ef4444;
            --success: #22c55e;
            --warning: #f59e0b;
            --text-color: #f8fafc;
        }
        * { box-sizing: border-box; margin: 0; padding: 0; font-family: 'Segoe UI', system-ui, sans-serif; }
        body { background: var(--bg-color); color: var(--text-color); display: flex; justify-content: center; padding: 20px; min-height: 100vh; }
        .container { width: 100%; max-width: 500px; }
        .header { text-align: center; margin-bottom: 20px; }
        .header h1 { font-size: 24px; color: var(--primary); font-weight: 700; margin-bottom: 4px; }
        .header p { color: #94a3b8; font-size: 14px; }
        .card { background: var(--card-bg); border-radius: 16px; padding: 20px; margin-bottom: 16px; border: 1px solid #334155; box-shadow: 0 10px 25px rgba(0,0,0,0.3); }
        .temp-display { text-align: center; margin: 15px 0; }
        .temp-val { font-size: 48px; font-weight: 800; color: #ff7675; text-shadow: 0 0 20px rgba(255,118,117,0.3); }
        .status-badge { display: inline-block; padding: 6px 14px; border-radius: 20px; font-size: 13px; font-weight: 600; text-transform: uppercase; }
        .status-on { background: rgba(34, 197, 94, 0.2); color: var(--success); border: 1px solid var(--success); }
        .status-off { background: rgba(239, 68, 68, 0.2); color: var(--danger); border: 1px solid var(--danger); }
        .grid-2 { display: grid; grid-template-columns: 1fr 1fr; gap: 12px; }
        .stat-box { background: #0f172a; padding: 12px; border-radius: 12px; text-align: center; }
        .stat-label { font-size: 12px; color: #94a3b8; margin-bottom: 4px; }
        .stat-val { font-size: 18px; font-weight: 700; color: #e2e8f0; }
        .ctrl-btn-group { display: flex; gap: 8px; margin-top: 10px; }
        .btn { flex: 1; padding: 10px; border: none; border-radius: 8px; font-weight: 600; cursor: pointer; transition: 0.2s; color: white; font-size: 15px; }
        .btn:active { transform: scale(0.96); }
        .btn-blue { background: #0284c7; } .btn-blue:hover { background: #0369a1; }
        .btn-orange { background: #ea580c; } .btn-orange:hover { background: #c2410c; }
        .btn-start { background: var(--success); padding: 14px; width: 100%; font-size: 18px; font-weight: 700; border-radius: 12px; margin-top: 10px; }
        .btn-stop { background: var(--danger); padding: 14px; width: 100%; font-size: 18px; font-weight: 700; border-radius: 12px; margin-top: 10px; }
        .progress-bar { background: #334155; height: 10px; border-radius: 5px; overflow: hidden; margin-top: 8px; }
        .progress-fill { background: linear-gradient(90deg, #38bdf8, #f59e0b, #ef4444); height: 100%; width: 0%; transition: width 0.3s; }
    </style>
</head>
<body>
    <div class="container">
        <div class="header">
            <h1>🔥 DASHBOARD TỦ SẤY</h1>
            <p>Điều khiển & Giám sát Kép ESP32</p>
        </div>

        <div class="card">
            <!-- BANNER TRẠNG THÁI KẾT NỐI I2C -->
            <div id="i2cBanner" style="padding:10px 14px; border-radius:10px; font-weight:bold; font-size:13px; margin-bottom:14px; text-align:center; background:#1e293b; border:1px solid #334155;">
                🔄 Đang kiểm tra kết nối I2C tới ESP1...
            </div>

            <div style="display:flex; justify-content:space-between; align-items:center;">
                <span class="stat-label">TRẠNG THÁI MÁY SẤY</span>
                <span id="statusBadge" class="status-badge status-off">ĐÃ DỪNG</span>
            </div>
            <div class="temp-display">
                <div class="temp-val"><span id="currTemp">--</span> °C</div>
                <div class="stat-label">Nhiệt Độ Thực Cảm Biến</div>
            </div>
            <div class="progress-bar"><div id="pwrFill" class="progress-fill"></div></div>
            <div style="display:flex; justify-content:space-between; font-size:12px; color:#94a3b8; margin-top:4px;">
                <span>Công suất sấy: <b id="pwrVal">0%</b></span>
                <span id="errorVal" style="color:var(--danger)"></span>
            </div>
        </div>

        <div class="card">
            <div class="grid-2">
                <div class="stat-box">
                    <div class="stat-label">CÀI ĐẶT NHIỆT ĐỘ SẤY</div>
                    <div class="stat-val"><span id="setTemp">50</span> °C</div>
                    <input type="range" id="tempSlider" min="25" max="100" value="50" oninput="onTempSliderInput(this.value)" onchange="sendTemp(this.value)" style="width:100%; margin:8px 0; accent-color:#38bdf8; cursor:pointer;">
                    <div class="ctrl-btn-group">
                        <button class="btn btn-blue" style="font-size:12px; padding:4px 0;" onclick="sendTemp(40)">40°C</button>
                        <button class="btn btn-blue" style="font-size:12px; padding:4px 0;" onclick="sendTemp(50)">50°C</button>
                        <button class="btn btn-blue" style="font-size:12px; padding:4px 0;" onclick="sendTemp(60)">60°C</button>
                        <button class="btn btn-orange" style="font-size:12px; padding:4px 0;" onclick="sendTemp(70)">70°C</button>
                        <button class="btn btn-orange" style="font-size:12px; padding:4px 0;" onclick="sendTemp(80)">80°C</button>
                    </div>
                </div>
                <div class="stat-box">
                    <div class="stat-label">CÀI ĐẶT THỜI GIAN SẤY</div>
                    <div class="stat-val"><span id="setTime">60</span> Phút</div>
                    <input type="range" id="timeSlider" min="10" max="720" step="5" value="60" oninput="onTimeSliderInput(this.value)" onchange="sendTime(this.value)" style="width:100%; margin:8px 0; accent-color:#38bdf8; cursor:pointer;">
                    <div class="ctrl-btn-group">
                        <button class="btn btn-blue" style="font-size:12px; padding:4px 0;" onclick="sendTime(30)">30m</button>
                        <button class="btn btn-blue" style="font-size:12px; padding:4px 0;" onclick="sendTime(60)">1h</button>
                        <button class="btn btn-blue" style="font-size:12px; padding:4px 0;" onclick="sendTime(120)">2h</button>
                        <button class="btn btn-orange" style="font-size:12px; padding:4px 0;" onclick="sendTime(240)">4h</button>
                        <button class="btn btn-orange" style="font-size:12px; padding:4px 0;" onclick="sendTime(480)">8h</button>
                    </div>
                </div>
            </div>
        </div>

        <div class="card">
            <div class="stat-label" style="text-align:center;">THỜI GIAN ĐẾM NGƯỢC CÒN LẠI</div>
            <div class="stat-val" style="font-size:28px; text-align:center; color:#38bdf8; margin:8px 0;" id="remainTime">00:00:00</div>
            <button id="toggleBtn" class="btn btn-start" onclick="toggleDryer()">BẮT ĐẦU SẤY</button>
        </div>

        <!-- CHỌN MỨC GIỚI HẠN CÔNG SUẤT TỐI ĐA SẤY -->
        <div class="card" style="border-color:#38bdf8;">
            <div class="stat-label" style="text-align:center; color:#38bdf8; font-weight:bold;">⚡ GIỚI HẠN CÔNG SUẤT SẤY TỐI ĐA (CHỐNG NÓNG GẮT)</div>
            <div class="ctrl-btn-group" style="margin-top:10px;">
                <button class="btn btn-blue" style="font-size:12px;" onclick="sendCmd('set_max_pwr&val=20')">20% (Rất Nhẹ)</button>
                <button class="btn" style="background:#22c55e; font-size:12px; font-weight:bold;" onclick="sendCmd('set_max_pwr&val=40')">40% (Dịu Nhẹ)</button>
                <button class="btn btn-orange" style="font-size:12px;" onclick="sendCmd('set_max_pwr&val=60')">60% (Vừa)</button>
                <button class="btn" style="background:#ef4444; font-size:12px;" onclick="sendCmd('set_max_pwr&val=100')">100% (Tối Đa)</button>
            </div>
        </div>

        <!-- TEST PHẦN CỨNG & BĂM XUNG LED1 -->
        <div class="card" style="border-color:#f59e0b;">
            <div style="font-size:14px; font-weight:bold; color:#f59e0b; margin-bottom:10px; text-transform:uppercase;">💡 TEST BĂM XUNG LED1 & PHẦN CỨNG (DASHBOARD TEST)</div>

            <div style="margin-bottom:12px; background:#0f172a; padding:10px; border-radius:10px; border:1px solid #0284c7;">
                <div class="stat-label" style="color:#38bdf8; font-weight:bold; margin-bottom:6px;">BĂM XUNG LED1 (GPIO 26 / MOC3020):</div>
                <div class="ctrl-btn-group">
                    <button class="btn btn-blue" style="font-size:13px;" onclick="sendCmd('test_led_pwm&val=25')">PWM 25%</button>
                    <button class="btn btn-blue" style="font-size:13px;" onclick="sendCmd('test_led_pwm&val=50')">PWM 50%</button>
                    <button class="btn btn-blue" style="font-size:13px;" onclick="sendCmd('test_led_pwm&val=75')">PWM 75%</button>
                    <button class="btn" style="background:#22c55e; font-size:13px;" onclick="sendCmd('test_led_pwm&val=100')">PWM 100%</button>
                </div>
                <div class="ctrl-btn-group" style="margin-top:8px;">
                    <button class="btn" style="background:#dc2626; font-size:13px; font-weight:bold;" onclick="sendCmd('test_heater_full')">🔥 TEST SỢI ĐỐT (HIGH 100%)</button>
                    <button class="btn" style="background:#8b5cf6; font-size:13px;" onclick="sendCmd('test_led_fade')">🌀 FADE LED1</button>
                    <button class="btn" style="background:#ef4444; font-size:13px;" onclick="sendCmd('test_led_pwm&val=0')">⏹️ TẮT LED1</button>
                </div>
            </div>

            <div style="margin-bottom:12px;">
                <div class="stat-label" style="margin-bottom:4px;">TEST QUẠT & CÒI BÁO:</div>
                <div class="ctrl-btn-group">
                    <button class="btn" style="background:#22c55e;" onclick="sendCmd('test_fan_on')">▶️ BẬT QUẠT</button>
                    <button class="btn" style="background:#ef4444;" onclick="sendCmd('test_fan_off')">⏹️ TẮT QUẠT</button>
                    <button class="btn" style="background:#8b5cf6;" onclick="sendCmd('test_beep')">🔔 KÊU CÒI</button>
                </div>
            </div>

            <button class="btn" style="background:#ef4444; width:100%; font-size:14px; padding:10px;" onclick="sendCmd('stop_all_test')">🛑 TẮT HẾT PHẦN CỨNG TEST</button>
        </div>
    </div>

    <script>
        var isDraggingTemp = false;
        var isDraggingTime = false;
        var currentSetTemp = 50;
        var currentSetTime = 60;

        function fetchStatus() {
            var xhr = new XMLHttpRequest();
            xhr.open('GET', '/api/data', true);
            xhr.onreadystatechange = function() {
                if (xhr.readyState === 4 && xhr.status === 200) {
                    try {
                        var data = JSON.parse(xhr.responseText);
                        
                        var i2cBanner = document.getElementById('i2cBanner');
                        if (data.i2cConnected === 1) {
                            i2cBanner.style.background = 'rgba(34, 197, 94, 0.15)';
                            i2cBanner.style.color = '#22c55e';
                            i2cBanner.style.border = '1px solid #22c55e';
                            i2cBanner.innerHTML = '🟢 KẾT NỐI I2C THÀNH CÔNG VỚI ESP1 (ADDRESS 0x08)';
                        } else {
                            i2cBanner.style.background = 'rgba(239, 68, 68, 0.15)';
                            i2cBanner.style.color = '#ef4444';
                            i2cBanner.style.border = '1px solid #ef4444';
                            var errStr = (data.i2cErrCode === 2) ? 'NACK Addr (ESP1 chưa mở hoặc sai dây)' :
                                         (data.i2cErrCode === 3) ? 'NACK Data' :
                                         (data.i2cErrCode === 4) ? 'Lỗi Tín Hiệu (Chập/Ngược Dây SDA SCL)' : 'ESP1 Không Phản Hồi';
                            i2cBanner.innerHTML = '🔴 LỖI LINK I2C D12/D13 KHI KẾT NỐI ESP1!<br><span style="font-size:11px; font-weight:normal;">Chi tiết: ' + errStr + '</span> <button onclick="scanI2C()" style="margin-left:8px; padding:2px 8px; font-size:11px; background:#0284c7; color:white; border:none; border-radius:4px; cursor:pointer;">🔍 Quét Lại Bus</button>';
                        }

                        document.getElementById('currTemp').innerHTML = (Math.round(data.currentTemp * 10) / 10).toFixed(1);
                        document.getElementById('setTemp').innerHTML = (Math.round(data.setTemp * 10) / 10).toFixed(1);
                        document.getElementById('setTime').innerHTML = data.setTimeMin;
                        
                        if (!isDraggingTemp) document.getElementById('tempSlider').value = Math.round(data.setTemp);
                        if (!isDraggingTime) document.getElementById('timeSlider').value = data.setTimeMin;

                        currentSetTemp = data.setTemp;
                        currentSetTime = data.setTimeMin;

                        var sec = (data.heaterEnable === 1 && data.remainTimeSec > 0 && data.remainTimeSec < 864000) ? data.remainTimeSec : 0;
                        var h = Math.floor(sec / 3600);
                        var m = Math.floor((sec % 3600) / 60);
                        var s = sec % 60;
                        var hStr = (h < 10 ? '0' : '') + h;
                        var mStr = (m < 10 ? '0' : '') + m;
                        var sStr = (s < 10 ? '0' : '') + s;
                        document.getElementById('remainTime').innerHTML = hStr + ':' + mStr + ':' + sStr;

                        document.getElementById('pwrFill').style.width = data.powerPercent + '%';
                        document.getElementById('pwrVal').innerHTML = data.powerPercent + '%';

                        var badge = document.getElementById('statusBadge');
                        var btn = document.getElementById('toggleBtn');
                        if (data.heaterEnable === 1) {
                            badge.className = 'status-badge status-on';
                            if (data.powerPercent > 20) {
                                badge.innerHTML = '🔥 SẤY PID LIÊN TỤC (' + data.powerPercent + '% MẠNH)';
                            } else if (data.powerPercent > 0) {
                                badge.innerHTML = '🌀 PID ỔN ĐỊNH DỊU NHẸ (' + data.powerPercent + '% YẾU)';
                            } else {
                                badge.innerHTML = '✅ ĐÃ ĐẠT NHIỆT ĐỘ CÀI ĐẶT';
                            }
                            btn.className = 'btn btn-stop';
                            btn.innerHTML = 'DỪNG MÁY SẤY KHẨN CẤP';
                        } else {
                            badge.className = 'status-badge status-off';
                            badge.style.background = '';
                            badge.style.color = '';
                            badge.innerHTML = '🛑 ĐÃ DỪNG SẤY';
                            btn.className = 'btn btn-start';
                            btn.innerHTML = 'BẮT ĐẦU SẤY';
                        }

                        var err = document.getElementById('errorVal');
                        if (data.statusError === 1) err.innerHTML = '⚠️ QUÁ NHIỆT (>160°C)!';
                        else if (data.statusError === 2) err.innerHTML = '🔴 LỖI DS18B20: Mất xung Presence D4 (Chưa nối GPIO4 / Mất GND / Mất 3.3V)';
                        else if (data.statusError === 3) err.innerHTML = '🔴 LỖI DS18B20: Hở Dây Data (Đọc 0xFF 0xFF - Kiểm tra giắc cắm)';
                        else if (data.statusError === 4) err.innerHTML = '🔴 LỖI DS18B20: Chập GND (Đọc 0x00 0x00)';
                        else err.innerHTML = '';
                    } catch(e) {}
                }
            };
            xhr.send();
        }

        function onTempSliderInput(val) {
            isDraggingTemp = true;
            document.getElementById('setTemp').innerHTML = parseFloat(val).toFixed(1);
        }

        function sendTemp(val) {
            isDraggingTemp = false;
            sendReq('/api/control?cmd=temp&val=' + val);
        }

        function onTimeSliderInput(val) {
            isDraggingTime = true;
            document.getElementById('setTime').innerHTML = val;
        }

        function sendTime(val) {
            isDraggingTime = false;
            sendReq('/api/control?cmd=time&val=' + val);
        }

        function toggleDryer() {
            sendReq('/api/control?cmd=toggle');
        }

        function sendCmd(param) {
            sendReq('/api/control?cmd=' + param);
        }

        function sendReq(url) {
            var xhr = new XMLHttpRequest();
            xhr.open('GET', url, true);
            xhr.send();
        }

        function scanI2C() {
            var xhr = new XMLHttpRequest();
            xhr.open('GET', '/api/scan_i2c', true);
            xhr.onreadystatechange = function() {
                if (xhr.readyState === 4 && xhr.status === 200) {
                    alert('Kết quả quét I2C: ' + xhr.responseText);
                }
            };
            xhr.send();
        }

        setInterval(fetchStatus, 800);
        fetchStatus();
    </script>
</body>
</html>
)rawliteral";

  server.send(200, "text/html", html);
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

  // 1. Khởi tạo I2C Master trên ESP2 (SDA = D13/GPIO 13, SCL = D12/GPIO 12)
  pinMode(ESP2_SDA_PIN, INPUT_PULLUP);
  pinMode(ESP2_SCL_PIN, INPUT_PULLUP);
  Wire.begin(ESP2_SDA_PIN, ESP2_SCL_PIN, 100000);
  Wire.setTimeOut(100);

  // Thử quét thiết bị trên bus I2C khi khởi động
  scanI2CBus();

  // 2. Phát WiFi SoftAP (Tủ sấy tự phát WiFi riêng, không cần kết nối mạng nào)
  WiFi.mode(WIFI_AP);
  WiFi.softAP(ap_ssid, ap_password);
  IPAddress IP = WiFi.softAPIP();

  Serial.print(F("ESP2 SoftAP Started! IP Address: "));
  Serial.println(IP);

  // 3. Khởi tạo REST API & WebServer
  server.on("/", handleRoot);
  server.on("/api/data", handleApiData);
  server.on("/api/control", handleApiControl);
  server.on("/api/scan_i2c", handleApiScanI2C);
  server.begin();

  Serial.println(F("ESP2 Dashboard Unit Started Successfully!"));
}

// ================= VÒNG LẶP CHÍNH =================
void loop() {
  server.handleClient();
  requestDataFromESP1();
}
