"""Phase 5: trace N-channel MOSFET curves.

    python python/phase5_mosfet_logger.py --label 2N7000 --transfer
    python python/phase5_mosfet_logger.py --label 2N7000 --output
    python python/phase5_mosfet_logger.py --label 2N7000 --output --vgs 2.0 2.1 2.2
    python python/phase5_mosfet_logger.py --compare "data/phase5_*_transfer_*.csv"
    python python/phase5_mosfet_logger.py --compare "data/phase5_*_output_*.csv"

--output with no --vgs picks gate voltages from the latest transfer sweep of the
same part, so run --transfer first.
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

TRANSFER_COLUMNS = ["vds_target", "code", "vgs", "vds", "id_ma"]
OUTPUT_COLUMNS = ["vgs_target", "code", "vds", "id_ma", "vgs"]

VTH_CURRENT_MA = 1.0                 # datasheet defines Vgs(th) at Id = 1 mA
AUTO_ID_TARGETS_MA = [0.3, 0.6, 0.9, 1.2, 1.5]


def run_sweep(port: str, baud: int, cmd: str, start: str, end: str) -> list[list[float]]:
    rows = []

    with serial.Serial(port, baud, timeout=5) as ser:
        time.sleep(2)  # opening the port resets the ESP32
        ser.reset_input_buffer()
        ser.write((cmd + "\n").encode())

        in_sweep = False
        while True:
            raw = ser.readline()
            if not raw:
                raise TimeoutError("No data from the ESP32. Is the Phase 5 firmware flashed?")

            line = raw.decode(errors="replace").strip()

            if line == start:
                in_sweep = True
                continue
            if line == end:
                break
            if line.startswith("# "):
                print(line[2:])
                continue
            if not in_sweep or line.startswith(("vds_target", "vgs_target")):
                continue

            rows.append([float(x) for x in line.split(",")])

    return rows


def save_csv(rows, columns, out_dir: Path, label: str, kind: str) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    path = out_dir / f"phase5_{label}_{kind}_{stamp}.csv"

    with open(path, "w", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(columns)
        writer.writerows(rows)

    return path


def load_csv(path: Path) -> np.ndarray:
    return np.genfromtxt(path, delimiter=",", names=True)


def label_from_path(path: Path) -> str:
    # "phase5_2N7000_transfer_20261230_101500.csv" -> "2N7000"
    parts = path.stem.split("_")
    return "_".join(parts[1:-3]) if len(parts) > 4 else path.stem


def held(data) -> np.ndarray:
    """Transfer points where Vds actually sat at its target."""
    return data[np.abs(data["vds"] - data["vds_target"]) < 0.05]


def vgs_at_current(data, id_ma: float) -> float:
    """Vgs where the transfer curve first reaches id_ma, interpolated, or nan."""
    d = held(data)
    above = np.nonzero(d["id_ma"] >= id_ma)[0]
    if len(above) == 0 or above[0] == 0:
        return float("nan")
    i = above[0]
    return float(np.interp(id_ma, d["id_ma"][i - 1:i + 1], d["vgs"][i - 1:i + 1]))


def subthreshold_slope(data) -> float:
    """mV per decade of Id, fit between 5 uA and 100 uA, or nan."""
    d = held(data)
    weak = (d["id_ma"] > 0.005) & (d["id_ma"] < 0.1)
    if weak.sum() < 3:
        return float("nan")
    slope = np.polyfit(np.log10(d["id_ma"][weak]), d["vgs"][weak], 1)[0]
    return slope * 1000


def plot_transfer(families, title: str):
    fig, (ax_lin, ax_log) = plt.subplots(1, 2, figsize=(11, 4.5))

    print(f"\n  {'part':>10} {'Vds':>6} {'Vth @1mA':>9} {'slope':>12}")
    for n, (label, data) in enumerate(families.items()):
        d = held(data)
        vds = data["vds_target"][0]
        ax_lin.plot(d["vgs"], d["id_ma"], "o-", color=f"C{n}", markersize=2, label=label)
        # NaN instead of dropping points, so the line breaks at the noise floor instead of bridging it
        id_log = np.where(d["id_ma"] > 0.002, d["id_ma"], np.nan)
        ax_log.semilogy(d["vgs"], id_log, "o-", color=f"C{n}", markersize=2, label=label)

        vth = vgs_at_current(data, VTH_CURRENT_MA)
        if not np.isnan(vth):
            ax_lin.axvline(vth, color=f"C{n}", linestyle=":", linewidth=1)
        print(f"  {label:>10} {vds:>5.2f}V {vth:>8.3f}V {subthreshold_slope(data):>7.0f} mV/dec")

    ax_lin.set_ylabel("Drain current Id (mA)")
    ax_log.set_ylabel("Drain current Id (mA, log)")
    for ax in (ax_lin, ax_log):
        ax.set_xlabel("Gate-source voltage Vgs (V)")
        ax.grid(True, which="both")
        ax.legend(fontsize=8)
    fig.suptitle(title)
    fig.tight_layout()
    plt.show()


def plot_output(families, title: str):
    fig, ax = plt.subplots(figsize=(8, 5))
    styles = ["-", "--", ":", "-."]

    for n, (label, data) in enumerate(families.items()):
        print(f"\n{label}")
        print(f"  {'Vgs target':>10} {'Vgs actual':>10} {'Id (Vds>1V)':>12} {'Ron':>8}")
        for k, vgs in enumerate(np.unique(data["vgs_target"])):
            curve = data[data["vgs_target"] == vgs]
            ax.plot(curve["vds"], curve["id_ma"], styles[n % len(styles)], color=f"C{k}",
                    marker="o", markersize=2, label=f"{label}, Vgs = {vgs:g} V")

            flat = curve["vds"] > 1.0
            id_flat = np.median(curve["id_ma"][flat]) if flat.any() else float("nan")
            # Ron from the slope near the origin (linear region)
            lin = (curve["vds"] > 0.01) & (curve["vds"] < 0.1) & (curve["id_ma"] > 0.01)
            ron = (np.polyfit(curve["id_ma"][lin] / 1000, curve["vds"][lin], 1)[0]
                   if lin.sum() >= 2 else float("nan"))
            print(f"  {vgs:>9.2f}V {np.median(curve['vgs']):>9.3f}V {id_flat:>9.3f} mA {ron:>6.0f} Ω")

    ax.set_xlabel("Drain-source voltage Vds (V)")
    ax.set_ylabel("Drain current Id (mA)")
    ax.set_title(title)
    ax.grid(True)
    ax.legend(fontsize=8)
    fig.tight_layout()
    plt.show()


def auto_vgs(out_dir: Path, label: str) -> list[float]:
    """Gate voltages that give evenly spaced Id, read off the latest transfer sweep."""
    paths = sorted(out_dir.glob(f"phase5_{label}_transfer_*.csv"))
    if not paths:
        raise SystemExit(f"No transfer sweep for {label} in {out_dir}. Run --transfer first, or pass --vgs.")
    data = load_csv(paths[-1])
    vgs = [vgs_at_current(data, i) for i in AUTO_ID_TARGETS_MA]
    vgs = [round(v, 3) for v in vgs if not np.isnan(v)]
    if not vgs:
        raise SystemExit(f"{paths[-1].name} never reached {AUTO_ID_TARGETS_MA[0]} mA. Pass --vgs.")
    print(f"Using Vgs from {paths[-1].name}: {vgs}")
    return vgs


def main():
    parser = argparse.ArgumentParser(description="Phase 5 MOSFET curve tracer")
    parser.add_argument("--port", help="e.g. COM4; leave out to auto-detect")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--out", type=Path, default=Path("data"))
    parser.add_argument("--label", default="mosfet", help="name for this part, e.g. 2N7000")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--transfer", action="store_true", help="Id vs Vgs at fixed Vds")
    mode.add_argument("--output", action="store_true", help="Id vs Vds at several Vgs")
    mode.add_argument("--compare", help='glob of saved CSVs, e.g. "data/phase5_*_transfer_*.csv"')
    parser.add_argument("--vds", type=float, default=1.0, help="drain voltage for --transfer")
    parser.add_argument("--vgs", type=float, nargs="+", help="gate voltages for --output (max 10)")
    args = parser.parse_args()

    if args.compare:
        # Windows shells don't expand globs
        paths = sorted(Path(p) for p in glob.glob(args.compare))
        if not paths:
            raise SystemExit(f"No files match {args.compare}")
        families = {label_from_path(p): load_csv(p) for p in paths}
        is_transfer = "_transfer_" in paths[0].name
        title = "MOSFET transfer curve" if is_transfer else "MOSFET output curves"
        if len(families) == 1:
            title += f": {next(iter(families))}"
        (plot_transfer if is_transfer else plot_output)(families, title)
        return

    port = args.port or find_port()

    if args.transfer:
        rows = run_sweep(port, args.baud, f"t {args.vds:g}", "# TRANSFER_START", "# TRANSFER_END")
        path = save_csv(rows, TRANSFER_COLUMNS, args.out, args.label, "transfer")
        print(f"Saved {path}")
        plot_transfer({args.label: load_csv(path)}, f"MOSFET transfer curve: {args.label}")
    else:
        vgs = args.vgs[:10] if args.vgs else auto_vgs(args.out, args.label)
        rows = run_sweep(port, args.baud, "o " + " ".join(f"{v:g}" for v in vgs),
                         "# FAMILY_START", "# FAMILY_END")
        path = save_csv(rows, OUTPUT_COLUMNS, args.out, args.label, "output")
        print(f"Saved {path}")
        plot_output({args.label: load_csv(path)}, f"MOSFET output curves: {args.label}")


if __name__ == "__main__":
    main()
