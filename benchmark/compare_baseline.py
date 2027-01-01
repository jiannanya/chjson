"""Compare two chjson_bench executables built with identical compiler flags."""
import argparse
import json
import os
import re
import subprocess
import statistics
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--baseline", required=True)
parser.add_argument("--candidate", required=True)
parser.add_argument("--runs", type=int, default=7)
parser.add_argument("--samples", type=int, default=1,
                    help="Independent process pairs per case; alternate run order and report their median")
parser.add_argument("--affinity-mask", type=lambda value: int(value, 0),
                    help="Optional CPU bitmask inherited by both executables (e.g. 0xffff)")
parser.add_argument("--extended", action="store_true", help="Also measure Unicode, escapes, and larger MT payloads")
parser.add_argument("--short-scalars", action="store_true", help="Also test varied short scalar roots")
parser.add_argument("--arrays", action="store_true",
                    help="Include literal and string arrays, parse_value and pretty output for primitive arrays")
parser.add_argument("--string-roots", action="store_true",
                    help="Include wide string objects, variable widths, a late escape and long strings")
parser.add_argument("--case", action="append", dest="selected_cases",
                    help="Run only this named case; repeat to select multiple cases")
parser.add_argument("--output", type=Path, default=Path("benchmark-results.json"))
args = parser.parse_args()
if args.runs < 1:
    parser.error("--runs must be positive")
if args.samples < 1:
    parser.error("--samples must be positive")
if args.affinity_mask is not None:
    if args.affinity_mask <= 0:
        parser.error("--affinity-mask must be positive")
    if os.name == "nt":
        import ctypes
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.GetCurrentProcess.restype = ctypes.c_void_p
        kernel.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        if args.affinity_mask.bit_length() > ctypes.sizeof(ctypes.c_size_t) * 8:
            parser.error("--affinity-mask exceeds the native Windows mask size")
        if not kernel.SetProcessAffinityMask(kernel.GetCurrentProcess(), args.affinity_mask):
            raise ctypes.WinError(ctypes.get_last_error())
    else:
        if not hasattr(os, "sched_setaffinity"):
            parser.error("--affinity-mask is not supported on this platform")
        os.sched_setaffinity(0, {i for i in range(args.affinity_mask.bit_length()) if args.affinity_mask & (1 << i)})

cases = [
    ("scalar", 1, 2000000, "scalar", 24),
    ("small_object", 1, 500000, "objects", 24),
    ("objects", 2000, 1000, "objects", 24),
    ("integers", 20000, 500, "integers", 24),
    ("floats", 20000, 300, "floats", 24),
    ("empty_containers", 5000, 300, "empty", 24),
    ("strings", 2000, 500, "strings", 256),
    ("large_objects", 128, 200, "objects", 4096),
]
if args.extended:
    cases.extend([
        ("escaped_strings", 2000, 300, "escaped_strings", 256),
        ("dense_escapes", 2000, 100, "dense_escapes", 64),
        ("utf8_strings", 2000, 300, "utf8_strings", 256),
        ("mt_objects_2m", 512, 100, "objects", 4096),
        ("mt_objects_8m", 2048, 30, "objects", 4096),
        ("bmp_strings", 200, 500, "bmp_strings", 32),
        ("unicode_escapes", 200, 300, "unicode_escapes", 32),
        ("mixed_utf8", 1024, 200, "mixed_utf8", 256),
        ("mixed_numbers", 10000, 250, "mixed_numbers", 24),
        ("mixed_records", 512, 200, "mixed_records", 48),
        ("long_integers", 20000, 300, "long_integers", 24),
        ("late_nested_array", 2000, 500, "late_nested_array", 24),
        ("late_nested_object", 2000, 500, "late_nested_object", 24),
    ])
if args.arrays:
    cases.extend([
        ("booleans", 16000, 200, "booleans", 0),
        ("nulls", 16000, 200, "nulls", 0),
        ("short_strings", 2000, 300, "strings", 8),
        ("medium_strings", 2000, 300, "strings", 24),
        ("uneven_strings", 512, 60, "uneven_strings", 4096),
    ])
if args.string_roots:
    cases.extend([
        ("string_object", 2048, 200, "string_object", 32),
        ("fixed_strings", 2000, 250, "strings", 64),
        ("variable_strings", 2048, 200, "variable_strings", 48),
        ("last_escape", 2000, 200, "last_escape", 24),
        ("long_strings", 128, 100, "strings", 4096),
    ])
