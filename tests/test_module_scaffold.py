#!/usr/bin/env python3
"""The module SDK's scaffold of one type, end to end in the simulator (ADR 0020; docs/modules.md, "Your first module";
E241, E321).

In a temporary folder, outside the tree: an SDK exported for the host (tools/jimos_sdk.py, from this build's libraries),
then `jimos module new NAME --kind KIND`, its own tests run (`jimos module test`), the module pushed into a folder
(`jimos module push --modules`), and a simulator watching it: the module loads isolated, says hello through the log
service with its id (ADR 0020's first service: isolated, so through the call's queue), is put at its type's place
with the keys an owner would use, and does there what its type does (a synth sounds, an effect passes the sound, a
clock clicks, an expression changes the core's setting...).

  test_module_scaffold.py BUILD_HOST KIND     (ctest gives the host build; one test a type, so they run side by side)
  test_module_scaffold.py BUILD_HOST          every type, one after the other
"""
from __future__ import annotations

import importlib.util
import os
import subprocess
import sys
import tempfile
from pathlib import Path

# Not signed in to the registry: `jimos module new` gives com.example ids, whoever runs this
os.environ["JIMOS_CONFIG_HOME"] = tempfile.mkdtemp(prefix="jimos-config-")
os.environ.pop("JIMOS_REGISTRY_TOKEN", None)

ROOT = Path(__file__).resolve().parent.parent

LIST = """down shift
press {key}
up shift
"""
# Each type: the module's name, the set the simulator starts with ("tests": the core's test modules, tests/modules;
# "none": the OS with no modules, where a module pushed fills its type's empty place), and the session after the
# module has loaded. {id} is the module's id. A list of modules is in the order of their names whatever was installed
# first (ADR 0018), so each name here comes after the test modules' of its type: its row is its list's last, where a
# long turn stops.
KINDS = {
    "synth": ("hum", "tests", """instrument synth hum
wait 100ms
expect log {id}: hello from hum
down synth
up synth
expect ui bar.crumbs == synth / hum
expect ui block.enc1.label == cutoff
down c4
wait 500ms
expect audio active
up c4
wait 3s
expect audio silent
"""),
    "drum": ("thud", "tests", """instrument drum thud
wait 100ms
expect log {id}: hello from thud
press drum
expect ui bar.crumbs == drum / thud
down c4
wait 500ms
expect audio active
up c4
wait 3s
expect audio silent
"""),
    "effect": ("wash", "tests", """press synth
down shift
press t3
up shift
press enc4
turn enc4 40
expect ui right.selected == wash
press enc4
wait 100ms
expect log {id}: hello from wash
expect ui block.enc1.label == tone
expect ui block.enc3 == x1.0
down c4
wait 500ms
expect audio active
up c4
"""),
    "input": ("wire", "tests", LIST.format(key="mic") + """turn enc4 40
expect ui list.selected == wire
press enc4
wait 100ms
expect log os: input: wire
expect log {id}: hello from wire
expect ui bar.crumbs == input / wire
expect ui block.enc3 == x1.0
"""),
    # on the master after its effects: at its level's bottom the synth is no longer heard
    "master": ("last", "tests", "press mixer\n" + LIST.format(key="t2") + """turn enc4 5
expect ui list.selected == last
press enc4
wait 100ms
expect log {id}: hello from last
expect ui bar.crumbs == master / last
expect ui block.enc3 == x1.0
down c4
wait 500ms
expect audio active
up c4
turn enc3 -120
expect ui block.enc3 == x0.0
wait 3s
down c4
wait 500ms
expect audio silent
up c4
"""),
    # the keys reach the note effect, and the synth plays what it gives: the note, and its note-off
    "note": ("quint", "tests", "press synth\n" + LIST.format(key="seq") + """turn enc4 5
expect ui list.selected == quint
press enc4
wait 100ms
expect log {id}: hello from quint
expect ui bar.crumbs == sequencer / quint
expect ui block.enc1 == 7 st
down c4
wait 500ms
expect audio active
up c4
wait 4s
expect audio silent
"""),
    "modulator": ("wobble", "tests", "press synth\n" + LIST.format(key="t4") + """press enc4
turn enc4 5
expect ui right.selected == wobble
press enc4
wait 100ms
expect log {id}: hello from wobble
expect ui block.enc1.label == rate
expect ui block.enc2.label == depth
expect ui block.enc3.label == target
"""),
    # the only clock installed fills the tempo key's place; its turn asks the transport; its click sounds on the beat
    # (5 ms every 480 ms at 125 BPM: the session's clock is virtual, so the wait lands 40 ms after one every time)
    "clock": ("tick", "none", """expect log source: tick
expect log {id}: hello from tick
press tempo
expect ui bar.crumbs == tempo / tick
expect ui block.enc1 == 120.0
turn enc1 5
wait 100ms
expect ui block.enc1 == 125.0
expect audio silent
press play
wait 240ms
expect audio active
press stop
wait 1s
expect audio silent
"""),
    # a utility's page is a page like any module's: its blocks are recorded, its help built from what it declares
    "utility": ("tally", "tests", LIST.format(key="help") + """turn enc4 4
press enc4
expect ui bar.crumbs == settings / utilities
turn enc4 20
expect ui list.selected == tally
press enc4
wait 400ms
expect ui bar.crumbs == utilities / tally
expect log {id}: hello from tally
expect visible
expect ui block.enc1.label == turns
expect ui block.enc1 == 0
turn enc1 3
wait 100ms
expect ui block.enc1 == 3
down help
expect ui help == utilities / tally
expect ui hint.0 == blue turn: turns
expect ui hint.1 == blue click: back
up help
press enc1
expect ui bar.crumbs == settings / utilities
"""),
    # the page shows the core's setting and asks for its change: the state follows, and the page shows the state
    "synth-expression": ("sway", "tests", "press synth\n" + LIST.format(key="t2") + """turn enc4 5
expect ui list.selected == sway
press enc4
wait 100ms
expect log {id}: hello from sway
expect ui bar.crumbs == synth / sway
expect ui block.enc2.label == glide
expect ui block.enc2 == 0
turn enc2 10
wait 100ms
expect ui block.enc2 == 10
"""),
    "drum-expression": ("hits", "tests", "press drum\n" + LIST.format(key="t2") + """turn enc4 5
expect ui list.selected == hits
press enc4
wait 100ms
expect log {id}: hello from hits
expect ui bar.crumbs == drum / hits
expect ui block.enc1.label == attack
expect ui block.enc1 == 100
turn enc1 -10
wait 100ms
expect ui block.enc1 == 90
"""),
}


