#!/usr/bin/env python3
"""The module SDK's scaffold, end to end in the simulator (ADR 0020; docs/modules.md, "Your first module"; E241).

In a temporary folder, outside the tree: an SDK exported for the host (tools/jimos_sdk.py, from this build's libraries),
then `jimos-module new` for a synth and an effect, their own tests run (`jimos-module test`), both pushed into a folder
(`jimos-module push --modules`), and a simulator watching it: the synth plays a note (sound), the effect added to the
synth's effects passes it (sound, through it), each says hello through the log service with its id (ADR 0020's first
service: isolated, so through the call's queue), and the effect's level reads in its own words (show).

  test_module_scaffold.py BUILD_HOST     (ctest gives the host build)
"""
from __future__ import annotations

import importlib.util
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

SESSION = """# the scaffold's synth and effect, pushed (tests/test_module_scaffold.py)
wait 100ms
expect log loaded com.example.hum
expect log loaded com.example.fx
instrument synth hum
wait 100ms
expect log com.example.hum: hello from hum
down synth
up synth
expect ui bar.crumbs == synth / hum
down c4
wait 500ms
expect audio active
up c4
wait 3s
expect audio silent
down shift
press t3
up shift
press enc4
turn enc4 40
expect ui right.selected == fx
press enc4
wait 100ms
expect log com.example.fx: hello from fx
expect ui block.enc1.label == tone
expect ui block.enc3 == x1.0
down c4
wait 500ms
expect audio active
up c4
"""


def main(argv: list[str]) -> int:
    host = Path(argv[1]).resolve() if len(argv) > 1 else ROOT / "build" / "host"
    spec = importlib.util.spec_from_file_location("jimos_sdk", ROOT / "tools" / "jimos_sdk.py")
    jimos_sdk = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(jimos_sdk)
    with tempfile.TemporaryDirectory(prefix="jimos-scaffold-") as tmp:
        work = Path(tmp)
        sdk = work / "sdk"
        if jimos_sdk.export(sdk, host_only=True, host=host) != 0:
            return 1
        tool = [sys.executable, "-I", str(sdk / "tools" / "jimos_module_sdk.py")]
        watch = work / "watch"
        steps = [["new", "hum", str(work / "hum")], ["new", "fx", "--kind", "effect", str(work / "fx")],
                 ["test", str(work / "hum")], ["test", str(work / "fx")],
                 ["push", str(work / "hum"), "--modules", str(watch)], ["push", str(work / "fx"), "--modules", str(watch)]]
        for step in steps:
            if subprocess.run(tool + step).returncode != 0:
                print(f"test_module_scaffold: jimos-module {' '.join(step)} failed")
                return 1
        script = work / "scaffold.jss"
        script.write_text(SESSION)
        sim = host / "platform" / "sim" / "jimos-sim"
        done = subprocess.run([str(sim), "--modules", str(watch), "--script", str(script)], capture_output=True,
                              text=True)
        if done.returncode != 0:
            sys.stdout.write(done.stdout[-4000:] + done.stderr[-4000:])
            print("test_module_scaffold: the session failed")
            return 1
    print("test_module_scaffold: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
