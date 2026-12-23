// Phase 3: diode I-V tracer.
// DAC -> 1k sense resistor -> diode -> GND. ADS1115 A0 = DAC side, A1 = diode anode.
// I = (A0 - A1) / R_SENSE, V = A1.
// Commands: s (sweep), v <volts>, r (read), h (help)

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_MCP4725.h>
#include <Adafruit_ADS1X15.h>

const float DAC_SUPPLY_V = 3.32;  // measured 3V3 rail
const uint16_t DAC_MAX_CODE = 4095;

const float R_SENSE_OHMS = 1000.0;  // 0.1%, limits current to ~3.3 mA

const uint8_t DAC_ADDR = 0x60;
const uint8_t ADC_ADDR = 0x48;

const uint16_t SWEEP_STEP = 32;  // 129 points, finer to resolve the knee
const uint16_t SETTLE_MS = 10;
const uint8_t SAMPLES = 4;  // averaged per channel

Adafruit_MCP4725 dac;
Adafruit_ADS1115 adc;

uint16_t currentCode = 0;

uint16_t voltsToCode(float volts) {
  float code = volts / DAC_SUPPLY_V * (DAC_MAX_CODE + 1);
  if (code < 0) code = 0;
  if (code > DAC_MAX_CODE) code = DAC_MAX_CODE;
  return (uint16_t)code;
}

float readVolts(uint8_t channel) {
  float sum = 0;
  for (uint8_t i = 0; i < SAMPLES; i++) {
    sum += adc.computeVolts(adc.readADC_SingleEnded(channel));
  }
  return sum / SAMPLES;
}

struct Point {
  float vTop;
  float vDiode;
  float iMilliA;
};

Point measure() {
  Point p;
  p.vTop = readVolts(0);
  p.vDiode = readVolts(1);
  float amps = (p.vTop - p.vDiode) / R_SENSE_OHMS;
  if (amps < 0) amps = 0;  // noise near 0 V
  p.iMilliA = amps * 1000.0;
  return p;
}

void setCode(uint16_t code) {
  dac.setVoltage(code, false);  // don't write EEPROM
  currentCode = code;
  delay(SETTLE_MS);
}

void printHelp() {
  Serial.println(F("Commands: s = sweep | v <V> = set DAC and measure | r = measure | h = help"));
}

void printPoint(const Point &p) {
  Serial.print(F("DAC code="));
  Serial.print(currentCode);
  Serial.print(F("  top="));
  Serial.print(p.vTop, 4);
  Serial.print(F(" V  diode="));
  Serial.print(p.vDiode, 4);
  Serial.print(F(" V  current="));
  Serial.print(p.iMilliA, 4);
  Serial.println(F(" mA"));
}

void runSweep() {
  Serial.println(F("# SWEEP_START"));
  Serial.println(F("code,v_top,v_diode,i_ma"));

  for (uint32_t code = 0; code <= DAC_MAX_CODE + SWEEP_STEP; code += SWEEP_STEP) {
    uint16_t c = (uint16_t)min(code, (uint32_t)DAC_MAX_CODE);
    setCode(c);
    Point p = measure();

    Serial.print(c);
    Serial.print(',');
    Serial.print(p.vTop, 4);
    Serial.print(',');
    Serial.print(p.vDiode, 4);
    Serial.print(',');
    Serial.println(p.iMilliA, 4);

    if (c == DAC_MAX_CODE) break;
  }

  setCode(0);
  Serial.println(F("# SWEEP_END"));
}

void halt(const __FlashStringHelper *msg) {
  Serial.println(msg);
  while (true) delay(1000);
}

void setup() {
  Serial.begin(115200);
  delay(500);

  Wire.begin();

  if (!dac.begin(DAC_ADDR)) halt(F("DAC not found at 0x60. Check SDA/SCL/power."));
  if (!adc.begin(ADC_ADDR)) halt(F("ADS1115 not found at 0x48. Check ADDR is tied to GND."));

  adc.setGain(GAIN_ONE);  // +/-4.096 V

  setCode(0);

  Serial.println(F("Phase 3 diode I-V tracer ready."));
  printHelp();
}

void handleCommand(String line) {
  line.trim();
  if (line.length() == 0) return;

  char cmd = line.charAt(0);
  float arg = line.substring(1).toFloat();

  switch (cmd) {
    case 's': runSweep(); break;
    case 'v': setCode(voltsToCode(arg)); printPoint(measure()); break;
    case 'r': printPoint(measure()); break;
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
