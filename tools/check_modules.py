#!/usr/bin/env python3
"""Every module folder's module.json against its compiled descriptor (ADR 0016 section 1; docs/modules.md).

Each folder under modules/ with a CMakeLists.txt is a module: it must have a valid module.json, and the fields the
descriptor also holds (id, kind, name, abi) must equal the compiled descriptor's, as jimos-module-info prints them
(tools/module_info: the host build linked with every module, never a parse of the C). The descriptor is what the unit
runs; the JSON can't drift from it.

A manifest's keys are checked against its type (tools/mkjmod.py's TYPES: the one table of what each type may set), and
docs/modules.md's "The manifest by type" must be what that table writes (--write-docs writes it).

usage: check_modules.py INFO_PROGRAM [DIR...]    check every module folder (or the DIRs named)
       check_modules.py --write-docs             docs/modules.md's "The manifest by type" from the tools' table
       check_modules.py --self-test              the checks against broken manifests
"""
from __future__ import annotations

import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MODULES = ROOT / "modules"

SCHEMA = 1
DOCS = ROOT / "docs" / "to-be-replaced" / "modules.md"
DOCS_BEGIN = "<!-- the manifest by type: written by tools/check_modules.py --write-docs from tools/mkjmod.py -->"
DOCS_END = "<!-- the manifest by type: end -->"
NAME_MAX = 12          # JIM_NAME_MAX (jim/module.h)
DESCRIPTION_MAX = 160  # ADR 0016
REQUIRED = ("schema", "id", "version", "kind", "abi", "name", "description", "license", "authors")
WARNINGS: list[str] = []  # what the last check advises against without failing (a privilege not needed)
ID = re.compile(r"^[a-z][a-z0-9-]*(\.[a-z0-9_-]+)+$")
SEMVER = re.compile(r"^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)(-[0-9A-Za-z.-]+)?(\+[0-9A-Za-z.-]+)?$")
SCREEN = re.compile(r"^[a-z0-9][a-z0-9_-]*\.png$")  # a file in the module's folder, no path
SPDX = re.compile(r"^[A-Za-z0-9.+-]+( (AND|OR|WITH) [A-Za-z0-9.+-]+)*$")


