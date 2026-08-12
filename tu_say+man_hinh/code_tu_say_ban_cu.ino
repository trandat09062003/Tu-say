#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Adafruit_MAX31865.h>

// ================= CẤU HÌNH CHÂN GPIO =================
#define PIN_SOI_DOT    26   
#define PIN_QUAT_1     4    
#define PIN_QUAT_2     14   
#define PIN_LOA        15   
#define PIN_ZERO_CROSS 27   

#define PIN_KEY1       34   // BẬT/TẮT SẤY 
#define PIN_KEY2       35   // TĂNG (UP)
#define PIN_KEY3       33   // GIẢM (DOWN)
#define PIN_KEY4       32   // CHUYỂN CHẾ ĐỘ (MODE - TEMP/TIME)

// ================= CẤU HÌNH MAX31865 (SPI) =================
#define MAX_CS   5
#define MAX_DI   23
#define MAX_DO   19
#define MAX_CLK  18
Adafruit_MAX31865 thermo = Adafruit_MAX31865(MAX_CS, MAX_DI, MAX_DO, MAX_CLK);
#define RREF      430.0    
#define RNOMINAL  100.0    

// ================= CẤU HÌNH WIFI & WEBSERVER =================
const char* ssid = "Tu_Say_ESP32";      
const char* password = "12345678";      
WebServer server(80);                   

// ================= KHỞI TẠO LCD =================
LiquidCrystal_I2C lcd(0x27, 16, 2); 

// ================= BIẾN HỆ THỐNG & HẸN GIỜ =================
volatile bool zeroCrossed = false;
float currentTemp = 0.0;      
float setTemp = 50.0;         

int setTimeMin = 60;          // Thời gian sấy cài đặt (Phút)
long remainTimeSec = 0;       // Thời gian đếm ngược (Giây)
bool settingTimeMode = false; // Phân biệt đang chỉnh Nhiệt hay chỉnh Thời gian

bool heaterEnable = false;    
int delayTriac = 10000;       

unsigned long lastTempRead = 0;
unsigned long lastLCDUpdate = 0;
unsigned long lastButtonPress = 0;
unsigned long lastSecondTick = 0;

// ================= NGẮT ZERO CROSS =================
void IRAM_ATTR zeroCrossISR() {
  zeroCrossed = true;
}

// ================= HÀM XỬ LÝ TRẠNG THÁI MÁY SẤY =================
void toggleHeater() {
  heaterEnable = !heaterEnable; 
  if (heaterEnable) {
    remainTimeSec = setTimeMin * 60; // Bắt đầu đếm ngược mẻ mới
  } else {
    remainTimeSec = 0; // Reset nếu tắt ngang
  }
  digitalWrite(PIN_LOA, HIGH); delay(100); digitalWrite(PIN_LOA, LOW);
}

// ================= GIAO DIỆN WEB =================
void handleRoot() {
  String html = "<!DOCTYPE html><html lang='vi'><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<style>body{font-family: Arial; text-align: center; background: #f4f4f9; padding: 10px;}";
  html += ".card{background: #fff; padding: 15px; border-radius: 10px; box-shadow: 0 4px 8px rgba(0,0,0,0.2); max-width: 400px; margin: auto;}";
  html += "h2{color: #2c3e50; margin-bottom: 5px;} p{font-size: 16px; color: #34495e; margin: 8px 0;}";
  html += "button{padding: 10px; font-size: 16px; margin: 5px; cursor: pointer; border-radius: 6px; border: none; color: white; font-weight: bold; width: 120px;}";
  html += ".btn-up{background-color: #e67e22;} .btn-down{background-color: #3498db;}";
  html += ".btn-on{background-color: #e74c3c; width: 255px;} .btn-off{background-color: #2ecc71; width: 255px;}";
  html += ".box{border: 1px solid #ddd; padding: 10px; border-radius: 8px; margin-bottom: 10px;}";
  html += "</style></head><body>";
  
  html += "<div class='card'>";
  html += "<h2>BẢNG ĐIỀU KHIỂN TỦ SẤY</h2>";
  
  // Trạng thái chung
  String statusText = heaterEnable ? "<span style='color:red;'>ĐANG SẤY</span>" : "<span style='color:green;'>ĐÃ DỪNG</span>";
  html += "<p>Trạng thái: <strong>" + statusText + "</strong></p><hr>";

  // Khối Nhiệt Độ
  html += "<div class='box'><p>Nhiệt độ hiện tại: <strong style='color: #e74c3c; font-size: 20px;'>" + String(currentTemp, 1) + " °C</strong></p>";
  html += "<p>Nhiệt độ cài đặt: <strong>" + String(setTemp, 1) + " °C</strong></p>";
  html += "<a href='/temp_up'><button class='btn-up'>+ NHIỆT</button></a>";
  html += "<a href='/temp_down'><button class='btn-down'>- NHIỆT</button></a></div>";

  // Khối Thời Gian
  int m = remainTimeSec / 60;
  int s = remainTimeSec % 60;
  String timeStr = String(m) + " phút " + String(s) + " giây";
  html += "<div class='box'><p>Cài đặt thời gian: <strong>" + String(setTimeMin) + " Phút</strong></p>";
  if(heaterEnable) html += "<p>Thời gian còn lại: <strong style='color: #8e44ad; font-size: 18px;'>" + timeStr + "</strong></p>";
  else html += "<p>Thời gian còn lại: <strong>0 phút 0 giây</strong></p>";
  html += "<a href='/time_up'><button class='btn-up'>+ THỜI GIAN</button></a>";
  html += "<a href='/time_down'><button class='btn-down'>- THỜI GIAN</button></a></div>";
  
  // Khối Bật Tắt
  if (heaterEnable) {
    html += "<a href='/toggle'><button class='btn-on'>DỪNG MÁY SẤY KHẨN CẤP</button></a>";
  } else {
    html += "<a href='/toggle'><button class='btn-off'>BẮT ĐẦU SẤY</button></a>";
  }
  
  html += "</div><script>setTimeout(function(){location.reload();}, 1500);</script></body></html>"; 
  server.send(200, "text/html", html);
}

