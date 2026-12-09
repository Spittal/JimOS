#!/usr/bin/env python3
"""Tests for the grants the module loader's tool reads and writes (tools/jimos_module_loader.py; ADR 0019's privileges,
ADR 0020's Asked capabilities, E273): the unit's system/privileged, with a store kept in memory. No device.

  python3 -I tools/test_module_grants.py
"""
from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def tool(name: str):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Store:
    def __init__(self, files: dict[str, bytes]):
        self.files = files

    def pull(self, path: str) -> bytes:
        if path not in self.files:
            raise OSError("no such file")
        return self.files[path]

    def push(self, path: str, data: bytes) -> None:
        self.files[path] = data


def main() -> int:
    loader = tool("jimos_module_loader")
    failures = []

    def check(what: str, got, want) -> None:
        if got != want:
            failures.append(f"{what}: got {got!r}, want {want!r}")

    old = (b"# a comment\n"
           b"deadbeef org.jimos.chef\n"                      # the format before E273: privileged
           b"11111111 org.jimos.halo privileged\n"
           b"grant 0123ABCD com.example.notes storage screen-set # both\n"
           b"grant 22222222 com.example.odd storage transport flying\n"  # an Open one, an unknown one: left out
           b"66666666 com.example.bare storage\n"   # a capability where an older JimOS reads privileges: nothing
           b"grant 77777777 com.example.up privileged\n"  # nor privileges on a grant line
           b"123 too.short\n")
    store = Store({loader.GRANTS: old})
    grants = loader.grants_of(store)
    check("the old format is privileged", grants["org.jimos.chef"], ("deadbeef", {"privileged"}))
    check("the word", grants["org.jimos.halo"], ("11111111", {"privileged"}))
    check("capabilities", grants["com.example.notes"], ("0123abcd", {"storage", "screen-set"}))
    check("only what can be granted", grants["com.example.odd"], ("22222222", {"storage"}))
    check("a short CRC isn't a grant", "too.short" in grants, False)
    check("a capability on a privileges line grants nothing", "com.example.bare" in grants, False)
    check("privileges on a grant line grant nothing", "com.example.up" in grants, False)
    check("no file: no grants", loader.grants_of(Store({})), {})

    # a capability added to the same file; another file of that id loses the old one's grants
    loader.with_grant(grants, "com.example.odd", "22222222", {"screen-set"})
    check("added", grants["com.example.odd"], ("22222222", {"storage", "screen-set"}))
    loader.with_grant(grants, "com.example.odd", "33333333", {"storage"})
    check("a new file starts again", grants["com.example.odd"], ("33333333", {"storage"}))
    loader.with_grant(grants, "com.example.new", "44444444", {"privileged"})

    # written as the core writes it, and read back the same; a module granted nothing has no line
    grants["com.example.empty"] = ("55555555", set())
    loader.write_grants(store, grants)
    text = store.files[loader.GRANTS].decode()
    check("its head", text.startswith(loader.GRANTS_HEAD), True)
    check("the old line now says privileged", "deadbeef org.jimos.chef privileged\n" in text, True)
    check("capabilities in the core's order", "grant 0123abcd com.example.notes screen-set storage\n" in text, True)
    for written in text.splitlines():  # what a JimOS before E273 reads as privileges: only what is
        first = written.split()[0] if written.split() else ""
        if len(first) == 8 and all(c in "0123456789abcdef" for c in first):
            check("a line starting with a CRC is privileges", written.endswith(" privileged"), True)
    check("nothing granted: no line", "com.example.empty" in text, False)
    again = loader.grants_of(store)
    del grants["com.example.empty"]
    check("read back", again, grants)

    # --grant: names of the Asked tier the manifest declares
    info = {"id": "com.example.notes", "version": "1.0.0", "crc": "0123abcd", "privileged_asked": False,
            "capabilities": ["log", "storage", "screen-set"], "asked": ["screen-set", "storage"]}
    check("--grant all", loader.wanted_caps(info, ["--grant", "all"]), ["screen-set", "storage"])
    check("--grant one", loader.wanted_caps(info, ["--grant", "storage"]), ["storage"])
    check("no --grant", loader.wanted_caps(info, []), [])
    for bad in ("log", "flying", "storage,transport"):
        try:
            loader.wanted_caps(info, ["--grant", bad])
            failures.append(f"--grant {bad} wasn't refused")
        except SystemExit:
            pass
    try:
        loader.wanted_caps(dict(info, asked=["screen-set"]), ["--grant", "storage"])
        failures.append("--grant of a capability the manifest doesn't declare wasn't refused")
    except SystemExit:
        pass

    # asked against granted, as list and info show it
    check("granted both", loader.granted_line(info, again),
          "isolated  asks: screen-set storage  granted: screen-set storage")
    check("granted one", loader.granted_line(info, {"com.example.notes": ("0123abcd", {"storage"})}),
          "isolated  asks: screen-set storage  granted: storage")
    check("granted none", loader.granted_line(info, {}), "isolated  asks: screen-set storage  granted: none")
    check("another file's", loader.granted_line(info, {"com.example.notes": ("99999999", {"storage"})}),
          "isolated  asks: screen-set storage  granted: none (grants are another file's of this id)")
    check("privileged", loader.granted_line(info, {"com.example.notes": ("0123abcd", {"privileged"})}),
          "privileged  has: screen-set storage")
    check("asks nothing", loader.granted_line(dict(info, asked=[], id="x"), {}), "isolated")

    for f in failures:
        print(f"test_module_grants: FAIL: {f}", file=sys.stderr)
    if not failures:
        print("test_module_grants: ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
