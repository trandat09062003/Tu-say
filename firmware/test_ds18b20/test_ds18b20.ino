/*
 * =================================================================================
 * CODE TEST DS18B20 BẰNG THƯ VIỆN CHÍNH THỨC DALLASTEMPERATURE & ONEWIRE
 * (Đã tự động tải thư viện vào C:\arduino-library)
 * =================================================================================
 */

#include <OneWire.h>
#include <DallasTemperature.h>

#define ONE_WIRE_BUS 4

OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println(F("\n=================================================="));
  Serial.println(F(" TEST DS18B20 CHUẨN THƯ VIỆN DALLASTEMPERATURE"));
  Serial.println(F("=================================================="));
  
  sensors.begin();
  int count = sensors.getDeviceCount();
  Serial.printf("Số lượng cảm biến tìm thấy trên GPIO %d: %d thiết bị\n", ONE_WIRE_BUS, count);

  if (count == 0) {
    Serial.println(F("🔴 Thư viện chưa thấy cảm biến nào! Vui lòng kiểm tra lại trở 4.7kΩ và dây cắm."));
  } else {
    DeviceAddress addr;
    if (sensors.getAddress(addr, 0)) {
      Serial.print(F("🟢 Mã ROM Address 64-bit: "));
      for (uint8_t i = 0; i < 8; i++) {
        if (addr[i] < 16) Serial.print("0");
        Serial.print(addr[i], HEX);
        Serial.print(" ");
      }
      Serial.println();
    }
  }
  Serial.println(F("==================================================\n"));
}

void loop() {
  sensors.requestTemperatures();
  float tempC = sensors.getTempCByIndex(0);
  
  if (tempC == DEVICE_DISCONNECTED_C) {
    Serial.println(F("🔴 LỖI: DEVICE_DISCONNECTED_C (-127.00 °C) - Mất kết nối!"));
  } else {
    Serial.printf("🎉 NHIỆT ĐỘ ĐỌC TỪ THƯ VIỆN: %.2f °C\n", tempC);
  }
  
  delay(1500);
}
