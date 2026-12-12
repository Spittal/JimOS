#!/bin/sh
# The saved setup decides which module fills a fixed place (the owner, 2026-12-12; core/os/src/live.c's
# jim_live_names, modules.c's apply_defaults): five simulator sessions on one store, with the set "places"
# (platform/sim/CMakeLists.txt): two modules of each fixed place's kind. Between sessions, module files are removed
# from and copied into the store's modules folder, as the owner does in disk mode.
set -e
sim="$1"
here=$(cd "$(dirname "$0")" && pwd)
twins=$(dirname "$sim")/jmod/test/twin
store=$(mktemp -d)
aside=$(mktemp -d)
trap 'rm -rf "$store" "$aside"' EXIT
run() {
    "$sim" --seed places --store "$store" --script "$here/$1"
}
run 1-choose.jss
run 2-kept.jss
mv "$store"/modules/test.twin.*.jmod "$store"/modules/org.jimos.toad.jmod "$store"/modules/org.jimos.drumsampler.jmod \
   "$store"/modules/org.jimos.input.line.jmod "$aside"/
run 3-gone.jss
mv "$aside"/*.jmod "$store"/modules/
run 4-back.jss
for kind in tape mixer recorder metronome; do
    rm "$store"/modules/test.twin.$kind.jmod "$store"/modules/org.jimos.$kind.jmod
done
run 5-none.jss
