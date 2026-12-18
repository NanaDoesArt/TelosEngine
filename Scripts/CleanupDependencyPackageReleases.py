#!/usr/bin/env python3
"""Prune obsolete generated Telos dependency-package releases.

A release is retained when it is referenced by any branch's Dependencies.lock.json,
is the release currently being published, or is one of the two newest dependency
package releases. Any API/read failure aborts cleanup before deletion.
"""

from __future__ import annotations

import argparse
import base64
import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request

API = "https://api.github.com"
RELEASE_PREFIX = "telos-dependencies-"
KEEP_NEWEST = 2


def request(token: str, path: str, method: str = "GET"):
    req = urllib.request.Request(
        API + path,
        method=method,
        headers={
            "Accept": "application/vnd.github+json",
            "Authorization": f"Bearer {token}",
            "X-GitHub-Api-Version": "2022-11-28",
            "User-Agent": "TelosEngine-dependency-release-cleanup",
        },
    )
    try:
        with urllib.request.urlopen(req, timeout=30) as response:
            payload = response.read()
            return json.loads(payload) if payload else None
    except urllib.error.HTTPError as error:
        if error.code == 404:
            return None
        detail = error.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"GitHub API {method} {path} failed ({error.code}): {detail}") from error


def paged(token: str, path: str):
    page = 1
    while True:
        separator = "&" if "?" in path else "?"
        items = request(token, f"{path}{separator}per_page=100&page={page}")
        if not isinstance(items, list):
            raise RuntimeError(f"Expected a list from GitHub API: {path}")
        yield from items
        if len(items) < 100:
            break
        page += 1


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Report obsolete releases without deleting releases or tags.",
    )
    args = parser.parse_args(argv)

    repository = os.environ["GITHUB_REPOSITORY"]
    token = os.environ.get("TELOS_RELEASE_TOKEN")
    current_tag = os.environ.get("CURRENT_RELEASE_TAG", "")
    if not token:
        raise RuntimeError("TELOS_RELEASE_TOKEN is required; refusing to prune releases.")

    referenced = {current_tag} if current_tag else set()

    # Inspect every branch, not just the branch that triggered this workflow.
    for branch in paged(token, f"/repos/{repository}/branches"):
        name = branch["name"]
        query = urllib.parse.urlencode({"ref": name})
        lock = request(
            token,
            f"/repos/{repository}/contents/Dependencies.lock.json?{query}",
        )
        if lock is None:
            print(f"No dependency lock on branch {name}; nothing to retain there.")
            continue
        if lock.get("encoding") != "base64" or not lock.get("content"):
            raise RuntimeError(f"Could not decode Dependencies.lock.json on {name}.")
        try:
            lock_data = json.loads(base64.b64decode(lock["content"]).decode("utf-8"))
        except Exception as error:
            raise RuntimeError(f"Invalid Dependencies.lock.json on {name}: {error}") from error
        tag = lock_data.get("release_tag")
        if tag:
            referenced.add(tag)
            print(f"Retaining {tag} (referenced by branch {name}).")

    releases = [
        release
        for release in paged(token, f"/repos/{repository}/releases")
        if release.get("tag_name", "").startswith(RELEASE_PREFIX)
        and release.get("prerelease")
        and not release.get("draft")
    ]
    releases.sort(
        key=lambda item: item.get("published_at") or item.get("created_at") or "",
        reverse=True,
    )
    newest = {release["tag_name"] for release in releases[:KEEP_NEWEST]}
    retained = referenced | newest

    print(
        f"Found {len(releases)} dependency package releases; "
        f"retaining {len(retained)} referenced/recent tags."
    )
    for release in releases:
        tag = release["tag_name"]
        if tag in retained:
            print(f"Keep {tag}")
            continue

        if args.dry_run:
            print(f"Would delete obsolete dependency release and tag: {tag}")
            continue

        # Delete the release first. Only remove its tag after that succeeds.
        request(token, f"/repos/{repository}/releases/{release['id']}", "DELETE")
        encoded_tag = urllib.parse.quote(tag, safe="")
        request(token, f"/repos/{repository}/git/refs/tags/{encoded_tag}", "DELETE")
        print(f"Deleted obsolete dependency release and tag: {tag}")

    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as error:
        print(f"::error::{error}", file=sys.stderr)
        raise SystemExit(1)
