"""Phase 4: trace BJT output curves (Ic vs Vce at several base currents).

    python python/phase4_bjt_logger.py --label 2N3904
    python python/phase4_bjt_logger.py --label 2N3904 --ib 1 2 3 4 5
    python python/phase4_bjt_logger.py --compare "data/phase4_*.csv"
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

COLUMNS = ["ib_target_ua", "code", "vce", "ic_ma", "ib_ua", "vbe"]


def run_family(port: str, baud: int, ib_list) -> list[list[float]]:
    rows = []
    cmd = "s" + "".join(f" {ib:g}" for ib in ib_list) + "\n"

    with serial.Serial(port, baud, timeout=5) as ser:
        time.sleep(2)  # opening the port resets the ESP32
        ser.reset_input_buffer()
        ser.write(cmd.encode())

        in_sweep = False
        while True:
            raw = ser.readline()
            if not raw:
                raise TimeoutError("No data from the ESP32. Is the Phase 4 firmware flashed?")

            line = raw.decode(errors="replace").strip()

            if line == "# FAMILY_START":
                in_sweep = True
                continue
            if line == "# FAMILY_END":
                break
            if line.startswith("# WARN"):
                print(line[2:])
                continue
            if not in_sweep or line.startswith("ib_target"):
                continue

            rows.append([float(x) for x in line.split(",")])

    return rows


def save_csv(rows, out_dir: Path, label: str) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    path = out_dir / f"phase4_{label}_{stamp}.csv"

    with open(path, "w", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(COLUMNS)
        writer.writerows(rows)

    return path


def load_csv(path: Path) -> np.ndarray:
    return np.genfromtxt(path, delimiter=",", names=True)


def label_from_path(path: Path) -> str:
    # "phase4_2N3904_20261224_101500.csv" -> "2N3904"
    parts = path.stem.split("_")
    return "_".join(parts[1:-2]) if len(parts) > 3 else path.stem


def beta(curve) -> float:
    """Median Ic/Ib in the active region (Vce > 0.5 V), or nan."""
    active = (curve["vce"] > 0.5) & (curve["ib_ua"] > 0.1)
    if not active.any():
        return float("nan")
    return float(np.median(curve["ic_ma"][active] * 1000 / curve["ib_ua"][active]))


def split_curves(data):
    return [data[data["ib_target_ua"] == ib] for ib in np.unique(data["ib_target_ua"])]


def plot_families(families, title: str):
    fig, ax = plt.subplots(figsize=(8, 5))
    styles = ["-", "--", ":", "-."]

    for n, (label, data) in enumerate(families.items()):
        print(f"\n{label}")
        print(f"  {'Ib target':>10} {'Ib actual':>10} {'Vbe':>7} {'beta':>6}")
        for k, curve in enumerate(split_curves(data)):
            ib = curve["ib_target_ua"][0]
            ax.plot(curve["vce"], curve["ic_ma"], styles[n % len(styles)], color=f"C{k}",
                    marker="o", markersize=2, label=f"{label}, Ib = {ib:g} µA")
            print(f"  {ib:>8.1f}uA {np.median(curve['ib_ua']):>8.2f}uA "
                  f"{np.median(curve['vbe']):>6.3f}V {beta(curve):>6.0f}")

    ax.set_xlabel("Collector-emitter voltage Vce (V)")
    ax.set_ylabel("Collector current Ic (mA)")
    ax.set_title(title)
    ax.grid(True)
    ax.legend(fontsize=8)

    fig.tight_layout()
    plt.show()


def main():
    parser = argparse.ArgumentParser(description="Phase 4 BJT output curve tracer")
    parser.add_argument("--port", help="e.g. COM4; leave out to auto-detect")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--out", type=Path, default=Path("data"))
    parser.add_argument("--label", default="bjt", help="name for this transistor, e.g. 2N3904")
    parser.add_argument("--ib", type=float, nargs="+", default=[2, 4, 6, 8, 10],
                        help="base currents in uA (max 10 values)")
    parser.add_argument("--compare", help='glob of saved CSVs to overlay, e.g. "data/phase4_*.csv"')
    args = parser.parse_args()

    if args.compare:
        # Windows shells don't expand globs
        paths = sorted(Path(p) for p in glob.glob(args.compare))
        if not paths:
            raise SystemExit(f"No files match {args.compare}")
        families = {label_from_path(p): load_csv(p) for p in paths}
        title = "BJT output curves"
        if len(families) == 1:
            title += f": {next(iter(families))}"
        plot_families(families, title)
        return

    rows = run_family(args.port or find_port(), args.baud, args.ib[:10])
    path = save_csv(rows, args.out, args.label)
    print(f"Saved {path}")
    plot_families({args.label: load_csv(path)}, f"BJT output curves: {args.label} ({path.name})")


if __name__ == "__main__":
    main()
