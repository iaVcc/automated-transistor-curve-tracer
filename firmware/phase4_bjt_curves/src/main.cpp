// Phase 4 (stage 1): BJT output curves at 3.3 V.
// Collector: DAC A (bus 1) -> R_C 1k -> collector.  A0 = DAC A side, A1 = collector.
// Base:      DAC B (bus 2) -> R_B 100k -> base.     A2 = DAC B side, A3 = base.
// Emitter -> GND.  Ic = (A0 - A1) / R_C,  Ib = (A2 - A3) / R_B,  Vce = A1,  Vbe = A3.
// Commands: s [uA uA ...] (family sweep), b <uA> (set base current), c <V> (set collector DAC),
//           r (read), h (help)

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_MCP4725.h>
#include <Adafruit_ADS1X15.h>

const float DAC_SUPPLY_V = 3.32;  // measured 3V3 rail
const uint16_t DAC_MAX_CODE = 4095;
const float DAC_LSB_V = DAC_SUPPLY_V / (DAC_MAX_CODE + 1);

const float R_C_OHMS = 1000.0;    // 0.1% sense resistor
const float R_B_OHMS = 99000.0; // measured

const uint8_t DAC_ADDR = 0x60;  // both DACs, separate buses
const uint8_t ADC_ADDR = 0x48;

const int BUS2_SDA = 32;
const int BUS2_SCL = 33;

const uint16_t SWEEP_STEP = 64;  // 65 points per curve
const uint16_t SETTLE_MS = 10;
const uint8_t SAMPLES = 4;

const float DEFAULT_IB_UA[] = {2, 4, 6, 8, 10};
const uint8_t MAX_CURVES = 10;

Adafruit_MCP4725 dacC;  // collector
Adafruit_MCP4725 dacB;  // base
Adafruit_ADS1115 adc;

uint16_t codeC = 0;
uint16_t codeB = 0;

float readVolts(uint8_t channel) {
  float sum = 0;
  for (uint8_t i = 0; i < SAMPLES; i++) {
    sum += adc.computeVolts(adc.readADC_SingleEnded(channel));
  }
  return sum / SAMPLES;
}

struct Point {
  float vce;
  float vbe;
  float icMilliA;
  float ibMicroA;
};

Point measure() {
  float vTopC = readVolts(0);
  float vTopB = readVolts(2);

  Point p;
  p.vce = readVolts(1);
  p.vbe = readVolts(3);
  p.icMilliA = max(0.0f, (vTopC - p.vce) / R_C_OHMS * 1000.0f);
  p.ibMicroA = max(0.0f, (vTopB - p.vbe) / R_B_OHMS * 1e6f);
  return p;
}

void setCollector(uint16_t code) {
  codeC = min(code, DAC_MAX_CODE);
  dacC.setVoltage(codeC, false);  // don't write EEPROM
  delay(SETTLE_MS);
}

void setBase(uint16_t code) {
  codeB = min(code, DAC_MAX_CODE);
  dacB.setVoltage(codeB, false);
  delay(SETTLE_MS);
}

// Vbe isn't known in advance, so nudge DAC B until the measured Ib hits the target.
// Done with the collector at full scale; Ib barely changes with Vce after that.
bool setBaseCurrent(float targetMicroA) {
  setCollector(DAC_MAX_CODE);

  float guessV = 0.65 + targetMicroA * 1e-6 * R_B_OHMS;
  int32_t code = (int32_t)(guessV / DAC_LSB_V);

  for (uint8_t i = 0; i < 15; i++) {
    code = constrain(code, 0, (int32_t)DAC_MAX_CODE);
    setBase((uint16_t)code);

    float errMicroA = targetMicroA - measure().ibMicroA;
    if (fabs(errMicroA) < 0.02 + 0.005 * targetMicroA) return true;

    code += (int32_t)lround(errMicroA * 1e-6 * R_B_OHMS / DAC_LSB_V);
    if (code > (int32_t)DAC_MAX_CODE && errMicroA > 0) return false;  // can't reach it
  }
  return true;  // close enough; actual Ib is logged anyway
}

