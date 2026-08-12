# 🌀 TỦ SẤY THÔNG MINH DUAL ESP32 (PID TEMPERATURE CONTROL & WEB DASHBOARD)

Dự án Tủ Sấy Thông Minh sử dụng vi điều khiển kép **ESP32 (Dual ESP32 Master-Slave via I2C)**, tích hợp thuật toán **điều khiển nhiệt độ PID mượt mà**, giao diện **Web Dashboard 192.168.4.1 tương thích 100% với thiết bị Android đời cũ** và bộ lọc chống nhiễu cảm biến DS18B20 chuyên dụng.

---

## 📌 1. KIẾN TRÚC PHẦN CỨNG & PHÂN CÔNG VI ĐIỀU KHIỂN

Hệ thống tách biệt vai trò để tối ưu hiệu năng và độ ổn định thực tế:

### ⚙️ **ESP1 (Khối Điều Khiển Công Suất - I2C Slave `0x08`)**
* **Nhiệm vụ**: Đọc cảm biến nhiệt độ, tính toán PID, kích mở Triac đồng bộ pha AC Zero-Cross, quản lý quạt, còi và các nút bấm vật lý.
* **Sơ đồ chân (Pinout)**:
  * `GPIO 4 (D4)`: Dây Data cảm biến nhiệt độ DS18B20 (kèm trở kéo lên 4.7kΩ nối 3.3V).
  * `GPIO 26 (D26)`: Tín hiệu kích mở Triac BTA16 / MOC3020 / Đèn băm xung LED1.
  * `GPIO 27 (D27)`: Tín hiệu ngắt đồng bộ pha AC Zero-Cross (từ PC817).
  * `GPIO 14 (D14)`: Điều khiển Relay Quạt sấy.
  * `GPIO 15 (D15)`: Điều khiển Còi báo Buzzer.
  * `GPIO 33 (D33)`: Nút bấm UP1 (Tăng nhiệt độ).
  * `GPIO 32 (D32)`: Nút bấm DOWN1 (Giảm nhiệt độ / Giữ cả 2 nút >1.5s để Bật/Tắt sấy).
  * `GPIO 21 (SDA) & GPIO 22 (SCL)`: Kết nối I2C Slave tới ESP2.

### 🌐 **ESP2 (Khối Giao Diện Web Dashboard - I2C Master)**
* **Nhiệm vụ**: Phát WiFi Access Point (`Tu_Say_Dashboard`), chạy Web Server REST API và cung cấp giao diện Web điều khiển cảm ứng.
* **Sơ đồ chân (Pinout)**:
  * `GPIO 13 (SDA) & GPIO 12 (SCL)`: Kết nối I2C Master tới ESP1.
  * WiFi SoftAP: `Tu_Say_Dashboard` (Mật khẩu: `12345678`).
  * Địa chỉ IP Web Dashboard: `http://192.168.4.1`.

---

## ⚡ 2. THUẬT TOÁN PID & CHẾ ĐỘ SẤY DỊU NHẸ

* **Thuật toán PID mượt mà**: Tự động tính toán công suất sấy liên tục ($5\% \rightarrow 40\%$) dựa trên độ lệch nhiệt độ thực tế và ngưỡng cài đặt ($K_p=3.0, K_i=0.03, K_d=2.5$).
* **Giới hạn công suất tối đa (Max Power Limit)**: Cho phép cài đặt giới hạn công suất sấy trên Web UI (`20%`, `40% Dịu Nhẹ`, `60% Vừa`, `100% Tối Đa`) giúp tủ sấy tỏa nhiệt êm ái, tránh nóng gắt.
* **Bộ lọc chống nhiễu 4-Read Glitch Filter**: Khóa trực tiếp địa chỉ ROM 64-bit (`DeviceAddress`) của cảm biến DS18B20 và bắt buộc hở dây >3.2 giây mới báo lỗi, triệt tiêu 100% lỗi giả `-127°C`.

---

## 📱 3. HƯỚNG DẪN BIẾN ĐIỆN THOẠI / MÀN HÌNH ANDROID ĐỜI CỦ THÀNH MÀN HÌNH ĐIỀU KHIỂN CẢM ỨNG (24/7)

