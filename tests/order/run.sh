#!/bin/sh
# One order for modules, everywhere (the owner, 2026-12-12; ADR 0018; audio.c's `listed`): the same modules installed
# in three orders give the same lists and the same filled places. lists.jss is run on the set "order-a", on
# "order-b" (the same modules written into the payload in another order: tests/modules/CMakeLists.txt) and on a store
# whose modules folder holds the same files with no set at all (read in the folder's order, not a payload's). Each
# run passes its own expectations, and what the screen showed (the session's `ui` lines) is the same from all three.
set -e
sim="$1"
here=$(cd "$(dirname "$0")" && pwd)
beside=$(dirname "$sim")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$sim" --seed order-a --script "$here/lists.jss" >"$work/a.txt"
"$sim" --seed order-b --script "$here/lists.jss" >"$work/b.txt"
mkdir -p "$work/store/modules"
for id in tone tone2 tone10 hit hit2 style style2 drumstyle drumstyle2 gain gain.cased gain.named gain2 octave ramp \
    feed feed2 feed3 reel reel2 disc disc2 count card desk desk2 tick tick2 trim; do
    cp "$beside/jmod/test/test.$id.jmod" "$work/store/modules/"
done
"$sim" --seed none --store "$work/store" --script "$here/lists.jss" >"$work/folder.txt"
test -s "$work/a.txt"
cmp "$work/a.txt" "$work/b.txt"
cmp "$work/a.txt" "$work/folder.txt"
