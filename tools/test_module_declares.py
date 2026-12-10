#!/usr/bin/env python3
"""Tests for what the module tools say and send about a module's manifest (tools/jimos_module_loader.py,
tools/mkjmod.py; ADR 0019 and ADR 0020 section 1 as amended 2026-12-09, E276): what a manifest declares is what the
unit gives, nothing is granted, and the owner is told plainly before a file goes in. No device.

  python3 -I tools/test_module_declares.py
"""
from __future__ import annotations

import contextlib
import importlib.util
import io
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def tool(name: str):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main() -> int:
    loader = tool("jimos_module_loader")
    mk = tool("mkjmod")
    failures = []

    def check(what: str, ok: bool) -> None:
        if not ok:
            failures.append(what)

    # what the owner reads before install: privileged first and in capitals, with the reason when there is one
    info = dict(id="com.example.tape2", version="1.0.0", privileged=True, capabilities=["log", "storage"],
                changing=["storage"])
    lines = loader.declares_lines(info, "It writes the tracks.")
    check("privileged is the first line", lines[0].startswith("PRIVILEGED: runs outside isolation: It writes the tracks."))
    check("privileged says what it means", "Nothing fences it" in lines[0] and "restarts the unit" in lines[0])
    check("privileged without a reason", loader.declares_lines(info)[0].startswith("PRIVILEGED: runs outside isolation."))
    check("storage is named with its folder", any(l.startswith("storage:") and "data/com.example.tape2/" in l for l in lines))
    check("the other services on their own line", "services: log" in lines)
    plain = dict(id="com.example.hum", version="1.0.0", privileged=False, capabilities=["log", "screen-set"],
                 changing=["screen-set"])
    lines = loader.declares_lines(plain)
    check("isolated is said", lines[0].startswith("isolated"))
    check("screen-set is named", any(l.startswith("screen-set:") for l in lines))
    check("an isolated module isn't called privileged", not any("PRIVILEGED" in l for l in lines))
    check("the list's word for each", loader.runs_line(info) == "PRIVILEGED  has: storage"
          and loader.runs_line(plain) == "isolated  has: screen-set")

    # the options and verbs that granted are refused aloud, before anything is built or sent
    for args in (["install", "modules/keep", "--grant", "storage"], ["push", "modules/keep", "--privileged"],
                 ["install", "modules/keep", "--privileged"], ["grant", "org.jimos.keep"],
                 ["revoke", "org.jimos.keep"]):
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            status = loader.main(args)
        check(f"{' '.join(args)}: refused with status 2", status == 2 and "is gone" in err.getvalue())

    # the push sends one value, and no tool names the grants file or the values that granted
    check("request 15's one value", loader.MODULE_VALUE == 0x7E57)
    for name in ("jimos_module_loader.py", "jimos_module.py", "jimos.py"):
        text = (ROOT / "tools" / name).read_text()
        check(f"{name}: no 0x7E58 or 0x7E59", "7E58" not in text.upper() and "7E59" not in text.upper())
        check(f"{name}: nothing reads or writes the grants file",
              "system/privileged" not in text.replace("There was a file of grants, system/privileged", ""))
    unit = (ROOT / "platform" / "op1" / "src" / "os_main.c").read_text()
    check("os_main.c: 0x7E57 alone is accepted",
          "if (value != MODULE_VALUE || length != 8u || module_length)" in unit and "#define MODULE_VALUE 0x7E57u" in unit
          and "MODULE_VALUE_PRIVILEGED" not in unit and "MODULE_VALUE_GRANTED" not in unit)
    core = "".join(p.read_text() for p in (ROOT / "core" / "os" / "src").glob("*.c"))
    check("the core neither reads nor writes system/privileged",
          '"system/privileged"' not in core and "JIM_PRIVILEGE_FILE" not in core)

    # the header's request: privileged is bit 0, from the manifest alone; capabilities as declared
    check("requests: privileged", mk.requests_word({"privileged": True}) == 1)
    check("requests: not privileged", mk.requests_word({"capabilities": ["storage"]}) == mk.CAPABILITIES["storage"])
    check("requests: both", mk.requests_word({"privileged": True, "capabilities": ["log", "screen-set"]}) ==
          1 | mk.CAPABILITIES["log"] | mk.CAPABILITIES["screen-set"])
    # what can't run isolated (jim_isolate_unsupported), and the warning for a privilege not needed
    for kind in ("tape", "mixer", "recorder", "utility"):
        check(f"{kind} needs privileges", mk.needs_privileges(kind))
        check(f"{kind}: no warning", mk.privileged_warning({"privileged": True}, kind) is None)
    for kind in ("synth", "effect", "input", "note", "modulator", "clock"):
        check(f"{kind} runs isolated", not mk.needs_privileges(kind))
        check(f"{kind}: warned when privileged", bool(mk.privileged_warning({"privileged": True}, kind)))
        check(f"{kind}: no warning when isolated", mk.privileged_warning({}, kind) is None)
    for flag in (0x10, 0x20, 0x40):
        check(f"flag {flag:#x} needs privileges", mk.needs_privileges("effect", flag))
    check("the other flags don't", not mk.needs_privileges("effect", 0xFFFF & ~0x70))
    isolate = (ROOT / "core" / "os" / "src" / "isolate.c").read_text()
    rule = isolate[isolate.index("jim_isolate_unsupported(const jim_module *m)\n{"):]
    rule = rule[:rule.index("\n}\n")]
    check("mkjmod's rule names isolate.c's kinds and flags",
          all(f"JIM_MODULE_{k.upper()}" in rule for k in mk.PRIVILEGED_KINDS)
          and all(f in rule for f in ("JIM_FLAG_TRACKS", "JIM_FLAG_ALBUM", "JIM_FLAG_LIVE_LOAD")))

    for f in failures:
        print(f"test_module_declares: {f}")
    print(f"module declarations: {'FAILED' if failures else 'passed'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
