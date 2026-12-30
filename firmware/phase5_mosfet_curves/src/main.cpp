// Phase 5: N-channel MOSFET transfer and output curves at 3.3 V.
// Drain: DAC A (bus 1) -> R_D 1k -> drain.  A0 = DAC A side, A1 = drain.
// Gate:  DAC B (bus 2) -> R_G 100k -> gate. A2 = DAC B side, A3 = gate.
// Source -> GND.  Id = (A0 - A1) / R_D,  Vds = A1,  Vgs = A3.
// Gate current is ~0, so R_G only protects the gate; Vgs is read straight off A3.
// Commands: t [Vds]        transfer sweep (Id vs Vgs, Vds held constant)
//           o [V V ...]    output family (Id vs Vds at each Vgs)
//           g <V>          set Vgs     d <V>  set drain DAC
//           r              read        h      help

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_MCP4725.h>
#include <Adafruit_ADS1X15.h>

const float DAC_SUPPLY_V = 3.32;  // measured 3V3 rail
const uint16_t DAC_MAX_CODE = 4095;
const float DAC_LSB_V = DAC_SUPPLY_V / (DAC_MAX_CODE + 1);

const float R_D_OHMS = 1000.0;  // 0.1% sense resistor

const uint8_t DAC_ADDR = 0x60;  // both DACs, separate buses
const uint8_t ADC_ADDR = 0x48;

const int BUS2_SDA = 32;
const int BUS2_SCL = 33;

const uint16_t GATE_STEP = 16;   // transfer sweep, ~13 mV per step
const uint16_t DRAIN_STEP = 64;  // output sweep, 65 points per curve
const uint16_t SETTLE_MS = 10;
const uint8_t SAMPLES = 4;

const float DEFAULT_VDS = 1.0;
const float DEFAULT_VGS[] = {2.0, 2.1, 2.2, 2.3, 2.4};
const uint8_t MAX_CURVES = 10;

Adafruit_MCP4725 dacD;  // drain
Adafruit_MCP4725 dacG;  // gate
Adafruit_ADS1115 adc;

uint16_t codeD = 0;
uint16_t codeG = 0;

float readVolts(uint8_t channel) {
  float sum = 0;
  for (uint8_t i = 0; i < SAMPLES; i++) {
    sum += adc.computeVolts(adc.readADC_SingleEnded(channel));
  }
  return sum / SAMPLES;
}

struct Point {
  float vds;
  float vgs;
  float idMilliA;
};

Point measure() {
  float vTop = readVolts(0);

  Point p;
  p.vds = readVolts(1);
  p.vgs = readVolts(3);
  p.idMilliA = max(0.0f, (vTop - p.vds) / R_D_OHMS * 1000.0f);
  return p;
}

void setDrain(uint16_t code) {
  codeD = min(code, DAC_MAX_CODE);
  dacD.setVoltage(codeD, false);  // don't write EEPROM
  delay(SETTLE_MS);
}

void setGate(uint16_t code) {
  codeG = min(code, DAC_MAX_CODE);
  dacG.setVoltage(codeG, false);
  delay(SETTLE_MS);
}

uint16_t voltsToCode(float v) {
  return (uint16_t)constrain(lround(v / DAC_LSB_V), 0, (long)DAC_MAX_CODE);
}

// The gate node sits a little below DAC B (ADC input loading through R_G), so trim to the measured Vgs.
bool setGateVolts(float target) {
  int32_t code = voltsToCode(target);
  for (uint8_t i = 0; i < 10; i++) {
    code = constrain(code, 0, (int32_t)DAC_MAX_CODE);
    setGate((uint16_t)code);
    float err = target - readVolts(3);
    if (fabs(err) < 0.002) return true;
    code += (int32_t)lround(err / DAC_LSB_V);
    if (code > (int32_t)DAC_MAX_CODE && err > 0) return false;
  }
  return true;
}

// Nudge DAC A so the drain sits at the target. Returns false once DAC A is maxed
// and Vds still can't get there (current limit of R_D reached).
bool holdVds(float target) {
  int32_t code = codeD;
  for (uint8_t i = 0; i < 8; i++) {
    float err = target - readVolts(1);
    if (fabs(err) < 0.005) return true;
    code += (int32_t)lround(err / DAC_LSB_V);
    if (code > (int32_t)DAC_MAX_CODE) {
      setDrain(DAC_MAX_CODE);
      return false;
    }
    setDrain((uint16_t)max(code, (int32_t)0));
  }
  return true;
}

