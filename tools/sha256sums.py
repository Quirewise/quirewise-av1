#!/usr/bin/env python3
"""Generate or verify a SHA256SUMS manifest for a release/install tree.

Usage:
    python tools/sha256sums.py generate <directory> [<manifest>]
    python tools/sha256sums.py verify   <directory> [<manifest>]

The manifest uses the conventional `sha256sum` text format:
    <64 hex digits><two spaces><relative/path>
Paths are relative to <directory> and use forward slashes.  `generate`
defaults to <directory>/SHA256SUMS; `verify` reads that file and fails on any
missing, extra or mismatching entry.  Only the Python standard library is
used, so the tool works on Windows and POSIX hosts.
"""

import hashlib
import os
import sys


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 16), b""):
            digest.update(chunk)
    return digest.hexdigest()


def walk(root):
    entries = []
    for base, dirs, files in os.walk(root):
        dirs.sort()
        for name in sorted(files):
            path = os.path.join(base, name)
            rel = os.path.relpath(path, root).replace(os.sep, "/")
            if rel == "SHA256SUMS":
                continue
            entries.append((rel, path))
    entries.sort()
    return entries


def generate(root, manifest):
    lines = []
    for rel, path in walk(root):
        lines.append("%s  %s" % (sha256_file(path), rel))
    with open(manifest, "w", encoding="utf-8", newline="\n") as handle:
        handle.write("\n".join(lines) + ("\n" if lines else ""))
    print("wrote %d entries to %s" % (len(lines), manifest))
    return 0


def verify(root, manifest):
    expected = {}
    with open(manifest, "r", encoding="utf-8") as handle:
        for line in handle:
            line = line.rstrip("\n")
            if not line:
                continue
            digest, sep, rel = line.partition("  ")
            if not sep or len(digest) != 64:
                print("malformed manifest line: %r" % line)
                return 1
            expected[rel] = digest
    actual = walk(root)
    failures = 0
    seen = set()
    for rel, path in actual:
        if rel not in expected:
            print("unexpected file: %s" % rel)
            failures += 1
            continue
        seen.add(rel)
        digest = sha256_file(path)
        if digest != expected[rel]:
            print("MISMATCH %s" % rel)
            failures += 1
    for rel in sorted(set(expected) - seen):
        print("missing file: %s" % rel)
        failures += 1
    if failures:
        print("verify FAILED: %d problem(s)" % failures)
        return 1
    print("verify ok: %d files" % len(actual))
    return 0


def main():
    if len(sys.argv) not in (3, 4) or sys.argv[1] not in ("generate", "verify"):
        sys.stderr.write(__doc__)
        return 2
    action = sys.argv[1]
    root = os.path.abspath(sys.argv[2])
    manifest = os.path.abspath(sys.argv[3]) if len(sys.argv) == 4 else os.path.join(root, "SHA256SUMS")
    if action == "generate":
        return generate(root, manifest)
    return verify(root, manifest)


if __name__ == "__main__":
    sys.exit(main())
