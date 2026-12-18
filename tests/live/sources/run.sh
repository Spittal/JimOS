#!/bin/sh
# Where an installed module came from (issue #104): system/sources, the installers' record (jimos module install,
# the website's), read by a module's help. A first session seeds the store with the core's test modules; then a line
# for test.tone's very file (its CRC from the seed record) and one for test.hit's with another CRC (a file replaced
# since, in disk mode) are written as an installer would; the second session reads each module's help.
set -e
sim="$1"
here=$(cd "$(dirname "$0")" && pwd)
store=$(mktemp -d)
trap 'rm -rf "$store"' EXIT
"$sim" --seed tests --store "$store" --script "$here/1-seed.jss"
crc=$(awk '$1 == "test.tone" { print $3 }' "$store/system/seeded")
test -n "$crc"
printf '# where each module file came from\ntest.tone 1.0.0 %s jimos.biz\ntest.hit 1.0.0 00000000 jimos.biz\n' "$crc" \
    > "$store/system/sources"
"$sim" --seed tests --store "$store" --script "$here/2-help.jss"