void handleTempUp() { setTemp += 1.0; server.sendHeader("Location", "/"); server.send(303); }
void handleTempDown() { setTemp -= 1.0; server.sendHeader("Location", "/"); server.send(303); }
void handleTimeUp() { setTimeMin += 1; server.sendHeader("Location", "/"); server.send(303); }
void handleTimeDown() { setTimeMin -= 1; if(setTimeMin < 1) setTimeMin = 1; server.sendHeader("Location", "/"); server.send(303); }
void handleToggleWeb() { toggleHeater(); server.sendHeader("Location", "/"); server.send(303); }

// ================= ĐỌC NÚT NHẤN VẬT LÝ =================
void readButtons() {
  if (millis() - lastButtonPress > 200) {
    
    // Nút 1: Bật / Tắt máy
    if (digitalRead(PIN_KEY1) == LOW) { 
      toggleHeater();
      lastButtonPress = millis();
    }
    
    // Nút 4: Chuyển đổi chế độ cài đặt (Nhiệt <-> Thời gian)
    if (digitalRead(PIN_KEY4) == LOW) {
      settingTimeMode = !settingTimeMode;
      digitalWrite(PIN_LOA, HIGH); delay(50); digitalWrite(PIN_LOA, LOW);
      lastButtonPress = millis();
    }

    // Nút 2: TĂNG (Up)
    if (digitalRead(PIN_KEY2) == LOW) { 
      if (settingTimeMode) {
        setTimeMin += 1; // Tăng 1 phút
        if (setTimeMin > 999) setTimeMin = 999;
      } else {
        setTemp += 1.0;  // Tăng 1 độ
        if (setTemp > 150.0) setTemp = 150.0;
      }
      digitalWrite(PIN_LOA, HIGH); delay(50); digitalWrite(PIN_LOA, LOW);
      lastButtonPress = millis();
    }

    // Nút 3: GIẢM (Down)
    if (digitalRead(PIN_KEY3) == LOW) { 
      if (settingTimeMode) {
        setTimeMin -= 1; // Giảm 1 phút
        if (setTimeMin < 1) setTimeMin = 1; // Tối thiểu 1 phút
      } else {
        setTemp -= 1.0;  // Giảm 1 độ
        if (setTemp < 25.0) setTemp = 25.0;
      }
      digitalWrite(PIN_LOA, HIGH); delay(50); digitalWrite(PIN_LOA, LOW);
      lastButtonPress = millis();
    }
  }
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

  // 1. Cấu hình I/O
  pinMode(PIN_SOI_DOT, OUTPUT);
  pinMode(PIN_QUAT_1, OUTPUT);
  pinMode(PIN_QUAT_2, OUTPUT);
  pinMode(PIN_LOA, OUTPUT);
  digitalWrite(PIN_SOI_DOT, LOW);
  digitalWrite(PIN_QUAT_1, LOW);
  digitalWrite(PIN_QUAT_2, LOW);
  digitalWrite(PIN_LOA, LOW);

  pinMode(PIN_KEY1, INPUT); 
  pinMode(PIN_KEY2, INPUT); 
  pinMode(PIN_KEY3, INPUT_PULLUP);
  pinMode(PIN_KEY4, INPUT_PULLUP);

  pinMode(PIN_ZERO_CROSS, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_ZERO_CROSS), zeroCrossISR, RISING);

  // 2. Khởi tạo MAX31865 (3-WIRE)
  thermo.begin(MAX31865_3WIRE); 

  // 3. Khởi tạo LCD
  lcd.init();
  lcd.backlight();
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("KHOI DONG WIFI..");

  // 4. Phát WiFi
  WiFi.softAP(ssid, password);
  IPAddress IP = WiFi.softAPIP();
  lcd.setCursor(0, 1);
  lcd.print("IP: "); lcd.print(IP);
  delay(3000);
  lcd.clear();

  // 5. Khởi tạo WebServer
  server.on("/", handleRoot);
  server.on("/temp_up", handleTempUp);
  server.on("/temp_down", handleTempDown);
  server.on("/time_up", handleTimeUp);
  server.on("/time_down", handleTimeDown);
  server.on("/toggle", handleToggleWeb);
  server.begin();
}

