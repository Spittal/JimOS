#!/usr/bin/env python3
"""jimos perf: the core's performance as numbers that can be compared (E373).

Two sources, one table:

  the unit      the lines a running jimos-os image logs every 10 s (os_main.c's report: cpu, loop, display, stack,
                audio, usb; os.c's frame wall), read from a saved log or followed with `jimos log`. This tool reads
                text only: it sends the unit nothing.
  the simulator the cycle benchmark's lines (bench/, kept by tools/check_device.py in the build's
                check-device-record.json): instruction-level estimates, deterministic, for ranking changes.

usage:
  jimos perf read LOG.txt [--out RUN.json] [--after SECONDS] [--label TEXT]
        the metrics in a saved log (`jimos log --target device --for 40 > LOG.txt`); --after: only lines stamped at
        or after that many seconds since the image started (skip the start-up's)
  jimos perf capture RUN.json [--for SECONDS] [--after SECONDS] [--label TEXT]
        follow the unit's log for SECONDS (default 45: four reports), then as read
  jimos perf sim [--out RUN.json] [--build DIR] [--only core]
        the cycle benchmark's figures from the last `jimos check --device` (--only core: the ones the baseline,
        bench/baseline/core-sim.json, keeps; bench/ holds the core's benchmarks only since E404: a module's figures
        are `jimos module bench DIR --out RUN.json`, a run like these)
  jimos perf diff BEFORE.json AFTER.json [--all]
        both runs side by side, the change in per cent; without --all only the metrics that moved 1 % or more

A run is JSON: {"label", "source", "metrics": {name: {"mean", "min", "max", "n"}}}. Counters that only grow (late
blocks, cache misses) are kept as their growth over the run.
"""
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LINE = re.compile(r"^\[\s*(\d+)\.(\d+)\]\s+(\w+)\s+([\w-]+): (.*)$")
# "label 12", "label 12/34/56": a label of words, then whole decimal numbers (a hex word such as 0B91D300 is not one)
PAIR = re.compile(r"(?<![0-9A-Za-z])([A-Za-z][A-Za-z /']*?):? (\d+(?:/\d+){0,2})(?![0-9A-Za-z.])")
MODULES = ("cpu", "loop", "display", "stack", "audio", "usb", "os", "store")
# hex words and states that happen to be all digits, and times that are not costs
IGNORE = re.compile(r"^(audio\.(stat|dma|ppi|in|peak|at)|usb\.(speed|started)|os\.start screen|store\.mounted|"
                    r"loop\.lines up|battery\.|accel\.)")
GROWING = ("audio.rendered", "audio.late", "audio.dmiss", "audio.arena", "audio.windows", "usb.MIDI", "usb.queued", "usb.sent", "usb.dropped",
           "usb.received")
# what is better larger (everything else is a cost)
LARGER = re.compile(r"(frames a second|idle per mille|least free|starts of frame|strips kept|display\.frames$|"
                    r"display\.same|kB/s|rendered)")
CORE_BENCHES = ("bench_os_audio", "bench_os_audio_isolated", "bench_audio_out", "bench_os_frame", "bench_path", "bench_voice",
                "bench_clock", "bench_fft", "bench_mem")



def usage_exit(text: str) -> None:
    """Bad usage: said, and exit status 2 (issue #108: a failure on the way is 1)."""
    print(text, file=sys.stderr)
    sys.exit(2)

def option(args, name, default):
    if name in args:
        i = args.index(name)
        if i + 1 < len(args):
            return args[i + 1]
        usage_exit(f"jimos perf: {name} needs a value")
    return default


def positional(args):
    skip = {option(args, n, "\0") for n in ("--out", "--after", "--label", "--for", "--build", "--only")}
    return [a for a in args if not a.startswith("--") and a not in skip]


