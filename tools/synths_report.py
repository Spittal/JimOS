#!/usr/bin/env python3
"""The synth engines' cost on the unit, read out of a jimos-os-synths run's log (E398).

usage: python3 -I tools/synths_report.py LOG.txt [--json OUT.json]

LOG.txt is `./jimos log --target device --once` taken after the run said "all done" (it reads a file; it sends the
unit nothing). The image says each phase as it starts ("synths: gears: at rest", ": one note", ": eight notes",
": done"); the 10 s reports whose whole window lies inside a phase are that phase's, and the last of them is shown:

  engine  phase  the engine's share of the audio time, per mille; the audio path's mean/worst; blocks late in the
  phase; the frames drawn in those 10 s, a present's and a draw's mean in us
"""
import json
import re
import sys

LINE = re.compile(r"^\[\s*(\d+)\.(\d+)\]\s+\w+\s+(\w+): (.*)$")


def last_boot(text):
    lines = text.splitlines()
    start = 0
    for i, raw in enumerate(lines):
        if raw.startswith("--- boot ") or "the device restarted with a new log" in raw:
            start = i
    return lines[start:]


def read(text):
    marks, reports = [], {}
    for raw in last_boot(text):
        m = LINE.match(raw)
        if not m:
            continue
        ms, module, rest = int(m[1]) * 1000 + int(m[2]), m[3], m[4]
        if module == "synths":
            name, _, phase = rest.partition(": ")
            marks.append((ms, name, phase))
        elif module in ("cpu", "audio", "display") and (module != "audio" or rest.startswith("rendered")):
            reports.setdefault(ms // 1000 * 1000, {})[module] = rest
    rows = []
    for i, (at, name, phase) in enumerate(marks):
        if phase.startswith(("done", "not loaded")):
            continue
        end = marks[i + 1][0] if i + 1 < len(marks) else at + 22000
        inside = [t for t in sorted(reports) if at + 10000 <= t <= end and len(reports[t]) == 3]
        if not inside:
            rows.append({"engine": name, "phase": phase})
            continue
        r = reports[inside[-1]]
        share = re.search(rf"synth/{re.escape(name)} (\d+)", r["cpu"])
        audio = re.search(r"late (\d+) .*?cpu (\d+)/(\d+)", r["audio"])
        before = [t for t in sorted(reports) if t < at + 10000 and "audio" in reports[t]]
        late0 = re.search(r"late (\d+)", reports[before[-1]]["audio"]) if before else None
        shown = re.search(r"frames (\d+).*?present mean us (\d+), draw mean us (\d+)", r["display"])
        rows.append({
            "engine": name, "phase": phase,
            "share": int(share[1]) if share else None,
            "audio mean": int(audio[2]), "audio worst": int(audio[3]),
            "late": int(audio[1]) - (int(late0[1]) if late0 else 0),
            "frames": int(shown[1]), "present us": int(shown[2]), "draw us": int(shown[3]),
        })
    return rows


def main(args):
    paths = [a for a in args if not a.startswith("--")]
    out = args[args.index("--json") + 1] if "--json" in args else ""
    paths = [p for p in paths if p != out]
    if len(paths) != 1:
        sys.exit(__doc__)
    rows = read(open(paths[0], errors="replace").read())
    if not rows:
        sys.exit("synths_report: no 'synths:' lines in the last boot of that log: is it a jimos-os-synths run?")
    print(f"{'engine':9} {'phase':13} {'share':>5} {'audio':>9} {'late':>4} {'frames':>6} {'present':>7} {'draw':>6}")
    for r in rows:
        if "share" not in r:
            print(f"{r['engine']:9} {r['phase']:13} (no whole report inside the phase)")
            continue
        audio = f"{r['audio mean']}/{r['audio worst']}"
        print(f"{r['engine']:9} {r['phase']:13} {str(r['share']):>5} {audio:>9} {r['late']:>4} {r['frames']:>6} "
              f"{r['present us']:>7} {r['draw us']:>6}")
    if out:
        json.dump(rows, open(out, "w"), indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
