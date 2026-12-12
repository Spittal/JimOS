#!/bin/sh
# The setup kept across restarts: two simulator sessions on one store (tests/live/*.jss), with the core's test modules
# (tests/modules: the set "tests").
set -e
sim="$1"
here=$(cd "$(dirname "$0")" && pwd)
store=$(mktemp -d)
trap 'rm -rf "$store"' EXIT
"$sim" --seed tests --store "$store" --script "$here/before.jss"
"$sim" --seed tests --store "$store" --script "$here/after.jss"
