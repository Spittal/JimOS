#!/usr/bin/env python3
"""jimos: one command for working on JimOS (docs/plans/developer-experience.md).

Target: the simulator (jimos-sim, the whole OS on this computer, headless). The device and op1emu come next,
with the same verbs.

usage:
  jimos sim [jimos-sim options]            the simulator, reading commands from stdin (or --script FILE)
  jimos ui [--do "CMDS"]                   what is on screen as JSON, after the commands
  jimos screenshot OUT.png [--do "CMDS"]   the screen as a PNG, after the commands
  jimos test [--update-goldens] [NAME...]  the simulator sessions in tests/ui (all, or the NAMEd ones)

CMDS are simulator commands separated by ';', for example "press drum; turn blue 5; down help".
Each command builds what it needs first (cmake --build --preset host). Exit status: 0 ok, 1 a test or
expectation failed, 2 bad usage or a build failure.
"""
from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SIM = ROOT / "build" / "host" / "platform" / "sim" / ("jimos-sim.exe" if os.name == "nt" else "jimos-sim")
SESSIONS = ROOT / "tests" / "ui"


def build() -> None:
    if not (ROOT / "build" / "host" / "CMakeCache.txt").exists():
        run_quiet(["cmake", "--preset", "host"])
    run_quiet(["cmake", "--build", "--preset", "host", "--target", "jimos-sim"])


def run_quiet(cmd: list[str]) -> None:
    done = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout + done.stderr)
        sys.exit(f"jimos: build failed: {' '.join(cmd)}")


def sim_with(commands: str, extra: list[str]) -> int:
    script = "\n".join(c.strip() for c in commands.split(";")) + "\n" + "\n".join(extra) + "\n"
    return subprocess.run([str(SIM)], input=script, text=True, cwd=os.getcwd()).returncode


def take_do(args: list[str]) -> tuple[str, list[str]]:
    if "--do" in args:
        i = args.index("--do")
        if i + 1 >= len(args):
            sys.exit("jimos: --do needs the commands, for example --do \"press drum; turn blue 5\"")
        return args[i + 1], args[:i] + args[i + 2:]
    return "", args


def test(args: list[str]) -> int:
    update = "--update-goldens" in args
    names = [a for a in args if not a.startswith("-")]
    sessions = sorted(SESSIONS.glob("*.jss"))
    if names:
        sessions = [s for s in sessions if s.stem in names]
        missing = set(names) - {s.stem for s in sessions}
        if missing:
            sys.exit(f"jimos: no session {', '.join(sorted(missing))} in {SESSIONS.relative_to(ROOT)}")
    failed = []
    for session in sessions:
        cmd = [str(SIM), "--script", str(session.relative_to(ROOT))] + (["--update-goldens"] if update else [])
        done = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
        status = "ok" if done.returncode == 0 else "FAIL"
        print(f"{status:4} {session.relative_to(ROOT)}")
        if done.returncode != 0 or update:
            sys.stdout.write("".join("     " + line + "\n" for line in done.stdout.splitlines()))
        if done.returncode != 0:
            failed.append(session.stem)
            log = done.stderr.splitlines()[-10:]
            if log:
                print("     last log lines:")
                sys.stdout.write("".join("       " + line + "\n" for line in log))
    print(f"{len(sessions) - len(failed)} of {len(sessions)} sessions passed")
    return 1 if failed else 0


def main(argv: list[str]) -> int:
    if len(argv) < 2 or argv[1] in ("-h", "--help", "help"):
        print(__doc__)
        return 0 if len(argv) >= 2 else 2
    verb, args = argv[1], argv[2:]
    if verb not in ("sim", "ui", "screenshot", "test"):
        print(f"jimos: unknown command '{verb}'\n{__doc__}")
        return 2
    build()
    if verb == "sim":
        return subprocess.run([str(SIM)] + args).returncode
    if verb == "test":
        return test(args)
    commands, rest = take_do(args)
    if verb == "ui":
        return sim_with(commands, ["ui"])
    if len(rest) != 1:
        sys.exit("jimos: screenshot OUT.png [--do \"CMDS\"]")
    return sim_with(commands, [f"screenshot {Path(rest[0]).resolve()}"])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