// ================= VÒNG LẶP CHÍNH =================
void loop() {
  server.handleClient();
  readButtons();

  // --- 1. XỬ LÝ ĐẾM NGƯỢC THỜI GIAN (1 Giây / Lần) ---
  if (heaterEnable && millis() - lastSecondTick >= 1000) {
    lastSecondTick = millis();
    if (remainTimeSec > 0) {
      remainTimeSec--;
      // NẾU HẾT GIỜ -> TỰ ĐỘNG NGẮT VÀ BÁO CÒI
      if (remainTimeSec == 0) {
        heaterEnable = false;
        digitalWrite(PIN_QUAT_1, LOW);
        digitalWrite(PIN_QUAT_2, LOW);
        delayTriac = 10000; 
        digitalWrite(PIN_SOI_DOT, LOW); 
        
        // Kêu 3 tiếng Bíp dài báo hiệu xong mẻ sấy
        for(int i=0; i<3; i++) {
          digitalWrite(PIN_LOA, HIGH); delay(400); 
          digitalWrite(PIN_LOA, LOW); delay(200);
        }
      }
    }
  }

  // --- 2. ĐỌC NHIỆT ĐỘ TỪ MAX31865 (Mỗi 500ms) ---
  if (millis() - lastTempRead >= 500) {
    lastTempRead = millis();
    uint8_t fault = thermo.readFault();
    if (fault) {
      thermo.clearFault();
    } else {
      currentTemp = thermo.temperature(RNOMINAL, RREF);
    }
  }

  // --- 3. TÍNH TOÁN CÔNG SUẤT VÀ ĐIỀU KHIỂN QUẠT ---
  if (heaterEnable) {
    digitalWrite(PIN_QUAT_1, HIGH);
    digitalWrite(PIN_QUAT_2, HIGH);
    
    if (currentTemp < setTemp - 5.0) {
      delayTriac = 1000; 
    } 
    else if (currentTemp >= setTemp - 5.0 && currentTemp < setTemp) {
      delayTriac = 5000; 
    } 
    else {
      delayTriac = 9000; 
    }
  } else {
    digitalWrite(PIN_QUAT_1, LOW);
    digitalWrite(PIN_QUAT_2, LOW);
    delayTriac = 10000; 
  }

  // --- 4. KÍCH MỞ TRIAC ĐỒNG BỘ PHA ---
  if (zeroCrossed) {
    zeroCrossed = false;
    if (delayTriac < 9500) { 
      delayMicroseconds(delayTriac);
      digitalWrite(PIN_SOI_DOT, HIGH);
      delayMicroseconds(50); 
      digitalWrite(PIN_SOI_DOT, LOW);
    } else {
      digitalWrite(PIN_SOI_DOT, LOW); 
    }
  }

  // --- 5. HIỂN THỊ LCD ---
  if (millis() - lastLCDUpdate > 300) {
    lastLCDUpdate = millis();
    
    // Dòng 1: Nhiệt độ và Trạng thái đếm ngược
    lcd.setCursor(0, 0);
    lcd.print("T:"); lcd.print(currentTemp, 1); lcd.print("C ");
    
    if (heaterEnable) {
      int m = remainTimeSec / 60;
      int s = remainTimeSec % 60;
      if (m < 10) lcd.print("0"); lcd.print(m); lcd.print(":");
      if (s < 10) lcd.print("0"); lcd.print(s); lcd.print(" ");
    } else {
      lcd.print("OFF     ");
    }
    
    // Dòng 2: Chế độ cài đặt và Công suất
    lcd.setCursor(0, 1);
    if (settingTimeMode) {
      lcd.print("TM:"); lcd.print(setTimeMin); lcd.print("m  ");
    } else {
      lcd.print("S:"); lcd.print(setTemp, 1); lcd.print("C ");
    }
    
    lcd.setCursor(10, 1);
    if (!heaterEnable) lcd.print("PWR:0%");
    else if (delayTriac == 1000) lcd.print("PWR:MX");
    else if (delayTriac == 5000) lcd.print("PWR:50");
    else lcd.print("PWR:MN");
  }
}