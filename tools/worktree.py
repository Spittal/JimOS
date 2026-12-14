#!/usr/bin/env python3
"""jimos worktree: a git worktree for a parallel agent (docs/parallel.md).

  jimos worktree NAME            ../jimos-NAME on a new branch lane/NAME from main (NAME: a lane or module, e.g. core,
                                 drums), with links to this checkout's git-ignored .cache (the Blackfin toolchain),
                                 local (TE material and the data sheets; SAFETY.md S6: never committed) and
                                 docs/research
  jimos worktree --remove NAME   remove it (its branch stays; delete it once merged)

The agent's name, for the unit's claim, is the worktree's directory name (jimos-NAME) unless JIMOS_AGENT says otherwise.
"""
from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LINKS = (".cache", "local", "docs/research")
USAGE = "usage: jimos worktree NAME | jimos worktree --remove NAME"


def git(*args: str, cwd: Path = ROOT) -> int:
    return subprocess.run(["git", "-C", str(cwd), *args]).returncode


def main(args: list[str]) -> int:
    if args[:1] in (["-h"], ["--help"]):
        print(__doc__)
        return 0
    remove = args[:1] == ["--remove"]
    names = args[1:] if remove else args
    if len(names) != 1:
        print(USAGE, file=sys.stderr)
        return 2
    name = names[0]
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]*", name):
        print("NAME: lower case letters, digits and -", file=sys.stderr)
        return 2
    folder = ROOT.parent / f"jimos-{name}"
    if remove:
        if status := git("worktree", "remove", str(folder)):
            return status
        print(f"removed ../jimos-{name} (branch lane/{name} kept)")
        return 0
    if status := git("worktree", "add", "-b", f"lane/{name}", str(folder), "main"):
        return status
    for link in LINKS:
        if (ROOT / link).exists():
            (folder / link).symlink_to(ROOT / link)
    # The links must never be committed: check git ignores them.
    for link in LINKS:
        if (folder / link).is_symlink() and git("check-ignore", "-q", link, cwd=folder) != 0:
            print(f"worktree: {link} is not ignored by git: fix .gitignore before working there", file=sys.stderr)
            return 1
    folder = folder.resolve()
    print(f"worktree: {folder} on branch lane/{name}\n"
          f"  its agent's name for the unit's claim: jimos-{name} (`jimos device status`)\n"
          f"  start: cd {folder} && ./jimos check\n"
          f"  read docs/parallel.md first: the lanes, who owns which files, and the unit's claim")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