Giao diện Web Dashboard trên ESP2 đã được thiết kế lại **100% bằng chuẩn JavaScript ES5 cổ điển (XMLHttpRequest/XHR)**, không sử dụng `fetch()` hay cú pháp modern JS, đảm bảo tương thích mượt mà 100% trên các dòng máy Android đời cũ (Android 4.4 KitKat, Android 5.0 Lollipop, Android 6.0, Stock Browser, UC Browser,...).

### 🚀 **Các bước kết nối & cài đặt làm màn hình tủ sấy**:

1. **Cấp nguồn cho Tủ Sấy**: Bật nguồn hệ thống tủ sấy (ESP1 và ESP2 khởi động).
2. **Kết nối WiFi trên Android cũ**:
   * Mở phần Cài đặt WiFi trên điện thoại Android cũ.
   * Chọn WiFi: `Tu_Say_Dashboard`
   * Nhập mật khẩu: `12345678`
3. **Mở giao diện điều khiển**:
   * Mở bất kỳ trình duyệt nào trên điện thoại (Chrome, Browser mặc định, Opera, UC Browser).
   * Nhập địa chỉ: `192.168.4.1` (hoặc `http://192.168.4.1`).
   * Giao diện điều khiển cảm ứng tủ sấy sẽ hiện lên ngay lập tức!

### 💡 **Mẹo biến điện thoại Android cũ thành Màn Hình Cố Định Chuyên Nghiệp (Kiosk Mode)**:
* **Cách 1 (Dùng Trình duyệt Chrome)**: Bấm vào dấu `3 chấm` ở góc phải trình duyệt ➔ Chọn **"Thêm vào Màn hình chính" (Add to Home Screen)**. Một biểu tượng icon Tủ Sấy sẽ xuất hiện ngoài màn hình chính, mở lên sẽ hiển thị full màn hình mượt mà như app native!
* **Cách 2 (Khóa màn hình luôn sáng - Keep Screen Awake)**:
  * Tải app miễn phí **Fully Kiosk Browser** hoặc **Keep Screen On** trên CH Play hoặc từ file APK cho Android cũ.
  * Cài đặt tự động mở trang `http://192.168.4.1` khi bật máy và giữ màn hình luôn sáng.
* **Cố định vào mặt tủ sấy**: Cắm cáp sạc 5V cố định cho điện thoại Android cũ ➔ Bạn đã có một màn hình cảm ứng điều khiển tủ sấy sang trọng, tiết kiệm chi phí!

---

## 📂 4. CẤU TRÚC THƯ MỤC THƯ VIỆN & FIRMWARE

```
tu_say+man_hinh/
├── firmware/
│   ├── ESP1_Control/
│   │   └── ESP1_Control.ino    # Firmware ESP1 (Control Unit - Slave 0x08)
│   ├── ESP2_Dashboard/
│   │   └── ESP2_Dashboard.ino  # Firmware ESP2 (Dashboard Unit - Master 192.168.4.1)
│   └── Test_DS18B20/
│       └── Test_DS18B20.ino    # Sketch kiểm tra độc lập cảm biến DS18B20
└── README.md
```

---

## 🛠️ 5. HƯỚNG DẪN NẠP FIRMWARE BẰNG ARDUINO IDE

1. **Cài đặt Thư viện cần thiết**:
   * `OneWire` (by Paul Stoffregen)
   * `DallasTemperature` (by Miles Burton)
2. **Cấu hình Bo mạch trong Arduino IDE**:
   * Board: `ESP32 Dev Module`
   * Upload Speed: `921600`
   * CPU Frequency: `240MHz (WiFi/BT)`
   * Flash Frequency: `80MHz`
3. **Nạp Firmware**:
   * Nạp `ESP1_Control.ino` vào bo mạch **ESP1 (Khối Công suất)**.
   * Nạp `ESP2_Dashboard.ino` vào bo mạch **ESP2 (Khối Màn hình WiFi)**.

---
*Tác giả: Trần Đạt (trandat09062003)*
