#!/usr/bin/env python3
"""Verify Linux integrity manifest against the actual tar members before publishing release sums."""
import argparse
import hashlib
import re
import sys
import tarfile

REQUIRED = {"mod.toml", "libvimp_mod.so", "vimp-linux-helper", "vimp-linux-nui"}
TRACKED = REQUIRED | {"v8/libvimp_js.so"}


def checked_rows(archive, root):
    digest, manifest = {}, None
    with tarfile.open(archive, "r|gz") as tar:
        for member in tar:
            name = member.name.removeprefix(root + "/")
            if name == member.name or name not in TRACKED | {"client.sha256"}:
                continue
            if not member.isfile() or name in digest or (name == "client.sha256" and manifest is not None):
                raise ValueError(f"{name}: duplicate or not a regular file")
            fp = tar.extractfile(member)
            if name == "client.sha256":
                if member.size > 8192:
                    raise ValueError("oversized client.sha256")
                manifest = fp.read().decode("ascii")
            else:
                h = hashlib.sha256()
                for chunk in iter(lambda: fp.read(65536), b""):
                    h.update(chunk)
                digest[name] = h.hexdigest()
    if manifest is None or not REQUIRED <= digest.keys():
        raise ValueError("incomplete Linux package")
    rows = {}
    for line in manifest.splitlines():
        if line.startswith("#"):
            continue
        m = re.fullmatch(r"([0-9a-f]{64})\t([^\t\r\n]+)", line)
        if not m or m[2] in rows or m[2] not in TRACKED:
            raise ValueError(f"invalid or duplicate Linux file entry: {line!r}")
        rows[m[2]] = m[1]
    if rows != digest:
        raise ValueError("manifest does not match the Linux package files")
    return [f"{rows[name]}  linux/{name}" for name in sorted(rows)]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive")
    parser.add_argument("root")
    args = parser.parse_args()
    try:
        print("\n".join(checked_rows(args.archive, args.root)))
    except (OSError, ValueError, tarfile.TarError) as exc:
        sys.exit(str(exc))
