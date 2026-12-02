#!/usr/bin/env bash
# A git worktree for a parallel agent (docs/parallel.md): ../jimos-NAME on a new branch lane/NAME from main, with
# links to this checkout's git-ignored .cache (the Blackfin toolchain, op1emu), local (TE material the emulator
# gate needs; SAFETY.md S6: never committed) and docs/research. The agent's name, for the unit's claim, is the
# worktree's directory name (jimos-NAME) unless JIMOS_AGENT says otherwise.
#
# usage: scripts/worktree.sh NAME          create it (NAME: a lane or module, e.g. core, drums)
#        scripts/worktree.sh --remove NAME  remove it (its branch stays; delete it once merged)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
if [[ "${1:-}" == "--remove" ]]; then
  name="${2:?usage: scripts/worktree.sh --remove NAME}"
  git -C "$ROOT" worktree remove "$ROOT/../jimos-$name"
  echo "removed ../jimos-$name (branch lane/$name kept)"
  exit 0
fi
name="${1:?usage: scripts/worktree.sh NAME}"
[[ "$name" =~ ^[a-z0-9][a-z0-9-]*$ ]] || { echo "NAME: lower case letters, digits and -" >&2; exit 2; }
dir="$ROOT/../jimos-$name"
git -C "$ROOT" worktree add -b "lane/$name" "$dir" main
for link in .cache local docs/research; do
  if [[ -e "$ROOT/$link" ]]; then
    ln -s "$ROOT/$link" "$dir/$link"
  fi
done
# The links must never be committed: check git ignores them.
for link in .cache local docs/research; do
  if [[ -L "$dir/$link" ]] && ! git -C "$dir" check-ignore -q "$link"; then
    echo "worktree: $link is not ignored by git: fix .gitignore before working there" >&2
    exit 1
  fi
done
dir="$(cd "$dir" && pwd)"
cat <<MSG
worktree: $dir on branch lane/$name
  its agent's name for the unit's claim: jimos-$name (\`jimos device status\`)
  start: cd $dir && scripts/check.sh
  read docs/parallel.md first: the lanes, who owns which files, and the unit's claim
MSG
