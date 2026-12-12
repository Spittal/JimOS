#!/bin/sh
# The saved setup decides which module fills a fixed place (the owner, 2026-12-12; core/os/src/live.c's
# jim_live_names, modules.c's apply_defaults): five simulator sessions on one store, with the set "tests-two"
# (tests/modules/CMakeLists.txt): two of the core's test modules of each fixed place's kind. Between sessions, module files are removed
# from and copied into the store's modules folder, as the owner does in disk mode.
set -e
sim="$1"
here=$(cd "$(dirname "$0")" && pwd)
store=$(mktemp -d)
aside=$(mktemp -d)
trap 'rm -rf "$store" "$aside"' EXIT
run() {
    "$sim" --seed tests-two --store "$store" --script "$here/$1"
}
run 1-choose.jss
run 2-kept.jss
mv "$store"/modules/test.*2.jmod "$aside"/
run 3-gone.jss
mv "$aside"/*.jmod "$store"/modules/
run 4-back.jss
for name in reel desk disc tick; do
    rm "$store"/modules/test.$name.jmod "$store"/modules/test.${name}2.jmod
done
run 5-none.jss
