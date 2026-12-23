// Phase 2: validate two MCP4725 DACs against an ADS1115 ADC.
// Bus 1 (SDA 21, SCL 22): ADS1115 @ 0x48, DAC A @ 0x60. DAC A OUT -> A0.
// Bus 2 (SDA 32, SCL 33): DAC B @ 0x60.                DAC B OUT -> A1.
// All modules on 3V3 so the I2C pull-ups stay ESP32-safe.
// Commands: s (sweep DAC A), a <volts>, b <volts>, r (read all), h (help)

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_MCP4725.h>
#include <Adafruit_ADS1X15.h>

const float DAC_SUPPLY_V = 3.32;  // measured 3V3 rail; DAC output scales with it
const uint16_t DAC_MAX_CODE = 4095;

const uint8_t DAC_A_ADDR = 0x60;
const uint8_t DAC_B_ADDR = 0x60;  // same address, separate bus
const uint8_t ADC_ADDR = 0x48;

const int BUS2_SDA = 32;  // no boot-strapping role
const int BUS2_SCL = 33;

const uint16_t SWEEP_STEP = 64;  // 65 points
const uint16_t SETTLE_MS = 5;

Adafruit_MCP4725 dacA;
Adafruit_MCP4725 dacB;
Adafruit_ADS1115 adc;

uint16_t voltsToCode(float volts) {
  float code = volts / DAC_SUPPLY_V * (DAC_MAX_CODE + 1);
  if (code < 0) code = 0;
  if (code > DAC_MAX_CODE) code = DAC_MAX_CODE;
  return (uint16_t)code;
}

float codeToVolts(uint16_t code) {
  return code * DAC_SUPPLY_V / (DAC_MAX_CODE + 1);
}

float readVolts(uint8_t channel) {
  int16_t counts = adc.readADC_SingleEnded(channel);
  return adc.computeVolts(counts);
}

void printHelp() {
  Serial.println(F("Commands: s = sweep DAC A | a <V> = set DAC A | b <V> = set DAC B | r = read ADC | h = help"));
}

void runSweep() {
  Serial.println(F("# SWEEP_START"));
  Serial.println(F("code,set_v,measured_v"));

  // Extra iteration lands the last point exactly on 4095.
  for (uint32_t code = 0; code <= DAC_MAX_CODE + SWEEP_STEP; code += SWEEP_STEP) {
    uint16_t c = (uint16_t)min(code, (uint32_t)DAC_MAX_CODE);

    dacA.setVoltage(c, false);  // don't write EEPROM
    delay(SETTLE_MS);

    float measured = readVolts(0);

    Serial.print(c);
    Serial.print(',');
    Serial.print(codeToVolts(c), 4);
    Serial.print(',');
    Serial.println(measured, 4);

    if (c == DAC_MAX_CODE) break;
  }

  dacA.setVoltage(0, false);
  Serial.println(F("# SWEEP_END"));
}

void setAndHold(Adafruit_MCP4725 &dac, uint8_t adcChannel, float volts, char name) {
  uint16_t code = voltsToCode(volts);
  dac.setVoltage(code, false);
  delay(SETTLE_MS);

  Serial.print(F("DAC "));
  Serial.print(name);
  Serial.print(F(" code="));
  Serial.print(code);
  Serial.print(F(" set="));
  Serial.print(codeToVolts(code), 4);
  Serial.print(F(" V  ADC reads="));
  Serial.print(readVolts(adcChannel), 4);
  Serial.println(F(" V  (now check with your multimeter)"));
}

void readAll() {
  for (uint8_t ch = 0; ch < 4; ch++) {
    Serial.print(F("A"));
    Serial.print(ch);
    Serial.print(F("="));
    Serial.print(readVolts(ch), 4);
    Serial.print(ch < 3 ? F(" V  ") : F(" V\n"));
  }
}

void halt(const __FlashStringHelper *msg) {
  Serial.println(msg);
  while (true) delay(1000);
}

void setup() {
  Serial.begin(115200);
  delay(500);

  Wire.begin();
  Wire1.begin(BUS2_SDA, BUS2_SCL);

  if (!dacA.begin(DAC_A_ADDR)) halt(F("DAC A not found at 0x60. Check SDA/SCL/power."));
  if (!dacB.begin(DAC_B_ADDR, &Wire1)) halt(F("DAC B not found on bus 2. Check GPIO32 (SDA) / GPIO33 (SCL)."));
  if (!adc.begin(ADC_ADDR)) halt(F("ADS1115 not found at 0x48. Check ADDR is tied to GND."));

  adc.setGain(GAIN_ONE);  // +/-4.096 V

  dacA.setVoltage(0, false);
  dacB.setVoltage(0, false);

  Serial.println(F("Phase 2 DAC/ADC test ready."));
  printHelp();
}

void handleCommand(String line) {
  line.trim();
  if (line.length() == 0) return;

  char cmd = line.charAt(0);
  float arg = line.substring(1).toFloat();

  switch (cmd) {
    case 's': runSweep(); break;
    case 'a': setAndHold(dacA, 0, arg, 'A'); break;
    case 'b': setAndHold(dacB, 1, arg, 'B'); break;
    case 'r': readAll(); break;
    case 'h': printHelp(); break;
    default:
      Serial.print(F("Unknown command: "));
      Serial.println(line);
      printHelp();
  }
}

void loop() {
  // Buffer input until Enter so multi-character commands arrive whole.
  static String buffer;

  while (Serial.available()) {
    char ch = Serial.read();

    if (ch == '\r' || ch == '\n') {
      if (buffer.length() > 0) {
        Serial.println();
        handleCommand(buffer);
        buffer = "";
      }
    } else if (ch == '\b' || ch == 127) {
      if (buffer.length() > 0) {
        buffer.remove(buffer.length() - 1);
        Serial.print(F("\b \b"));
      }
    } else {
      buffer += ch;
      Serial.print(ch);
    }
  }
}
