# Phase 1: print the ESP32's "raw,volts" serial stream.

import serial
import time
from config import find_port

PORT = find_port()
BAUD_RATE = 9600

def main():
    with serial.Serial(PORT, BAUD_RATE, timeout=1) as esp32:
        time.sleep(2)

        while True:
            # Ignore junk bytes from the ESP32 boot log.
            line = esp32.readline().decode("utf-8", errors="ignore").strip()

            if not line:
                continue

            try:
                raw_text, voltage_text = line.split(",")
                raw_value = int(raw_text)
                voltage = float(voltage_text)

                print(f"Raw: {raw_value}, Voltage: {voltage:.3f} V")

            except ValueError:
                print(f"Could not parse line: {line}")

if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("Stopped")
