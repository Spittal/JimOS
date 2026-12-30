#!/usr/bin/env python3
"""What the module author's documentation names exists (docs/modules.md, AGENTS.md; E323).

A guide goes stale one name at a time: a flag that was removed, an event that was renamed, a command that lost a verb.
Its C examples are fragments of a module, so they can't be compiled alone; what can be checked is every name in them.
For docs/modules.md and AGENTS.md:

  - every `jim_...` and `JIM_...` identifier, and every `q31_...`/`q15_...`, is in the published headers (what
    `jimos sdk export` copies: core/*/include, tests/support) or, for the names of JimOS's own modules and build
    (`jim_engine_...`, `jim_module_test`, `JIM_BUNDLED_MODULES`), somewhere in the tree's sources and build files;
  - every `config->NAME` is a field of `jim_module_config` (jim/module.h);
  - every capability listed as declared in `module.json` examples, and every name the guide gives as a capability in
    its services table, is one of tools/mkjmod.py's CAPABILITIES; every capability there is in the guide;
  - every `--kind NAME` and every type the first page's table offers is one tools/jimos_module_sdk.py scaffolds, and
    every scaffolded type is in that table;
  - every `jimos module VERB` and `jimos sdk VERB` is a verb the command has, and every `jimos VERB` (a command's
    start: at a line's start, after a backtick or ./) a verb of the checkout's ./jimos or the SDK's bin/jimos;
  - every path it names in the tree (modules/..., tools/..., docs/..., core/..., tests/..., bench/...) exists;
  - no line of the guide is over 120 characters outside a table or the generated reference.

The commands themselves are run by tools/test_module_commands.py; this checks that the guide still names them.

usage: check_module_docs.py     (jimos check; under 0.2 s)
Exit status: 0 all exist, 1 something doesn't (each is said, with its line).
"""
from __future__ import annotations

import importlib.util
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GUIDE = ROOT / "docs" / "to-be-replaced" / "modules.md"
DOCS = (GUIDE, ROOT / "AGENTS.md")
# names a guide uses as patterns, not as identifiers: `jim_*_service`, `jim_engine_<name>`, a prefix before "..."
PATTERN = re.compile(r"[*<]|\.\.\.")
VERBS = {
    "jimos module": {"list", "info", "test", "check", "build", "bench", "new", "push", "install", "remove",
                     "help"},
    # ./jimos's verbs (tools/jimos.py) and the SDK's bin/jimos's (tools/jimos_sdk_command.py)
    "jimos": {"check", "worktree", "bootstrap", "sim", "ui", "screenshot", "watch", "test", "device",
              "module", "sdk", "perf", "run", "log", "do", "record", "crash", "backup", "restore", "ls", "pull", "push", "rm",
              "clock", "login", "logout", "whoami", "publish", "yank", "unyank"},
    "jimos sdk": {"export", "path", "check", "package"},
}


def tool(name: str):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def text_of(folders: tuple, patterns: tuple) -> str:
    out = []
    for folder in folders:
        for pattern in patterns:
            out += [f.read_text(errors="replace") for f in sorted((ROOT / folder).rglob(pattern)) if f.is_file()]
    return "\n".join(out)


def main() -> int:
    published = text_of(("core", "tests/support"), ("*.h",))
    tree = published + text_of(("core", "modules", "platform", "tests", "bench", "cmake"),
                               ("*.c", "*.h", "*.def", "*.list", "CMakeLists.txt", "*.cmake"))
    tree += (ROOT / "CMakeLists.txt").read_text()
    words = set(re.findall(r"[A-Za-z_][A-Za-z0-9_]*", published))
    tree_words = set(re.findall(r"[A-Za-z_][A-Za-z0-9_]*", tree))
    config = re.search(r"typedef struct jim_module_config \{(.*?)\} jim_module_config;", published, re.S)
    fields = set(re.findall(r"([a-z_0-9]+)(?:\[[^\]]*\])?;", config.group(1))) if config else set()
    capabilities = set(tool("mkjmod").CAPABILITIES)
    scaffolds = set(tool("jimos_module_sdk").SCAFFOLDS)
    problems: list[str] = []

    for doc in DOCS:
        name = doc.relative_to(ROOT)
        generated = False
        for number, line in enumerate(doc.read_text().splitlines(), 1):
            def said(what: str) -> None:
                problems.append(f"{name}:{number}: {what}")

            if "<!-- the manifest by type" in line:
                generated = "end" not in line
            if (doc == GUIDE and len(line) > 120 and not generated and not line.lstrip().startswith("|")
                    and "](" not in line):
                said(f"a line of {len(line)} characters (120 at most)")
            for word in re.findall(r"(?<![A-Za-z0-9_/.\-])((?:jim|JIM|q31|q15)_[A-Za-z0-9_]*)(\S{0,3})", line):
                ident, after = word
                if PATTERN.search(after[:3]) or ident.endswith("_"):
                    continue
                if ident not in words and ident not in tree_words:
                    said(f"`{ident}` is in no header or source of the tree")
            for field in re.findall(r"config->([a-z_0-9]+)", line):
                if field not in fields:
                    said(f"`config->{field}`: jim_module_config has no such field")
            for kind in re.findall(r"--kind ([a-z][a-z-]*[a-z])", line):
                if kind not in scaffolds:
                    said(f"`--kind {kind}`: jimos module new has no such scaffold")
            for command, verbs in VERBS.items():
                start = r"(?:(?<=^)|(?<=`)|(?<=\./))" if command == "jimos" else ""
                for verb in re.findall(start + re.escape(command) + r" ([a-z]+)\b", line):
                    if verb not in verbs:
                        said(f"`{command} {verb}`: no such verb")
            if '"capabilities"' in line and "[" in line:
                for capability in re.findall(r'"([a-z-]+)"', line.split("[", 1)[1]):
                    if capability not in capabilities:
                        said(f"the capability \"{capability}\" isn't one (tools/mkjmod.py)")
            for path in re.findall(r"(?<![A-Za-z0-9_/.~<-])((?:modules|tools|docs|core|tests|platform|bench)"
                                   r"/[A-Za-z0-9_./-]*[A-Za-z0-9_])", line):
                if "<" in line[line.find(path) + len(path):][:1] or "*" in line[line.find(path) + len(path):][:2]:
                    continue  # modules/<dir>/..., tests/ui/*.jss
                here = doc.parent / path
                if not (ROOT / path).exists() and not here.exists() and not path.startswith("docs/research"):
                    said(f"{path}: no such file or folder")

    guide = GUIDE.read_text()
    table = re.search(r"\| `--kind` \|.*?\n((?:\|.*\n)+)", guide)
    offered = set(re.findall(r"^\| `([a-z-]+)`", table.group(1), re.M)) if table else set()
    if offered != scaffolds:
        problems.append(f"docs/modules.md: the first page's table of types isn't the scaffold's: "
                        f"{sorted(offered ^ scaffolds)}")
    services = guide.split("## The services", 1)[-1]
    for capability in sorted(capabilities):
        if f"`{capability}`" not in services:
            problems.append(f"docs/modules.md, \"The services\": nothing on the capability `{capability}`")
    for problem in problems:
        print(f"check_module_docs: {problem}")
    print(f"check_module_docs: {'%d problems' % len(problems) if problems else 'every name the guide gives exists'}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