def pairs(module, text):
    """(name, [numbers]) for every "label number" in a report line."""
    out = []
    if module == "cpu":  # per mille: synth/belt 10 input/fm radio 13, all 23
        text = text.replace("per mille:", "")
        for m in re.finditer(r" ?([a-z]+/[^,]*?|all) (\d+)(?=,| [a-z]+/|$)", text):
            out.append((f"cpu.{m[1].strip()}", [int(m[2])]))
        return out
    stage = ""
    if module == "loop" and text.startswith(("longest pass:", "long pass:")):
        if text.startswith("long pass:"):
            return out  # each long pass as it happens: the 10 s line carries the longest
        stage, text = "longest pass ", text.split(":", 1)[1]
    elif module == "loop" and text.startswith("longest:"):
        stage, text = "longest ", text.split(":", 1)[1]
    elif module == "loop" and text.startswith("stages per mille:"):  # E395: every pass's stages added up
        stage, text = "share ", text.split(":", 1)[1]
    stem = ""
    for m in PAIR.finditer(text):
        label = re.sub(r"\s+", " ", m[1]).strip(" ,(")
        label = re.sub(r"^(us|ms|bytes|permille)\b,? ?", "", label)  # the unit of the number before
        if label in ("max", "mean", "worst", "mean us") and stem:  # "frame wall us mean 2391 max 2538"
            label = f"{stem} {label}"
        else:
            stem = re.sub(r" (mean|max)$", "", label)
        name = f"{module}.{'' if label.startswith('idle') else stage}{label}"
        if not label or IGNORE.match(name):
            continue
        out.append((name, [int(v) for v in m[2].split("/")]))
    return out


def last_boot(text):
    """The lines of the image running now: the unit's log is kept across restarts (each start is marked), and a run
    must never mix two images' figures."""
    lines = text.splitlines()
    start = 0
    for i, raw in enumerate(lines):
        if raw.startswith("--- boot ") or "the device restarted with a new log" in raw:
            start = i
    return lines[start:]


def parse_log(text, after_s=0.0):
    samples, first, last = {}, {}, {}
    for raw in last_boot(text):
        m = LINE.match(raw.strip())
        if not m or m[4] not in MODULES:
            continue
        if int(m[1]) + int(m[2]) / 1000.0 < after_s:
            continue
        found = pairs(m[4], m[5])
        if m[4] == "display" and ("display.frames", [0]) in found:
            found = [("display.frames", [0])]  # nothing was drawn in these 10 s: its zeros are not costs
        for name, values in found:
            names = [name] if len(values) == 1 else [f"{name} [{i + 1} of {len(values)}]" for i in range(len(values))]
            if name == "audio.cpu" and len(values) == 2:
                names = ["audio.cpu mean per mille", "audio.cpu worst per mille"]
            if name == "display.gap" and len(values) == 3:
                names = ["display.gap ms least", "display.gap ms usual", "display.gap ms most"]
            for n, v in zip(names, values):
                if n.startswith(GROWING):
                    first.setdefault(n, v)
                    last[n] = v
                else:
                    samples.setdefault(n, []).append(v)
    metrics = {n: {"mean": round(sum(v) / len(v), 2), "min": min(v), "max": max(v), "n": len(v)}
               for n, v in samples.items()}
    for n in first:
        grown = last[n] - first[n]
        metrics[n + " (growth)"] = {"mean": grown, "min": grown, "max": grown, "n": 1}
    return metrics


def parse_bench(build, only_core):
    record = json.loads((build / "check-device-record.json").read_text())
    metrics = {}
    for bench, entry in sorted(record.items()):
        if not bench.startswith("bench_") or (only_core and bench not in CORE_BENCHES):
            continue
        for line in entry.get("lines", []):
            line = line.strip()
            found = []
            if " | " in line:
                fields = [f.strip().replace("8 strips", "eight strips") for f in line.split(" | ")]
                named = 1 if re.match(r"(cycles|block mean|whole|frame mean|chunk mean|eight strips)\b", fields[1]) else 2
                key = " | ".join(fields[:named])
                for f in fields[named:]:
                    f = re.sub(r"us at \d+ MHz \d+", "", f)  # the same figure as a time
                    for m in re.finditer(r"(?<![0-9A-Za-z])([A-Za-z][A-Za-z /,%]*?) (\d+(?:\.\d+)?)(?![0-9A-Za-z])", f):
                        found.append((f"{key} | {m[1].strip(' ,(')}", float(m[2])))
            else:
                m = re.match(r"^(.*?):\s+(\d+(?:\.\d+)?) cycles", line)
                if m:
                    found.append((m[1], float(m[2])))
            for name, v in found:
                name = f"{bench[6:]}: {name}"
                k, i = name, 2
                while k in metrics:  # a label twice in a line: its second number
                    k, i = f"{name} #{i}", i + 1
                metrics[k] = {"mean": v, "min": v, "max": v, "n": 1}
    return metrics


