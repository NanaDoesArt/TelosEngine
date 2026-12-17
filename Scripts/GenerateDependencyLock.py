#!/usr/bin/env python3
"""Generate the lock file for published or local Telos dependency archives."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
from zipfile import BadZipFile, ZipFile


def read_manifest(archive: Path) -> dict:
    try:
        with ZipFile(archive) as package:
            manifest = json.loads(package.read("TelosDependency.json"))
            package.getinfo("TelosDependency.cmake")
    except (BadZipFile, KeyError, json.JSONDecodeError) as exc:
        raise SystemExit(f"Invalid dependency package {archive}: {exc}") from exc
    required = (
        "schema_version", "name", "version", "platform", "architecture",
        "configuration", "compiler_abi", "targets",
    )
    missing = [field for field in required if field not in manifest]
    if missing:
        raise SystemExit(f"{archive} has an incomplete manifest: {', '.join(missing)}")
    if manifest["schema_version"] != 1:
        raise SystemExit(f"{archive} uses unsupported manifest schema {manifest['schema_version']}")
    return manifest


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--package-dir", type=Path, required=True)
    parser.add_argument("--repository", default="NanaDoesArt/TelosEngine")
    parser.add_argument("--release-tag", required=True)
    parser.add_argument("--output", type=Path, default=Path("Dependencies.lock.json"))
    parser.add_argument("--local", action="store_true",
                        help="Use file:// URLs for package-mode integration testing.")
    args = parser.parse_args()

    archives = sorted(args.package_dir.glob("*.zip"))
    if not archives:
        raise SystemExit(f"No package archives found in {args.package_dir}")

    entries = []
    seen = set()
    release_base = (
        f"https://github.com/{args.repository}/releases/download/{args.release_tag}"
    )
    for archive in archives:
        manifest = read_manifest(archive)
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        identity = (
            manifest["name"], manifest["version"], manifest["platform"],
            manifest["architecture"], manifest["compiler_abi"],
            manifest["configuration"],
        )
        if identity in seen:
            raise SystemExit(f"Duplicate dependency package identity: {identity}")
        seen.add(identity)
        url = archive.resolve().as_uri() if args.local else f"{release_base}/{archive.name}"
        entries.append({
            "name": manifest["name"],
            "version": manifest["version"],
            "platform": manifest["platform"],
            "architecture": manifest["architecture"],
            "compiler_abi": manifest["compiler_abi"],
            "configuration": manifest["configuration"],
            "url": url,
            "sha256": digest,
        })

    document = {
        "schema_version": 1,
        "release_tag": args.release_tag,
        "packages": sorted(
            entries,
            key=lambda item: (
                item["name"], item["version"], item["platform"],
                item["architecture"], item["compiler_abi"], item["configuration"],
            ),
        ),
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {len(entries)} dependency packages to {args.output}")


if __name__ == "__main__":
    main()
