# SPDX-License-Identifier: AGPL-3.0-only
"""Verify the local Hunspell pairs, or explicitly acquire and stage locked data."""

import argparse
import base64
import hashlib
import io
import json
from pathlib import Path
import re
import sys
import tarfile
import tempfile


ROOT = Path(__file__).resolve().parents[2]
DATA = ROOT / "data/latin"
BUILD = ROOT / "build/latin"
CACHE = BUILD / "dictionary-archives"
RESOURCES = BUILD / "resources"


def verify(data, spec, label):
    digest = hashlib.sha256(data).hexdigest()
    if len(data) != spec["bytes"] or digest != spec["sha256"]:
        raise ValueError(f"{label}: unexpected bytes or SHA-256 ({len(data)}, {digest})")


def read_verified(path, spec):
    with path.open("rb") as stream:
        data = stream.read(spec["bytes"] + 1)
    verify(data, spec, path)
    return data


def read_lock():
    lock = json.loads((DATA / "dictionaries.lock.json").read_bytes())
    rows = lock["dictionaries"]
    if lock["schema_version"] != 1 or len(rows) != 2 or len({r["locale"] for r in rows}) != 2:
        raise ValueError("expected two distinct dictionary pins in lock format 1")
    for name, spec in lock["license_texts"].items():
        if not re.fullmatch(r"GPL-[23]\.0\.txt", name):
            raise ValueError("unexpected license filename")
        read_verified(DATA / "licenses" / name, spec)
    for row in rows:
        locale = row["locale"]
        name, version = row["package"], row["version"]
        if (not re.fullmatch(r"[a-z]{2}-[A-Z]{2}", locale)
                or row["hunspell_locale"] != locale.replace("-", "_")
                or name != "dictionary-" + locale.split("-")[0]
                or not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version)
                or row["encoding"] != "UTF-8"):
            raise ValueError(f"inconsistent dictionary identity for {locale}")
        expected = f"https://registry.npmjs.org/{name}/-/{name}-{version}.tgz"
        if row["archive"]["url"] != expected:
            raise ValueError(f"unexpected archive URL for {locale}")
        notice = row["members"]["package/license"]
        if (notice["retained_as"] != f"{name}-{version}.txt"
                or not set(row["license"]["include_texts"]) <= lock["license_texts"].keys()):
            raise ValueError(f"invalid license references for {locale}")
        read_verified(DATA / "licenses" / notice["retained_as"], notice)
        for ext in ("aff", "dic"):
            if row["members"][f"package/index.{ext}"]["staged_as"] != f"dictionary.{ext}":
                raise ValueError(f"unexpected output name for {locale}")
    return rows


def check_pair(folder, row):
    members = row["members"]
    aff = read_verified(folder / "dictionary.aff", members["package/index.aff"])
    dic = read_verified(folder / "dictionary.dic", members["package/index.dic"])
    lines = aff.decode("utf-8").splitlines()
    flags = [line for line in lines if line.startswith("FLAG ")]
    expected = row["flag_directive"]
    if "SET UTF-8" not in lines or flags != ([f"FLAG {expected}"] if expected else []):
        raise ValueError(f"{folder}: unexpected Hunspell encoding or flag directive")
    entries = dic.decode("utf-8").splitlines()
    # The German file includes blank and tab-indented notice lines after the count.
    count = sum(1 for line in entries[1:] if line and not line.startswith("\t"))
    if count != row["entries"] or entries[0] != str(count):
        raise ValueError(f"{folder}: dictionary entry count mismatch")


def download(path, spec):
    # Only --bootstrap reaches this import. Never follow a redirect to another source.
    from urllib.request import HTTPRedirectHandler, build_opener

    class NoRedirect(HTTPRedirectHandler):
        def redirect_request(self, *args, **kwargs):
            return None

    with build_opener(NoRedirect).open(spec["url"], timeout=45) as response:
        with path.open("xb") as stream:
            stream.write(response.read(spec["bytes"] + 1))


def archive_bytes(path, spec):
    data = read_verified(path, spec)
    sri = "sha512-" + base64.b64encode(hashlib.sha512(data).digest()).decode("ascii")
    if sri != spec["integrity"]:
        raise ValueError(f"{path}: npm integrity mismatch")
    return data


def unpack(data, folder, row):
    # Read regular members by exact name. Never use archive paths as output paths.
    pending = dict(row["members"])
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as archive:
        for member in archive:
            if member.name not in row["members"]:
                continue  # No JS or TypeScript files needed.
            spec = pending.pop(member.name, None)
            if not spec or not member.isfile() or member.size != spec["bytes"]:
                raise ValueError(f"invalid or duplicate member {member.name}")
            with archive.extractfile(member) as stream:
                payload = stream.read()
            verify(payload, spec, member.name)
            if member.name in ("package/index.aff", "package/index.dic"):
                with (folder / spec["staged_as"]).open("xb") as stream:
                    stream.write(payload)
            elif member.name == "package/package.json":
                meta = json.loads(payload)
                if (meta["name"], meta["version"], meta["license"]) != (
                        row["package"], row["version"], row["license"]["npm"]):
                    raise ValueError("npm metadata mismatch")
    if pending:
        raise ValueError(f"missing package members: {sorted(pending)}")
    check_pair(folder, row)


def stage(row, bootstrap):
    locale = row["locale"]
    archive = CACHE / f"{row['package']}-{row['version']}.tgz"
    spec = row["archive"]
    if bootstrap:
        CACHE.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=BUILD, prefix=f"download-{locale}-") as tmp:
            source = Path(tmp) / archive.name
            download(source, spec)
            data = archive_bytes(source, spec)
            source.replace(archive)
    else:
        data = archive_bytes(archive, spec)

    with tempfile.TemporaryDirectory(dir=BUILD, prefix=f"extract-{locale}-") as tmp:
        folder = Path(tmp)
        unpack(data, folder, row)
        dest = RESOURCES / locale
        dest.mkdir(parents=True, exist_ok=True)
        for ext in ("aff", "dic"):
            source = folder / f"dictionary.{ext}"
            target = dest / source.name
            # Leave identical resources in use by other local consumers untouched.
            if not target.is_file() or target.read_bytes() != source.read_bytes():
                source.replace(target)


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--bootstrap", action="store_true", help="download pinned npm archives and stage")
    mode.add_argument("--stage", action="store_true", help="stage from local archives offline")
    mode.add_argument("--check", action="store_true", help="verify offline without writing (default)")
    args = parser.parse_args()
    if not sys.flags.isolated:
        parser.error("use python -I tools/latin/stage_dictionaries.py")
    try:
        for row in read_lock():
            folder = RESOURCES / row["locale"]
            if folder.resolve() != folder or CACHE.resolve() != CACHE:
                raise ValueError("redirected resource or archive directory")
            if args.bootstrap or args.stage:
                stage(row, args.bootstrap)
            check_pair(folder, row)
            print(f"{row['locale']} {row['package']}@{row['version']} {row['upstream']} "
                  f"{row['upstream_version']} UTF-8 {row['entries']} entries "
                  f"{row['license']['selected_version']}")
            for ext in ("aff", "dic"):
                spec = row["members"][f"package/index.{ext}"]
                print(f"  {row['locale']}/{spec['staged_as']} {spec['bytes']} bytes SHA256 {spec['sha256']}")
    except (OSError, ValueError, KeyError, TypeError, tarfile.TarError, EOFError) as exc:
        print(f"dictionary verification failed: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