def show(run):
    print(f"{run['label']}  ({run['source']})")
    width = max((len(n) for n in run["metrics"]), default=10)
    print(f"{'metric':<{width}}  {'mean':>10}  {'min':>10}  {'max':>10}  {'n':>3}")
    for name, m in sorted(run["metrics"].items()):
        print(f"{name:<{width}}  {m['mean']:>10g}  {m['min']:>10g}  {m['max']:>10g}  {m['n']:>3}")


def finish(args, source, metrics):
    if not metrics:
        sys.exit("jimos perf: no report lines found (the unit logs them every 10 s: follow it for 25 s or more)")
    run = {"label": option(args, "--label", source), "source": source, "metrics": metrics}
    show(run)
    out = option(args, "--out", "")
    if out:
        Path(out).write_text(json.dumps(run, indent=1, sort_keys=True) + "\n")
    return 0


def diff(args):
    paths = positional(args)
    if len(paths) != 2:
        usage_exit("jimos perf: diff BEFORE.json AFTER.json [--all]")
    a, b = (json.loads(Path(p).read_text()) for p in paths)
    names = sorted(set(a["metrics"]) | set(b["metrics"]))
    width = max((len(n) for n in names), default=10)
    print(f"before: {a['label']}\nafter:  {b['label']}")
    print(f"{'metric':<{width}}  {'before':>10}  {'after':>10}  {'change':>8}  {'worst before':>12}  {'worst after':>11}")
    better = worse = same = 0
    for n in names:
        x, y = a["metrics"].get(n), b["metrics"].get(n)
        if not x or not y:
            print(f"{n:<{width}}  {(x or {}).get('mean', '-'):>10}  {(y or {}).get('mean', '-'):>10}  {'only one':>8}")
            continue
        larger = bool(LARGER.search(n))
        change = (y["mean"] - x["mean"]) * 100.0 / x["mean"] if x["mean"] else (0.0 if y["mean"] == 0 else float("inf"))
        moved = abs(change) >= 1.0
        good = moved and ((change > 0) == larger)
        better, worse, same = better + (moved and good), worse + (moved and not good), same + (not moved)
        if moved or "--all" in args:
            wx, wy = (x["min"], y["min"]) if larger else (x["max"], y["max"])
            mark = "" if not moved else (" better" if good else " WORSE")
            print(f"{n:<{width}}  {x['mean']:>10g}  {y['mean']:>10g}  {change:>+7.1f}%  {wx:>12g}  {wy:>11g}{mark}")
    print(f"{better} better, {worse} worse, {same} within 1 %")
    return 0


def main(args):
    if not args or args[0] in ("-h", "--help", "help"):
        print(__doc__)
        return 0 if args else 2
    verb, rest = args[0], args[1:]
    if verb == "diff":
        return diff(rest)
    if verb == "sim":
        build = Path(option(rest, "--build", str(ROOT / "build" / "bfin-sim")))
        if not (build / "check-device-record.json").exists():
            sys.exit("jimos perf: no benchmark record: run jimos check --device first")
        only = option(rest, "--only", "")
        return finish(rest, "simulator cycles" + (", the core's benchmarks" if only == "core" else ""),
                      parse_bench(build, only == "core"))
    after = float(option(rest, "--after", "0"))
    paths = positional(rest)
    if verb == "read" and len(paths) == 1:
        return finish(rest, f"the unit's log, {paths[0]}", parse_log(Path(paths[0]).read_text(errors="replace"), after))
    if verb == "capture" and len(paths) == 1:
        seconds = option(rest, "--for", "45")
        got = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "jimos.py"), "log", "--target", "device",
                              "--for", seconds], capture_output=True, text=True)
        if got.returncode != 0:
            sys.exit(f"jimos perf: the log could not be read: {(got.stderr or got.stdout).strip()}")
        Path(paths[0]).with_suffix(".log").write_text(got.stdout)
        return finish(rest + ["--out", paths[0]], "the unit's log", parse_log(got.stdout, after))
    usage_exit("jimos perf: read LOG.txt | capture RUN.json | sim | diff BEFORE.json AFTER.json (jimos perf --help)")


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
