"""Shared serial port setting. PORT = None auto-detects the ESP32."""

from serial.tools import list_ports

PORT = None

CP210X_VID = 0x10C4  # Silicon Labs (CP2102 on the devkit)


def find_port() -> str:
    if PORT:
        return PORT

    for p in list_ports.comports():
        if p.vid == CP210X_VID:
            return p.device

    raise SystemExit("ESP32 not found. Is it plugged in? Or set PORT in python/config.py.")
