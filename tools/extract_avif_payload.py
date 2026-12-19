#!/usr/bin/env python3
"""Extract the raw AV1 OBU payload from single-item AVIF fixtures.

The Quirewise AV1 test corpus reuses the AVIF still images from the Image
repository (tests/data/formats/avif_*.avif) as independent known inputs.  The
AV1 decoder consumes raw OBU streams, so this script extracts the `mdat`
payload of each single-item AVIF file.  It is an offline provenance tool only:
the library and its tests never invoke it or any external codec.

Usage:
    python tools/extract_avif_payload.py <input-dir> <output-dir>

For each avif_*.avif file the script writes:
    <output-dir>/<base>.obu         raw AV1 OBU stream (mdat payload)
    <output-dir>/<base>.rgb24       copy of the Image-repository reference
and prints a tab-separated manifest with SHA-256 digests.
"""

import hashlib
import os
import struct
import sys


def boxes(data, start, end):
    pos = start
    while pos + 8 <= end:
        size = struct.unpack(">I", data[pos:pos + 4])[0]
        typ = data[pos + 4:pos + 8].decode("latin1")
        hdr = 8
        if size == 1:
            size = struct.unpack(">Q", data[pos + 8:pos + 16])[0]
            hdr = 16
        elif size == 0:
            size = end - pos
        if size < hdr or pos + size > end:
            break
        yield typ, pos, size, hdr
        pos += size


def mdat_payload(data):
    top = list(boxes(data, 0, len(data)))
    names = [t for t, _, _, _ in top]
    if "mdat" not in names or "meta" not in names:
        raise ValueError("not an AVIF/ISOBMFF file: top-level boxes %r" % names)
    for typ, pos, size, hdr in top:
        if typ == "mdat":
            return data[pos + hdr:pos + size]
    raise ValueError("mdat not found")


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 16), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main():
    if len(sys.argv) != 3:
        sys.stderr.write(__doc__)
        return 2
    src_dir, dst_dir = sys.argv[1], sys.argv[2]
    os.makedirs(dst_dir, exist_ok=True)
    for name in sorted(os.listdir(src_dir)):
        if not (name.startswith("avif_") and name.endswith(".avif")):
            continue
        base = name[:-5]
        path = os.path.join(src_dir, name)
        data = open(path, "rb").read()
        payload = mdat_payload(data)
        obu_path = os.path.join(dst_dir, base + ".obu")
        with open(obu_path, "wb") as handle:
            handle.write(payload)
        ref = os.path.join(src_dir, name + ".rgb24")
        ref_dst = os.path.join(dst_dir, base + ".rgb24")
        if os.path.exists(ref):
            with open(ref, "rb") as handle:
                ref_bytes = handle.read()
            with open(ref_dst, "wb") as handle:
                handle.write(ref_bytes)
        print("%s\t%s\t%d\t%s\t%s" % (
            base, sha256(path), len(payload), sha256(obu_path),
            sha256(ref_dst) if os.path.exists(ref_dst) else "-"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
