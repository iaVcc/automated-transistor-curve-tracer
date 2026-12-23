// Phase 1: read a potentiometer on GPIO34 and stream "raw,volts" over serial.

#include <Arduino.h>

const int POT_PIN = 34;  // ADC1 (ADC2 is unavailable while WiFi is on)

void setup() {
  Serial.begin(9600);
  pinMode(POT_PIN, INPUT);
}

void loop() {
  int rawValue = analogRead(POT_PIN);
  float voltage = analogReadMilliVolts(POT_PIN) / 1000.0;  // factory-calibrated

  Serial.print(rawValue);
  Serial.print(",");
  Serial.println(voltage, 3);

  delay(200);
}
