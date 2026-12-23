// I2C scanner on SDA=21, SCL=22. Expect 0x48 (ADS1115) and 0x60 (MCP4725).

#include <Arduino.h>
#include <Wire.h>

void setup() {
  Serial.begin(115200);
  Wire.begin();
}

void loop() {
  Serial.println("Scanning...");
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {  // 0 = ACK
      Serial.printf("Found device at 0x%02X\n", addr);
    }
  }
  delay(2000);
}
