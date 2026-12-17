"""Export one timing row per window image. Never join images on a 3D frame ID."""
import argparse
import csv
from collections import Counter
from pathlib import Path
import sys

PRESENT = ("image present_id frame serial rendered interp_ppm loop_ns returned_ns "
           "fence_ns acquire_ns record_ns present_ns result_u32").split()
GPU = "gpu_ns gpu_uploads_ns gpu_rt_ns gpu_shadows_ns gpu_world_ns gpu_ao_ns".split()
OUTPUT = PRESENT + ["width", "height", "gpu_valid", *GPU, "wait_ok", "wait_returned_ns"]


def read(path, fields):
    with path.open(encoding="utf-8-sig", newline="") as f:
        reader = csv.DictReader(f)
        header = reader.fieldnames or []
        if not set(fields) <= set(header) or len(set(header)) != len(header):
            raise ValueError(f"{path}: unexpected header")
        for row in reader:
            if None in row or None in row.values():
                raise ValueError(f"{path}:{reader.line_num}: partial row")
            values = {k: int(row[k]) for k in fields}
            if min(values.values()) < 0:
                raise ValueError(f"{path}:{reader.line_num}: negative value")
            yield values


def join(presents, samples, waits):
    gpu = {}
    for row in samples:
        key = row["image"]
        if key in gpu or row["gpu_valid"] not in (0, 1):
            raise ValueError(f"duplicate or invalid GPU sample for image {key}")
        gpu[key] = row
    counts = Counter(r["present_id"] for r in presents)
    hits = Counter(w["present_id"] for w in waits)
    by_id = {w["present_id"]: w for w in waits}
    previous = 0
    for p in presents:
        key, pid = p["image"], p["present_id"]
        if key <= previous or p["interp_ppm"] > 1_000_000 or p["rendered"] not in (None, 0, 1):
            raise ValueError(f"out-of-order or invalid presentation at image {key}")
        previous = key
        out = dict(p, gpu_valid=None, wait_ok=None, wait_returned_ns=None)
        # Missing rows (including the tail of a forced exit) stay empty.
        sample = gpu.pop(key, None)
        if sample is not None:
            if not p["rendered"] or any(sample[k] != p[k] for k in ("frame", "serial")):
                raise ValueError(f"GPU sample belongs to another scene at image {key}")
            out.update({k: sample[k] for k in ("width", "height", "gpu_valid")})
            if sample["gpu_valid"]:
                out.update({k: sample[k] for k in GPU})
        if pid and counts[pid] == hits[pid] == 1:
            w = by_id[pid]
            if w["ok"] not in (0, 1):
                raise ValueError(f"invalid wait result for present {pid}")
            out.update(wait_ok=w["ok"], wait_returned_ns=w["returned_ns"])
        yield out
    if gpu:
        raise ValueError(f"{len(gpu)} GPU samples without window images")


def capture(prefix):
    def rows(suffix, fields):
        return list(read(Path(str(prefix) + suffix), fields))
    return join(rows(".present.csv", PRESENT),
                rows(".gpu.csv", ["image", "frame", "serial", "width", "height", "gpu_valid", *GPU]),
                rows(".wait.csv", ["present_id", "ok", "returned_ns"]))


def legacy(path):
    # SWT_FRAMELOG and TLW's LW_FRAMELOG share P/S fields. No reliable
    # renderer serial or GPU image key exists in these logs.
    presents, waits = [], []
    with path.open(encoding="utf-8-sig", errors="replace") as f:
        for line, raw in enumerate(f, 1):
            a = raw.split()
            if not a or a[0] not in ("P", "S"):
                continue
            if len(a) != (19 if a[0] == "P" else 3):
                raise ValueError(f"{path}:{line}: unexpected {a[0]} record")
            pid, time = int(a[1]), round(float(a[2]) * 1e9)
            if a[0] == "S":
                waits.append(dict(present_id=pid, ok=1, returned_ns=time))
                continue
            p = dict(image=len(presents) + 1, present_id=pid, frame=int(a[6]), loop_ns=time,
                     serial=None, rendered=None, interp_ppm=round(float(a[5]) * 1e6))
            for i, name in enumerate(("fence_ns", "acquire_ns", "record_ns", "present_ns"), 13):
                p[name] = round(float(a[i]) * 1e6)
            presents.append(p)
    return join(presents, [], waits)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--prefix", type=Path, help="SWT NICO_R3D_PROFILE prefix")
    source.add_argument("--log", type=Path, help="SWT_FRAMELOG or LW_FRAMELOG")
    parser.add_argument("--first", type=int, default=0)
    parser.add_argument("--last", type=int, default=2**64 - 1)
    parser.add_argument("--out", type=Path, help="new CSV file (default: stdout)")
    args = parser.parse_args()
    try:
        if not 0 <= args.first <= args.last:
            raise ValueError("invalid inclusive frame range")
        data = capture(args.prefix) if args.prefix else legacy(args.log)
        rows = [r for r in data if args.first <= r["frame"] <= args.last]
        if not rows:
            raise ValueError("no presentations in range")
        def write(f):
            writer = csv.DictWriter(f, OUTPUT, lineterminator="\n")
            writer.writeheader()
            writer.writerows(rows)
        if args.out:
            with args.out.open("x", newline="", encoding="ascii") as f:
                write(f)
        else:
            write(sys.stdout)
    except (ValueError, OverflowError, OSError, csv.Error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
