#!/usr/bin/env python3
"""Package Shelf system binaries/assets into a verified .sup update archive.

Usage:
  python3 tools/make_sysupdate.py --version 0.9.6 --out shelf-update.sup \
      --changelog "Bug fixes and improvements" \
      shelf=/path/to/shelf shelf-musicd=/path/to/shelf-musicd ...
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
import tarfile
import time
from pathlib import Path


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", required=True)
    ap.add_argument("--build", default=time.strftime("%Y%m%d"))
    ap.add_argument("--changelog", default="")
    ap.add_argument("--out", required=True)
    ap.add_argument("entries", nargs="+", help="relpath=localpath pairs")
    args = ap.parse_args()

    files_meta = []
    payloads: list[tuple[str, bytes, int]] = []
    for spec in args.entries:
        rel, src = spec.split("=", 1)
        rel = rel.lstrip("/")
        data = Path(src).read_bytes()
        mode = 0o755 if "/" not in rel else 0o644
        files_meta.append({"path": rel, "sha256": sha256_bytes(data), "size": len(data)})
        payloads.append((rel, data, mode))

    manifest = {
        "format": "shelf-sysupdate",
        "version": args.version,
        "build": args.build,
        "changelog": args.changelog,
        "files": files_meta,
    }
    manifest_bytes = json.dumps(manifest, ensure_ascii=False, indent=2).encode("utf-8")

    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(out_path, "w:gz", format=tarfile.USTAR_FORMAT) as tf:
        ti = tarfile.TarInfo("update.json")
        ti.size = len(manifest_bytes)
        ti.mode = 0o644
        ti.mtime = int(time.time())
        tf.addfile(ti, io.BytesIO(manifest_bytes))

        for rel, data, mode in payloads:
            ti = tarfile.TarInfo(rel)
            ti.size = len(data)
            ti.mode = mode
            ti.mtime = int(time.time())
            tf.addfile(ti, io.BytesIO(data))

    pkg_sha = sha256_bytes(out_path.read_bytes())
    print(f"Created {out_path} ({out_path.stat().st_size} bytes)")
    print(f"SHA-256: {pkg_sha}")


if __name__ == "__main__":
    main()