if args.short_scalars:
    for name, token in [
        ("zero", "0"), ("negative", "-12345"), ("seven_digits", "1234567"),
        ("eight_digits", "12345678"), ("nine_digits", "123456789"),
        ("float", "1.25"), ("exponent", "-1.2e+3"),
        ("true", "true"), ("null", "null"), ("string", '"short"'),
        ("escaped", '"a\\nb"'),
    ]:
        cases.append(("scalar_" + name, 1, 1000000, "scalar:" + token, 24))
if args.selected_cases:
    unknown = set(args.selected_cases) - {case[0] for case in cases}
    if unknown:
        parser.error("Unknown cases (check --extended, --arrays, --string-roots or --short-scalars): " + ", ".join(sorted(unknown)))
    cases = [case for case in cases if case[0] in args.selected_cases]
report = {"runs_per_case": args.runs, "samples_per_case": args.samples,
          "affinity_mask": hex(args.affinity_mask) if args.affinity_mask is not None else None, "cases": {}}
for name, count, iterations, mode, length in cases:
    samples = {"baseline": [], "candidate": []}
    for sample in range(args.samples):
        order = [("baseline", args.baseline), ("candidate", args.candidate)]
        if sample % 2:
            order.reverse()
        for label, executable in order:
            command = [str(Path(executable).resolve()), str(count), str(iterations), str(args.runs), mode, str(length)]
            if ((args.arrays and mode in ("integers", "long_integers", "floats", "mixed_numbers",
                                          "booleans", "nulls", "strings", "uneven_strings")) or
                    (args.string_roots and mode in ("strings", "string_object", "variable_strings", "last_escape"))):
                command.append("--value")
            result = subprocess.run(command, capture_output=True, text=True)
            if result.returncode:
                samples[label].append({"command": command, "exit_code": result.returncode,
                                       "stdout": result.stdout, "stderr": result.stderr})
                continue
            text = result.stdout
            metrics = {}
            for operation, speed in re.findall(r"((?:parse|dump)\([a-z_]+\)): ([\d.]+) MiB/s", text):
                metrics[operation] = float(speed)
            for prefix, used, committed in re.findall(r"(cold arena|arena) used bytes: (\d+), committed bytes: (\d+)", text):
                metrics[prefix + " used"] = int(used)
                metrics[prefix + " committed"] = int(committed)
            metrics["payload bytes"] = int(re.search(r"payload bytes: (\d+)", text)[1])
            capacity = re.search(r"value array capacity bytes: (\d+)", text)
            if capacity:
                metrics["value array capacity"] = int(capacity[1])
            object_capacity = re.search(r"value object capacity bytes: (\d+)", text)
            if object_capacity:
                metrics["value object capacity"] = int(object_capacity[1])
            views = re.search(r"view arena capacity bytes: (\d+), owning view arena capacity bytes: (\d+)", text)
            if views:
                metrics["view arena capacity"] = int(views[1])
                metrics["owning view arena capacity"] = int(views[2])
            dump_capacity = re.search(r"cold dump capacity bytes: (\d+)", text)
            if dump_capacity:
                metrics["cold dump capacity"] = int(dump_capacity[1])
            memory = re.search(r"cold input capacity: (\d+), parallel capacity: (\d+), parallel resource bytes: (\d+)", text)
            if memory:
                for key, value in zip(("cold input capacity", "cold parallel capacity", "cold parallel resource bytes"), memory.groups()):
                    metrics[key] = int(value)
            samples[label].append({"command": command, "metrics": metrics, "stdout": text})
    row = {}
    for label, values in samples.items():
        if args.samples == 1:
            row[label] = values[0]
        elif any(value.get("exit_code", 0) for value in values):
            # Never hide a failed run behind successful samples.
            row[label] = {"samples": values,
                          "exit_code": next(value["exit_code"] for value in values if value.get("exit_code", 0))}
        else:
            row[label] = {"samples": values,
                          "metrics": {key: statistics.median(value["metrics"][key] for value in values)
                                      for key in values[0]["metrics"]}}
    report["cases"][name] = row
    if "metrics" in row["baseline"] and "metrics" in row["candidate"]:
        before = row["baseline"]["metrics"]
        after = row["candidate"]["metrics"]
        print(f"{name}: parse {before['parse(dom)']:.1f} -> {after['parse(dom)']:.1f} MiB/s; "
              f"cold arena {before['cold arena committed']} -> {after['cold arena committed']} bytes", flush=True)
    else:
        print(f"{name}: baseline exit={row['baseline'].get('exit_code', 0)}, "
              f"candidate exit={row['candidate'].get('exit_code', 0)}", flush=True)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

if any(case[label].get("exit_code", 0) for case in report["cases"].values() for label in ("baseline", "candidate")):
    raise SystemExit("benchmark failed; see the result file")
