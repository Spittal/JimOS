#!/bin/bash
# Disk mode's disk against macOS's own FAT driver (docs/plans/disk-mode.md, stage 2). macOS only.
#
#   tools/disk_mac_test.sh
#
# Builds a filesystem from a set of files (tests/disk_mac.c), starts disk mode and writes the volume as a raw image;
# macOS attaches it (hdiutil, at a mount point in a temporary folder), fsck_msdos checks it, the files must be the
# originals; then a session as a user's: files copied in, renamed, moved, deleted, edited in place and appended to, a
# folder renamed; the volume is detached and checked again. The disk then gets the changed sectors (shuffled) and
# commits; the filesystem must hold exactly what macOS showed, and the next session's volume must check clean and show
# the same.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
same_files() { python3 -I "$ROOT/tools/same_files.py" "$1" "$2"; }

if [ "${1:-}" = session ]; then
    W="$2"
    IMG="$W/disk.img"
    check() { # fsck_msdos over the image, not mounted
        local dev
        dev=$(hdiutil attach -imagekey diskimage-class=CRawDiskImage -nomount "$1" | awk 'NR==1{print $1}')
        local out rc=0
        out=$(fsck_msdos -n "$dev" 2>&1) || rc=$?
        hdiutil detach "$dev" >/dev/null
        echo "$out" | sed 's/^/    fsck: /'
        if [ $rc -ne 0 ] || echo "$out" | grep -qiE "fix|corrupt|error|invalid"; then
            echo "disk_mac_test: fsck_msdos found a problem"
            return 1
        fi
    }
    check "$IMG"
    mkdir -p "$W/mnt"
    hdiutil attach -imagekey diskimage-class=CRawDiskImage -mountpoint "$W/mnt" "$IMG" >/dev/null
    M="$W/mnt"
    echo "  mounted: $(df -h "$M" | awk 'NR==2{print $2" size, "$4" free"}')"
    same_files "$W/files" "$M"
    echo "  the volume holds the files"
    # a user's session
    cp "$W/new/fresh.wav" "$M/samples/"
    mkdir "$M/new folder"
    cp "$W/new/small.txt" "$M/new folder/"
    mv "$M/user/notes.txt" "$M/new folder/notes moved.txt"
    # by the name as listed (as Finder does): after a walk opened the files by their listed names, macOS's FAT driver
    # can't find this one by its composed spelling, on a volume it made itself too (2026-12-06)
    mv "$M/names/$(ls "$M/names" | grep -v Tab)" "$M/names/renamed é.txt"
    rm "$M/samples/kick.wav"
    dd if="$W/new/patch.bin" of="$M/album/side a.aif" bs=65536 seek=16 conv=notrunc 2>/dev/null
    printf 'appended line\n' >> "$M/user/log.txt"
    mv "$M/deep/a" "$M/deep/z"
    mv "$M/samples/hat.aif" "$M/samples/hat.tmp" && mv "$M/user/log.txt" "$M/samples/hat.aif" &&
        mv "$M/samples/hat.tmp" "$M/user/log.txt"
    mkdir "$M/empty"
    sync
    mkdir -p "$W/expected"
    rsync -a --exclude '.*' "$M/" "$W/expected/"
    hdiutil detach "$M" >/dev/null
    echo "  session done; the volume checked again:"
    check "$IMG"
    exit 0
fi

(cd "$ROOT" && cmake --build --preset host --target disk_mac >/dev/null)
W=$(mktemp -d /tmp/disk_mac.XXXXXX)
trap 'hdiutil detach "$W/mnt" >/dev/null 2>&1 || true' EXIT
mkdir -p "$W/files/samples" "$W/files/user" "$W/files/album" "$W/files/names" "$W/files/deep/a/b/c" "$W/new"
head -c 300000 /dev/urandom > "$W/files/samples/kick.wav"
head -c 2000000 /dev/urandom > "$W/files/samples/hat.aif"
head -c 8000000 /dev/urandom > "$W/files/album/side a.aif"
printf 'some notes\n' > "$W/files/user/notes.txt"
printf 'first line\n' > "$W/files/user/log.txt"
: > "$W/files/user/empty.txt"
printf 'umlaut\n' > "$W/files/names/über café.txt"
printf 'tab\n' > "$W/files/names/Tab.txt"
head -c 40000 /dev/urandom > "$W/files/deep/a/b/c/d.bin"
head -c 6000000 /dev/urandom > "$W/new/fresh.wav"
printf 'small\n' > "$W/new/small.txt"
head -c 65536 /dev/urandom > "$W/new/patch.bin"
"$ROOT/build/host/tests/disk_mac" "$W/files" "$W/disk.img" "$W/out" "'$0' session '$W'"
same_files "$W/expected" "$W/out"
echo "  the filesystem holds what macOS showed"
dev=$(hdiutil attach -imagekey diskimage-class=CRawDiskImage -nomount "$W/disk.img.2" | awk 'NR==1{print $1}')
fsck_msdos -n "$dev" | sed 's/^/    fsck: /'
hdiutil detach "$dev" >/dev/null
mkdir -p "$W/mnt2"
hdiutil attach -imagekey diskimage-class=CRawDiskImage -mountpoint "$W/mnt2" "$W/disk.img.2" >/dev/null
same_files "$W/expected" "$W/mnt2"
hdiutil detach "$W/mnt2" >/dev/null
echo "  the next session's volume checks clean and shows the same"
rm -rf "$W"
echo "disk_mac_test: ok"
