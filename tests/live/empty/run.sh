#!/bin/sh
# A place the owner emptied stays empty across restarts, and a place never filled takes the first of its kind (the
# owner, 2026-12-12; core/os/src/live.c's 'P' record and jim_live_emptied, modules.c's apply_defaults): three
# simulator sessions on one store, with the set "order-a" (tests/modules/CMakeLists.txt: two clocks and a master
# module among its modules).
set -e
sim="$1"
here=$(cd "$(dirname "$0")" && pwd)
store=$(mktemp -d)
trap 'rm -rf "$store"' EXIT
run() {
    "$sim" --seed order-a --store "$store" --script "$here/$1"
}
run 1-empty.jss
run 2-stays.jss
run 3-chosen.jss
