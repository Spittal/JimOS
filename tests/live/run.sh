#!/bin/sh
# The setup kept across restarts: two simulator sessions on one store (tests/live/*.jss).
set -e
sim="$1"
here=$(cd "$(dirname "$0")" && pwd)
store=$(mktemp -d)
trap 'rm -rf "$store"' EXIT
"$sim" --store "$store" --script "$here/before.jss"
"$sim" --store "$store" --script "$here/after.jss"
