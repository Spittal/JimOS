#!/usr/bin/env python3
"""The SDK's `jimos` (DIR/bin/jimos): the same verbs as a JimOS checkout's ./jimos, for what an author has.

  jimos module new|build|test|push|install|remove|info ...   a module in its own folder (tools/jimos_module_sdk.py)
  jimos ui|screenshot|sim|watch|log|do|record ...             the simulator and the unit
  jimos login|logout|whoami|publish|yank|unyank ...           the registry, jimos.biz (tools/jimos_registry.py)

`jimos --help` has every one.
"""
from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOP = ("ui", "screenshot", "sim", "watch", "log", "do", "record")
REGISTRY = ("login", "logout", "whoami", "publish", "yank", "unyank")


def tool(name: str):
    spec = importlib.util.spec_from_file_location(name, HERE / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main(args: list[str]) -> int:
    if not args or args[0] in ("-h", "--help", "help"):
        return tool("jimos_module_sdk").main(args[:1])  # its usage names every verb, and this SDK's JimOS
    verb, rest = args[0], args[1:]
    if verb in ("-V", "--version", "version"):  # this SDK's JimOS, its commit and module ABI (sdk.json)
        import json
        sdk = json.loads((HERE.parent / "sdk.json").read_text())
        print(f"jimos {sdk['version']} ({sdk['jimos']}, module ABI {sdk['abi']})")
        return 0
    if verb == "module":
        if rest and rest[0] in TOP:
            print(f"jimos: `jimos {rest[0]}`, not `jimos module {rest[0]}`", file=sys.stderr)
            return 2
        return tool("jimos_module_sdk").main(rest)
    if verb in TOP:
        return tool("jimos_module_sdk").main(args)
    if verb in REGISTRY:
        return tool("jimos_registry").main(args)
    if verb in ("new", "build", "test", "push", "install", "remove", "info"):
        print(f"jimos: `jimos module {verb}`: a module's verbs are under `module`", file=sys.stderr)
        return 2
    print(f"jimos: no command '{verb}' (jimos --help)", file=sys.stderr)
    return 2


# A compiler's search paths from the environment: the Blackfin compiler obeys them too, and a Mac's headers in them
# break the unit's build (Homebrew's test sets CPATH to the macOS SDK's, E425). The SDK's builds name their own.
COMPILER_PATHS = ("CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "OBJC_INCLUDE_PATH", "LIBRARY_PATH",
                  "GCC_EXEC_PREFIX", "COMPILER_PATH")

if __name__ == "__main__":
    import os
    for name in COMPILER_PATHS:
        os.environ.pop(name, None)
    sys.exit(main(sys.argv[1:]))
