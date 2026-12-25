"""Phase 3: trace a diode I-V curve, save to CSV, compare diodes.

    python python/phase3_iv_logger.py --label 1N4007
    python python/phase3_iv_logger.py --compare "data/phase3_*.csv"
"""

import argparse
import csv
import glob
import time
from datetime import datetime
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
import serial

from config import find_port


def run_sweep(port: str, baud: int) -> list[tuple[int, float, float, float]]:
    rows = []

    with serial.Serial(port, baud, timeout=3) as ser:
        time.sleep(2)  # opening the port resets the ESP32
        ser.reset_input_buffer()

        ser.write(b"s\n")

        in_sweep = False
        while True:
            raw = ser.readline()
            if not raw:
                raise TimeoutError("No data from the ESP32. Is the Phase 3 firmware flashed?")

            line = raw.decode(errors="replace").strip()

            if line == "# SWEEP_START":
                in_sweep = True
                continue
            if line == "# SWEEP_END":
                break
            if not in_sweep or line.startswith("code"):
                continue

            code, v_top, v_diode, i_ma = line.split(",")
            rows.append((int(code), float(v_top), float(v_diode), float(i_ma)))

    return rows


def save_csv(rows, out_dir: Path, label: str) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    path = out_dir / f"phase3_{label}_{stamp}.csv"

    with open(path, "w", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["code", "v_top", "v_diode", "i_ma"])
        writer.writerows(rows)

    return path


def load_csv(path: Path):
    data = np.genfromtxt(path, delimiter=",", skip_header=1)
    return data[:, 2], data[:, 3]  # v_diode, i_ma


def label_from_path(path: Path) -> str:
    # "phase3_red_LED_20261223_101500.csv" -> "red_LED"
    parts = path.stem.split("_")
    return "_".join(parts[1:-2]) if len(parts) > 3 else path.stem


def turn_on_voltage(v, i, threshold_ma=0.1):
    """Diode voltage where the current first reaches threshold_ma, or None."""
    above = np.nonzero(i >= threshold_ma)[0]
    return v[above[0]] if above.size else None


# Match each curve to the part it came from. Unknown labels get matplotlib's default.
COLORS = {
    "1N4007": "black",
    "1N5819": "darkorange",
    "red_LED": "red",
    "green_LED": "green",
    "blue_LED": "blue",
}


def plot_curves(curves, title: str):
    fig, ax = plt.subplots(figsize=(8, 5))

    for label, (v, i) in curves.items():
        ax.plot(v, i, "o-", markersize=2, label=label, color=COLORS.get(label))
        von = turn_on_voltage(v, i)
        von_text = f"{von:.3f} V" if von is not None else "not reached"
        print(f"{label:>12}: turn-on (0.1 mA) = {von_text}, max current = {i.max():.3f} mA")

    ax.set_xlabel("Diode voltage (V)")
    ax.set_ylabel("Diode current (mA)")
    ax.set_title(title)
    ax.grid(True)
    ax.legend()

    fig.tight_layout()
    plt.show()


def main():
    parser = argparse.ArgumentParser(description="Phase 3 diode I-V tracer")
    parser.add_argument("--port", help="e.g. COM4; leave out to auto-detect")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--out", type=Path, default=Path("data"))
    parser.add_argument("--label", default="diode", help="name for this diode, e.g. 1N4007 or red_LED")
    parser.add_argument("--compare", help='glob of saved CSVs to overlay, e.g. "data/phase3_*.csv"')
    args = parser.parse_args()

    if args.compare:
        # Windows shells don't expand globs
        paths = sorted(Path(p) for p in glob.glob(args.compare))
        if not paths:
            raise SystemExit(f"No files match {args.compare}")
        curves = {label_from_path(p): load_csv(p) for p in paths}
        plot_curves(curves, "Diode I-V curves")
        return

    rows = run_sweep(args.port or find_port(), args.baud)
    path = save_csv(rows, args.out, args.label)
    print(f"Saved {path}")
    plot_curves({args.label: load_csv(path)}, f"I-V curve: {args.label} ({path.name})")


if __name__ == "__main__":
    main()