void printHelp() {
  Serial.println(F("Commands: s [uA ...] = family sweep | b <uA> = set Ib | c <V> = set collector DAC | r = read | h = help"));
}

void printPoint(const Point &p) {
  Serial.print(F("Vce="));
  Serial.print(p.vce, 4);
  Serial.print(F(" V  Ic="));
  Serial.print(p.icMilliA, 4);
  Serial.print(F(" mA  Ib="));
  Serial.print(p.ibMicroA, 3);
  Serial.print(F(" uA  Vbe="));
  Serial.print(p.vbe, 4);
  Serial.print(F(" V  beta="));
  Serial.println(p.ibMicroA > 0.1 ? p.icMilliA * 1000.0 / p.ibMicroA : 0, 1);
}

void runFamily(const float *ibList, uint8_t count) {
  Serial.println(F("# FAMILY_START"));
  Serial.println(F("ib_target_ua,code,vce,ic_ma,ib_ua,vbe"));

  for (uint8_t k = 0; k < count; k++) {
    if (!setBaseCurrent(ibList[k])) {
      Serial.print(F("# WARN could not reach Ib = "));
      Serial.print(ibList[k], 2);
      Serial.println(F(" uA, skipping"));
      continue;
    }

    for (uint32_t code = 0; code <= DAC_MAX_CODE + SWEEP_STEP; code += SWEEP_STEP) {
      uint16_t c = (uint16_t)min(code, (uint32_t)DAC_MAX_CODE);
      setCollector(c);
      Point p = measure();

      Serial.print(ibList[k], 2);
      Serial.print(',');
      Serial.print(c);
      Serial.print(',');
      Serial.print(p.vce, 4);
      Serial.print(',');
      Serial.print(p.icMilliA, 4);
      Serial.print(',');
      Serial.print(p.ibMicroA, 3);
      Serial.print(',');
      Serial.println(p.vbe, 4);

      if (c == DAC_MAX_CODE) break;
    }
  }

  setCollector(0);
  setBase(0);
  Serial.println(F("# FAMILY_END"));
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

  if (!dacC.begin(DAC_ADDR, &Wire)) halt(F("DAC A (collector) not found on bus 1."));
  if (!dacB.begin(DAC_ADDR, &Wire1)) halt(F("DAC B (base) not found on bus 2 (GPIO32/33)."));
  if (!adc.begin(ADC_ADDR)) halt(F("ADS1115 not found at 0x48. Check ADDR is tied to GND."));

  adc.setGain(GAIN_ONE);  // +/-4.096 V

  setCollector(0);
  setBase(0);

  Serial.println(F("Phase 4 BJT curve tracer ready."));
  printHelp();
}

void handleCommand(String line) {
  line.trim();
  if (line.length() == 0) return;

  char cmd = line.charAt(0);
  String rest = line.substring(1);
  rest.trim();

  switch (cmd) {
    case 's': {
      float list[MAX_CURVES];
      uint8_t n = 0;
      while (rest.length() > 0 && n < MAX_CURVES) {
        int space = rest.indexOf(' ');
        String tok = space < 0 ? rest : rest.substring(0, space);
        rest = space < 0 ? String("") : rest.substring(space + 1);
        rest.trim();
        if (tok.toFloat() > 0) list[n++] = tok.toFloat();
      }
      if (n == 0) runFamily(DEFAULT_IB_UA, sizeof(DEFAULT_IB_UA) / sizeof(float));
      else runFamily(list, n);
      break;
    }
    case 'b':
      if (!setBaseCurrent(rest.toFloat())) Serial.println(F("Couldn't reach that Ib (DAC B maxed)."));
      printPoint(measure());
      break;
    case 'c':
      setCollector((uint16_t)constrain(rest.toFloat() / DAC_LSB_V, 0, DAC_MAX_CODE));
      printPoint(measure());
      break;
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