void printPoint(const Point &p) {
  Serial.print(F("Vgs="));
  Serial.print(p.vgs, 4);
  Serial.print(F(" V  Vds="));
  Serial.print(p.vds, 4);
  Serial.print(F(" V  Id="));
  Serial.print(p.idMilliA, 4);
  Serial.println(F(" mA"));
}

void printHelp() {
  Serial.println(F("Commands: t [Vds] = transfer sweep | o [Vgs ...] = output family | g <V> = set Vgs | "
                   "d <V> = set drain DAC | r = read | h = help"));
}

void runTransfer(float vdsTarget) {
  Serial.println(F("# TRANSFER_START"));
  Serial.println(F("vds_target,code,vgs,vds,id_ma"));

  setGate(0);
  setDrain(voltsToCode(vdsTarget));

  for (uint32_t code = 0; code <= DAC_MAX_CODE + GATE_STEP; code += GATE_STEP) {
    uint16_t c = (uint16_t)min(code, (uint32_t)DAC_MAX_CODE);
    setGate(c);
    bool held = holdVds(vdsTarget);
    Point p = measure();

    Serial.print(vdsTarget, 3);
    Serial.print(',');
    Serial.print(c);
    Serial.print(',');
    Serial.print(p.vgs, 4);
    Serial.print(',');
    Serial.print(p.vds, 4);
    Serial.print(',');
    Serial.println(p.idMilliA, 4);

    if (!held) {
      Serial.println(F("# NOTE drain current limit reached, stopping"));
      break;
    }
    if (c == DAC_MAX_CODE) break;
  }

  setDrain(0);
  setGate(0);
  Serial.println(F("# TRANSFER_END"));
}

void runOutput(const float *vgsList, uint8_t count) {
  Serial.println(F("# FAMILY_START"));
  Serial.println(F("vgs_target,code,vds,id_ma,vgs"));

  for (uint8_t k = 0; k < count; k++) {
    setDrain(DAC_MAX_CODE);
    if (!setGateVolts(vgsList[k])) {
      Serial.print(F("# WARN could not reach Vgs = "));
      Serial.print(vgsList[k], 3);
      Serial.println(F(" V, skipping"));
      continue;
    }

    for (uint32_t code = 0; code <= DAC_MAX_CODE + DRAIN_STEP; code += DRAIN_STEP) {
      uint16_t c = (uint16_t)min(code, (uint32_t)DAC_MAX_CODE);
      setDrain(c);
      Point p = measure();

      Serial.print(vgsList[k], 3);
      Serial.print(',');
      Serial.print(c);
      Serial.print(',');
      Serial.print(p.vds, 4);
      Serial.print(',');
      Serial.print(p.idMilliA, 4);
      Serial.print(',');
      Serial.println(p.vgs, 4);

      if (c == DAC_MAX_CODE) break;
    }
  }

  setDrain(0);
  setGate(0);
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

  if (!dacD.begin(DAC_ADDR, &Wire)) halt(F("DAC A (drain) not found on bus 1."));
  if (!dacG.begin(DAC_ADDR, &Wire1)) halt(F("DAC B (gate) not found on bus 2 (GPIO32/33)."));
  if (!adc.begin(ADC_ADDR)) halt(F("ADS1115 not found at 0x48. Check ADDR is tied to GND."));

  adc.setGain(GAIN_ONE);  // +/-4.096 V

  setDrain(0);
  setGate(0);

  Serial.println(F("Phase 5 MOSFET curve tracer ready."));
  printHelp();
}

uint8_t parseList(String rest, float *out) {
  uint8_t n = 0;
  rest.trim();
  while (rest.length() > 0 && n < MAX_CURVES) {
    int space = rest.indexOf(' ');
    String tok = space < 0 ? rest : rest.substring(0, space);
    rest = space < 0 ? String("") : rest.substring(space + 1);
    rest.trim();
    if (tok.toFloat() > 0) out[n++] = tok.toFloat();
  }
  return n;
}

void handleCommand(String line) {
  line.trim();
  if (line.length() == 0) return;

  char cmd = line.charAt(0);
  String rest = line.substring(1);
  rest.trim();

  switch (cmd) {
    case 't':
      runTransfer(rest.length() > 0 ? rest.toFloat() : DEFAULT_VDS);
      break;
    case 'o': {
      float list[MAX_CURVES];
      uint8_t n = parseList(rest, list);
      if (n == 0) runOutput(DEFAULT_VGS, sizeof(DEFAULT_VGS) / sizeof(float));
      else runOutput(list, n);
      break;
    }
    case 'g':
      if (!setGateVolts(rest.toFloat())) Serial.println(F("Couldn't reach that Vgs (DAC B maxed)."));
      printPoint(measure());
      break;
    case 'd':
      setDrain(voltsToCode(rest.toFloat()));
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