def one(host: Path, kind: str) -> int:
    name, seed, session = KINDS[kind]
    module_id = f"com.example.{name}"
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
        folder = work / name
        for step in (["new", name, "--kind", kind, str(folder)], ["test", str(folder)],
                     ["push", str(folder), "--modules", str(watch)]):
            if subprocess.run(tool + step).returncode != 0:
                print(f"test_module_scaffold: jimos module {' '.join(step)} failed")
                return 1
        script = work / "scaffold.jss"
        script.write_text(f"# the scaffold's {kind}, pushed (tests/test_module_scaffold.py)\n"
                          + f"boot seed {seed}\nwait 100ms\n"
                          + f"expect log loaded {module_id} (sim), isolated\n" + session.format(id=module_id))
        sim = host / "platform" / "sim" / "jimos-sim"
        done = subprocess.run([str(sim), "--modules", str(watch), "--script", str(script)], capture_output=True,
                              text=True, cwd=work)
        if done.returncode != 0:
            sys.stdout.write(done.stdout[-4000:] + done.stderr[-4000:])
            print(f"test_module_scaffold: the {kind}'s session failed")
            return 1
    print(f"test_module_scaffold: {kind}: ok")
    return 0


def main(argv: list[str]) -> int:
    host = Path(argv[1]).resolve() if len(argv) > 1 else ROOT / "build" / "host"
    kinds = argv[2:] or list(KINDS)
    if any(k not in KINDS for k in kinds):
        print(f"test_module_scaffold: a type is one of {', '.join(KINDS)}")
        return 2
    return max(one(host, kind) for kind in kinds)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