def mkjmod():
    """tools/mkjmod.py (the module file's format, and the capabilities it knows), beside this file."""
    import importlib.util
    spec = importlib.util.spec_from_file_location("mkjmod", Path(__file__).resolve().parent / "mkjmod.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def descriptors(info_program: str | Path) -> dict[str, dict]:
    """The compiled descriptors, by folder name."""
    done = subprocess.run([str(info_program)], capture_output=True, text=True)
    if done.returncode != 0:
        raise SystemExit(f"check_modules: {info_program} failed:\n{done.stderr}")
    return {d["dir"]: d for d in json.loads(done.stdout)}


def module_dirs() -> list[Path]:
    return sorted(p.parent for p in MODULES.glob("*/CMakeLists.txt"))


def check_manifest(manifest: object, descriptor: dict | None, where: str) -> list[str]:
    """What is wrong with one manifest, as messages naming `where`; descriptor None: no compiled module to compare."""
    problems: list[str] = []

    def bad(text: str) -> None:
        problems.append(f"{where}: {text}")

    if not isinstance(manifest, dict):
        return [f"{where}: not a JSON object"]
    for key in REQUIRED:
        if key not in manifest:
            bad(f"'{key}' is missing")
    kinds = tuple(mkjmod().TYPES)
    problems.extend(f"{where}: {p}" for p in mkjmod().type_problems(manifest))  # its type's keys, and no other
    m = manifest
    if "schema" in m and m["schema"] != SCHEMA:
        bad(f"schema is {m['schema']!r}, must be {SCHEMA}")
    if "id" in m and not (isinstance(m["id"], str) and ID.match(m["id"])):
        bad(f"id {m['id']!r} is not reverse-DNS in lower case (org.example.name)")
    if "version" in m and not (isinstance(m["version"], str) and SEMVER.match(m["version"])):
        bad(f"version {m['version']!r} is not semver (1.2.0)")
    if "kind" in m and m["kind"] not in kinds:
        bad(f"kind {m['kind']!r} is not one of {', '.join(kinds)}")
    if "abi" in m and (not isinstance(m["abi"], int) or isinstance(m["abi"], bool)):
        bad(f"abi {m['abi']!r} is not a number")
    if "name" in m and not (isinstance(m["name"], str) and 0 < len(m["name"]) <= NAME_MAX):
        bad(f"name {m.get('name')!r} must be 1 to {NAME_MAX} characters (JIM_NAME_MAX)")
    if "description" in m:
        d = m["description"]
        if not (isinstance(d, str) and d.strip() and "\n" not in d):
            bad("description must be one line of text")
        elif len(d) > DESCRIPTION_MAX:
            bad(f"description is {len(d)} characters, at most {DESCRIPTION_MAX}")
    if "license" in m and not (isinstance(m["license"], str) and SPDX.match(m["license"])):
        bad(f"license {m['license']!r} is not an SPDX identifier (MIT)")
    if "authors" in m:
        a = m["authors"]
        if not (isinstance(a, list) and a and all(isinstance(x, str) and x.strip() for x in a)):
            bad("authors must be a list of names, at least one")
    if "screen" in m and not (isinstance(m["screen"], str) and SCREEN.match(m["screen"])):
        bad(f"screen {m['screen']!r} must name a PNG in the module's folder (screen.png)")
    if "cpu" in m:
        c = m["cpu"]
        if not (isinstance(c, dict) and isinstance(c.get("average"), dict) and isinstance(c.get("worst"), dict)):
            bad("cpu must hold an 'average' and a 'worst' block (ADR 0016 section 4)")
    if "bulk_min" in m:
        b = m["bulk_min"]
        if not isinstance(b, int) or isinstance(b, bool) or b <= 0:
            bad(f"bulk_min {b!r} must be a positive number of bytes")
        elif descriptor is not None and b > descriptor["bulk_size"]:
            bad(f"bulk_min {b} is more than the descriptor's bulk_size {descriptor['bulk_size']}")
    if "capabilities" in m:  # ADR 0020: the services it may be given; tools/mkjmod.py's table of them
        problems.extend(f"{where}: {p}" for p in mkjmod().capability_problems(m))
    if "privileged" in m and m["privileged"] is not True:
        bad(f"privileged {m['privileged']!r}: true runs the module outside isolation (ADR 0019); leave it out "
            "otherwise")
    if "privileged_reason" in m:  # optional: why it must be privileged, shown to the owner at install
        r = m["privileged_reason"]
        if not isinstance(r, str) or not r.strip() or len(r) > DESCRIPTION_MAX:
            bad(f"privileged_reason must be 1 to {DESCRIPTION_MAX} characters of text")
        elif m.get("privileged") is not True:
            bad('privileged_reason without "privileged": true')
    if descriptor is not None and isinstance(m.get("kind"), str):
        mk = mkjmod()
        warning = mk.privileged_warning(m, m["kind"])
        if warning:
            WARNINGS.append(f"{where}: warning: {warning}")
    if descriptor is not None:
        for key, theirs in (("id", descriptor["id"]), ("kind", descriptor["kind"]), ("name", descriptor["name"]),
                            ("abi", descriptor["abi"])):
            if key in m and m[key] != theirs:
                bad(f"{key} is {m[key]!r} but the compiled descriptor ({descriptor['symbol']}) says {theirs!r}")
        if "params" in descriptor:  # what its type needs, the core's rule (ADR 0020, section 4; E324)
            has = {f: descriptor[k] for f, k in (("init", "init"), ("handle_event", "handle_event"),
                                                  ("process", "process"), ("draw", "draws"), ("notes", "notes"),
                                                  ("modulate", "modulate")) if k in descriptor}
            for p in mkjmod().descriptor_problems(descriptor["kind"], has, descriptor["params"]):
                bad(f"the core would refuse its descriptor: {p}")
        if descriptor["abi"] != descriptor["core_abi"]:
            bad(f"the descriptor is built for ABI {descriptor['abi']}, the core is ABI {descriptor['core_abi']} "
                "(JIM_MODULE_ABI_VERSION)")
    return problems


def load_manifest(folder: Path) -> tuple[object, list[str]]:
    path = folder / "module.json"
    where = str(path.relative_to(ROOT))
    if not path.exists():
        return None, [f"{where}: missing (every module folder has one: docs/modules.md)"]
    try:
        return json.loads(path.read_text()), []
    except json.JSONDecodeError as e:
        return None, [f"{where}: not valid JSON: {e}"]


def check(info_program: str | Path, folders: list[Path] | None = None) -> list[str]:
    compiled = descriptors(info_program)
    every = module_dirs()
    folders = every if folders is None else folders
    problems: list[str] = []
    ids: dict[str, str] = {}
    for folder in every:  # ids are unique across every folder, whichever are checked
        manifest, _ = load_manifest(folder)
        if isinstance(manifest, dict) and isinstance(manifest.get("id"), str):
            if manifest["id"] in ids and folder in folders:
                problems.append(f"modules/{folder.name}/module.json: id {manifest['id']} is also modules/"
                                f"{ids[manifest['id']]}'s")
            ids.setdefault(manifest["id"], folder.name)
    for folder in folders:
        where = f"modules/{folder.name}/module.json"
        descriptor = compiled.get(folder.name)
        if descriptor is None:
            problems.append(f"modules/{folder.name}: no compiled descriptor jim_engine_{folder.name} (is the folder "
                            "in the root CMakeLists.txt, and the host build current?)")
        manifest, errors = load_manifest(folder)
        problems += errors
        if manifest is not None:
            problems += check_manifest(manifest, descriptor, where)
            if isinstance(manifest, dict) and isinstance(manifest.get("screen"), str) and SCREEN.match(manifest["screen"]):
                problems += screen_problems(folder / manifest["screen"], where)
    return problems


def screen_problems(path: Path, where: str) -> list[str]:
    """A module's screen: a PNG of the unit's screen, 320 x 160, at most 512 KB (what a registry takes)."""
    if not path.is_file():
        return [f"{where}: screen {path.name} isn't in the module's folder"]
    head = path.read_bytes()[:24]
    if path.stat().st_size > 512 * 1024 or head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        return [f"{where}: screen {path.name} isn't a PNG of at most 512 KB"]
    size = int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")
    return [] if size == (320, 160) else [f"{where}: screen {path.name} is {size[0]} x {size[1]}; the unit's is 320 x 160"]


def docs_problems() -> list[str]:
    """docs/modules.md's "The manifest by type" against the tools' table (no docs: the SDK, nothing to check)."""
    if not DOCS.exists():
        return []
    text = DOCS.read_text()
    if DOCS_BEGIN not in text or DOCS_END not in text:
        return ["docs/modules.md: the markers of \"The manifest by type\" are missing"]
    have = text.split(DOCS_BEGIN, 1)[1].split(DOCS_END, 1)[0].strip()
    if have != mkjmod().types_markdown().strip():
        return ["docs/modules.md: \"The manifest by type\" isn't what tools/mkjmod.py's table says: run "
                "python3 -I tools/check_modules.py --write-docs"]
    return []


def write_docs() -> int:
    text = DOCS.read_text()
    if DOCS_BEGIN not in text or DOCS_END not in text:
        print("docs/modules.md: the markers are missing")
        return 1
    head, rest = text.split(DOCS_BEGIN, 1)
    tail = rest.split(DOCS_END, 1)[1]
    DOCS.write_text(head + DOCS_BEGIN + "\n" + mkjmod().types_markdown() + DOCS_END + tail)
    print("docs/modules.md: \"The manifest by type\" written")
    return 0


def self_test() -> int:
    descriptor = {"symbol": "jim_engine_x", "id": "org.jimos.x", "kind": "synth", "name": "x", "abi": 1,
                  "core_abi": 1, "bulk_size": 100}
    good = {"schema": 1, "id": "org.jimos.x", "version": "1.0.0", "kind": "synth", "abi": 1, "name": "x",
            "description": "A test.", "license": "MIT", "authors": ["JimOS contributors"]}
    cases = [
        ({}, None),
        ({"id": "org.jimos.y"}, "compiled descriptor"),
        ({"kind": "effect"}, "compiled descriptor"),
        ({"name": "y"}, "compiled descriptor"),
        ({"abi": 2}, "compiled descriptor"),
        ({"version": "1.0"}, "semver"),
        ({"kind": "drum"}, "compiled descriptor"),
        ({"kind": "piano"}, "not one of"),
        ({"master-bus": True}, "unknown field"),  # E300: E280's effect settings are gone, for every type
        ({"effect-list": False}, "unknown field"),
        ({"name": "much too long a name"}, "JIM_NAME_MAX"),
        ({"description": "x" * 161}, "at most 160"),
        ({"schema": 2}, "schema"),
        ({"license": ""}, "SPDX"),
        ({"authors": []}, "authors"),
        ({"bulk_min": 200}, "bulk_size"),
        ({"bulk_min": 0}, "positive"),
        ({"colour": "red"}, "unknown field"),
        ({"id": "Sine"}, "reverse-DNS"),
        ({"cpu": 5}, "cpu"),
        ({"privileged": True}, None),  # a synth that needn't be: a warning, not a problem
        ({"privileged": False}, "privileged"),
        ({"privileged": "yes"}, "privileged"),
        ({"privileged": True, "privileged_reason": "It must."}, None),
        ({"privileged": True, "privileged_reason": ""}, "privileged_reason"),
        ({"privileged_reason": "It must."}, "privileged_reason without"),
    ]
    failures = 0
    WARNINGS.clear()
    # E285: a multitrack, a mixer and a recorder run isolated on the tracks and album services; E288: a utility too. No kind
    # needs privileges: none is a problem without them, each is warned about with them.
    for kind in ("multitrack", "mixer", "recorder", "utility"):
        if check_manifest({**good, "kind": kind}, {**descriptor, "kind": kind}, "case") or WARNINGS:
            failures += 1
            print(f"self-test: a {kind} that doesn't declare privileged is a problem or a warning")
        WARNINGS.clear()
        if check_manifest({**good, "kind": kind, "privileged": True}, {**descriptor, "kind": kind}, "case") or \
                len(WARNINGS) != 1:
            failures += 1
            print(f"self-test: a privileged {kind} isn't exactly a warning")
        WARNINGS.clear()
    if check_manifest({**good, "privileged": True}, descriptor, "case") or len(WARNINGS) != 1:
        failures += 1
        print("self-test: a privileged synth isn't exactly a warning")
    WARNINGS.clear()
    for change, expect in cases:
        problems = check_manifest({**good, **change}, descriptor, "case")
        ok = not problems if expect is None else any(expect in p for p in problems)
        if not ok:
            failures += 1
            print(f"self-test: {change}: expected {expect or 'no problem'}, got {problems}")
    missing = dict(good)
    del missing["license"]
    if not any("'license' is missing" in p for p in check_manifest(missing, descriptor, "case")):
        failures += 1
        print("self-test: a missing field passed")
    effect = {**descriptor, "kind": "effect"}
    for change, expect in (({}, None), ({"master-bus": True}, "unknown field 'master-bus'"),
                           ({"effect-list": False}, "unknown field 'effect-list'"),
                           ({"effect-list": True}, "no settings of its own")):
        problems = check_manifest({**good, "kind": "effect", **change}, effect, "case")
        if (not problems) != (expect is None) or (expect and not any(expect in p for p in problems)):
            failures += 1
            print(f"self-test: an effect with {change}: expected {expect or 'no problem'}, got {problems}")
    second = {**descriptor, "kind": "master"}
    if check_manifest({**good, "kind": "master"}, second, "case"):
        failures += 1
        print("self-test: a master is a problem")
    if not check_manifest(good, {**descriptor, "abi": 2, "core_abi": 1}, "case"):
        failures += 1
        print("self-test: a descriptor built for another ABI passed")
    # E324 (ADR 0020, section 4): what a type doesn't need may be absent; what it needs, and a name given, may not be
    bare = {"params": [None] * 8, "init": True, "handle_event": True, "process": False, "draws": False,
            "notes": False, "modulate": False}
    for kind, change, expect in (
            ("note", {"notes": True}, None), ("modulator", {"modulate": True}, None),
            ("note", {}, "needs notes"), ("modulator", {"process": True}, "needs modulate"),
            ("synth", {}, "needs process"), ("clock", {}, "needs process"), ("effect", {"process": True}, None),
            ("synth", {"process": True, "params": ["level"] + [None] * 7}, None),
            ("synth", {"process": True, "params": ["level", "-"] + [None] * 6}, 'named "-"'),
            ("synth", {"process": True, "params": [""] + [None] * 7}, "empty or over 12"),
            ("synth", {"process": True, "init": False}, "init and handle_event"),
            ("utility", {}, None), ("synth-expression", {}, "draw or a named first"),
            ("synth-expression", {"params": ["mode"] + [None] * 7}, None)):
        d = {**descriptor, **bare, **change, "kind": kind}
        problems = check_manifest({**good, "kind": kind}, d, "case")
        ok = not problems if expect is None else any(expect in p for p in problems)
        if not ok:
            failures += 1
            print(f"self-test: a {kind} descriptor with {change}: expected {expect or 'no problem'}, got {problems}")
    WARNINGS.clear()
    return failures


def main(argv: list[str]) -> int:
    if argv[1:2] == ["--self-test"]:
        failures = self_test()
        print(f"module manifests: self-test {'failed' if failures else 'passed'}")
        return 1 if failures else 0
    if argv[1:2] == ["--write-docs"]:
        return write_docs()
    if len(argv) < 2:
        print(__doc__)
        return 2
    folders = None
    if argv[2:]:
        folders = [Path(a).resolve() for a in argv[2:]]
    WARNINGS.clear()
    problems = check(argv[1], folders) + (docs_problems() if folders is None else [])
    for p in problems + WARNINGS:
        print(p)
    count = len(folders) if folders is not None else len(module_dirs())
    print(f"module manifests: {count} checked, {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
