"""Two folders hold the same files (tools/disk_mac_test.sh): names compared in Unicode's composed form (macOS's FAT
driver shows decomposed names; the computer's own folders keep them as made), contents by SHA-256, folders by name; the
computer's metadata (names from '.') left out.

Usage: python3 -I tools/same_files.py A B
"""

import hashlib
import os
import sys
import unicodedata


def tree(root):
    out = {}
    for d, dirs, files in os.walk(root):
        dirs[:] = [x for x in dirs if not x.startswith(".")]
        rel = os.path.relpath(d, root)
        for x in dirs:
            out[unicodedata.normalize("NFC", os.path.normpath(os.path.join(rel, x)))] = "dir"
        for x in files:
            if x.startswith("."):
                continue
            with open(os.path.join(d, x), "rb") as f:
                digest = hashlib.sha256(f.read()).hexdigest()
            out[unicodedata.normalize("NFC", os.path.normpath(os.path.join(rel, x)))] = digest
    return out


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    a, b = tree(sys.argv[1]), tree(sys.argv[2])
    for k in sorted(set(a) | set(b)):
        if a.get(k) != b.get(k):
            print(f"  differs: {k}: {a.get(k, 'missing')[:12]} / {b.get(k, 'missing')[:12]}")
    return 0 if a == b else 1


if __name__ == "__main__":
    sys.exit(main())
