#!/usr/bin/env python3
"""Stage fixed offline Latin unigram frequency resources.

The input lists are pinned in data/latin/frequency.lock.json.  This tool never
fetches data: generation and verification read only files under the repository
and write only the requested build/latin resources and, when explicitly asked,
the lock's derived hashes.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
import tempfile
import unicodedata
from pathlib import Path
from typing import Any, Dict, Iterable, List, Sequence, Tuple


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_LOCK = REPO_ROOT / "data" / "latin" / "frequency.lock.json"


class StageError(RuntimeError):
    """A deterministic staging or verification failure."""


def fail(message: str) -> "NoReturn":
    raise StageError(message)


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    try:
        with path.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
    except FileNotFoundError:
        fail(f"missing file: {path}")
    return digest.hexdigest()


def file_bytes(path: Path) -> bytes:
    try:
        return path.read_bytes()
    except FileNotFoundError:
        fail(f"missing file: {path}")


def read_json(path: Path) -> Dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        fail(f"missing lock file: {path}")
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        fail(f"cannot read lock file {path}: {exc}")
    if not isinstance(value, dict):
        fail(f"lock root must be an object: {path}")
    return value


def relative_path(root: Path, value: str) -> Path:
    if not isinstance(value, str) or not value:
        fail("lock path must be a non-empty string")
    candidate = (root / Path(value)).resolve()
    try:
        candidate.relative_to(root.resolve())
    except ValueError:
        fail(f"lock path escapes repository: {value}")
    return candidate


def require_int(value: Any, label: str, minimum: int = 0) -> int:
    if isinstance(value, bool) or not isinstance(value, int) or value < minimum:
        fail(f"{label} must be an integer >= {minimum}")
    return value


def require_sha(value: Any, label: str) -> str:
    if not isinstance(value, str) or len(value) != 64:
        fail(f"{label} must be a 64-character SHA-256 hex string")
    try:
        int(value, 16)
    except ValueError:
        fail(f"{label} is not hexadecimal SHA-256")
    return value.lower()


def check_word(word: str, label: str) -> None:
    if not word:
        fail(f"{label}: empty word")
    if unicodedata.normalize("NFC", word) != word:
        fail(f"{label}: word is not NFC")
    if any(ch.isspace() for ch in word):
        fail(f"{label}: whitespace is not allowed in a unigram token")
    if any(ord(ch) < 0x20 or ord(ch) == 0x7F for ch in word):
        fail(f"{label}: control character is not allowed")


def parse_source(data: bytes, source_label: str) -> List[Tuple[str, int]]:
    """Parse the pinned FrequencyWords `<word> <integer>` LF file strictly."""
    try:
        text = data.decode("utf-8", errors="strict")
    except UnicodeDecodeError as exc:
        fail(f"{source_label}: source is not strict UTF-8: {exc}")
    if not data.endswith(b"\n"):
        fail(f"{source_label}: source must end with LF")
    if b"\r" in data:
        fail(f"{source_label}: CR is not allowed; expected LF source")
    raw_lines = text.split("\n")
    if raw_lines[-1] != "":
        fail(f"{source_label}: malformed final LF")
    rows: List[Tuple[str, int]] = []
    seen = set()
    previous_count: int | None = None
    for line_number, line in enumerate(raw_lines[:-1], 1):
        if not line:
            fail(f"{source_label}:{line_number}: empty line")
        fields = line.rsplit(" ", 1)
        if len(fields) != 2:
            fail(f"{source_label}:{line_number}: expected '<word> <integer>'")
        word, count_text = fields
        check_word(word, f"{source_label}:{line_number}")
        if not count_text or any(ch < "0" or ch > "9" for ch in count_text):
            fail(f"{source_label}:{line_number}: count is not an ASCII integer")
        count = int(count_text, 10)
        if count <= 0:
            fail(f"{source_label}:{line_number}: count must be positive")
        if word in seen:
            fail(f"{source_label}:{line_number}: duplicate word {word!r}")
        if previous_count is not None and count > previous_count:
            fail(f"{source_label}:{line_number}: counts are not descending")
        seen.add(word)
        rows.append((word, count))
        previous_count = count
    if not rows:
        fail(f"{source_label}: no rows")
    return rows


def render_rows(rows: Sequence[Tuple[str, int]]) -> bytes:
    """Render only `<word>\t<integer>` rows with a final LF and no BOM."""
    rendered = "\n".join(f"{word}\t{count}" for word, count in rows) + "\n"
    data = rendered.encode("utf-8", errors="strict")
    if data.startswith(b"\xef\xbb\xbf") or b"\r" in data:
        fail("renderer produced a BOM or CR")
    return data


def parse_output(data: bytes, output_label: str) -> List[Tuple[str, int]]:
    """Parse and validate the exact two-field TSV output."""
    try:
        text = data.decode("utf-8", errors="strict")
    except UnicodeDecodeError as exc:
        fail(f"{output_label}: output is not strict UTF-8: {exc}")
    if not data.endswith(b"\n"):
        fail(f"{output_label}: output must end with LF")
    if data.startswith(b"\xef\xbb\xbf"):
        fail(f"{output_label}: UTF-8 BOM is not allowed")
    if b"\r" in data:
        fail(f"{output_label}: CR is not allowed; expected LF")
    raw_lines = text.split("\n")
    if raw_lines[-1] != "":
        fail(f"{output_label}: malformed final LF")
    rows: List[Tuple[str, int]] = []
    seen = set()
    for line_number, line in enumerate(raw_lines[:-1], 1):
        fields = line.split("\t")
        if len(fields) != 2:
            fail(f"{output_label}:{line_number}: expected exactly two TSV fields")
        word, count_text = fields
        check_word(word, f"{output_label}:{line_number}")
        if not count_text or any(ch < "0" or ch > "9" for ch in count_text):
            fail(f"{output_label}:{line_number}: count is not an ASCII integer")
        count = int(count_text, 10)
        if count <= 0:
            fail(f"{output_label}:{line_number}: count must be positive")
        if word in seen:
            fail(f"{output_label}:{line_number}: duplicate word {word!r}")
        seen.add(word)
        rows.append((word, count))
    if not rows:
        fail(f"{output_label}: no rows")
    for index in range(1, len(rows)):
        if rows[index][1] > rows[index - 1][1]:
            fail(f"{output_label}:{index + 1}: counts are not descending")
    return rows


def language_entries(lock: Dict[str, Any]) -> List[Dict[str, Any]]:
    entries = lock.get("languages")
    if not isinstance(entries, list) or not entries:
        fail("lock.languages must be a non-empty array")
    result: List[Dict[str, Any]] = []
    for index, entry in enumerate(entries):
        if not isinstance(entry, dict):
            fail(f"lock.languages[{index}] must be an object")
        locale = entry.get("locale")
        if not isinstance(locale, str) or not locale:
            fail(f"lock.languages[{index}].locale must be a non-empty string")
        result.append(entry)
    if {entry['locale'] for entry in result} != {'es-ES', 'de-DE'} or len(result) != 2:
        fail('expected one distinct frequency lock per locale')
    for entry in result:
        tag = entry['locale']
        language = tag.split('-')[0]
        if (entry.get('output_path') != f'build/latin/resources/{tag}/frequency.tsv' or
                entry.get('source_path') != f'build/latin/hermitdave-{language}-2018/{language}_50k.txt'):
            fail(f'{tag}: unexpected resource path')
        for field in ('source_path', 'output_path'):
            if relative_path(REPO_ROOT, entry[field]) != REPO_ROOT / entry[field]:
                fail(f'{tag}: redirected resource path')
    return result


def validate_source(entry: Dict[str, Any], root: Path) -> Tuple[List[Tuple[str, int]], Path]:
    locale = entry["locale"]
    source_path = relative_path(root, entry.get("source_path"))
    data = file_bytes(source_path)
    expected_bytes = require_int(entry.get("source_bytes"), f"{locale}.source_bytes", 1)
    if len(data) != expected_bytes:
        fail(f"{locale}: source byte size {len(data)} != locked {expected_bytes}")
    expected_sha = require_sha(entry.get("source_sha256"), f"{locale}.source_sha256")
    actual_sha = sha256_bytes(data)
    if actual_sha != expected_sha:
        fail(f"{locale}: source SHA-256 {actual_sha} != locked {expected_sha}")
    blob = hashlib.sha1(b"blob %d\0" % len(data) + data, usedforsecurity=False).hexdigest()
    if blob != entry.get("source_blob_sha1"):
        fail(f"{locale}: unexpected Git blob identity")
    rows = parse_source(data, str(source_path))
    expected_rows = require_int(entry.get("source_rows"), f"{locale}.source_rows", 1)
    if len(rows) != expected_rows:
        fail(f"{locale}: source rows {len(rows)} != locked {expected_rows}")
    return rows, source_path


def output_metadata(entry: Dict[str, Any], data: bytes, rows: Sequence[Tuple[str, int]]) -> Dict[str, Any]:
    return {
        "sha256": sha256_bytes(data),
        "bytes": len(data),
        "rows": len(rows),
        "min_count": min(count for _, count in rows),
        "max_count": max(count for _, count in rows),
    }


def check_locked_output(entry: Dict[str, Any], data: bytes, rows: Sequence[Tuple[str, int]]) -> None:
    locale = entry["locale"]
    artifact = entry.get("artifact")
    if not isinstance(artifact, dict):
        fail(f"{locale}: lock artifact metadata is missing")
    expected = output_metadata(entry, data, rows)
    for key in ("sha256", "bytes", "rows", "min_count", "max_count"):
        if key not in artifact:
            fail(f"{locale}: lock artifact.{key} is missing")
        if key == "sha256":
            locked = require_sha(artifact[key], f"{locale}.artifact.sha256")
        else:
            locked = require_int(artifact[key], f"{locale}.artifact.{key}", 1)
        if locked != expected[key]:
            fail(f"{locale}: artifact.{key} {expected[key]!r} != locked {locked!r}")


def generator_sha256() -> str:
    return sha256_file(Path(__file__).resolve())


def write_atomic(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
            temporary = Path(stream.name)
            stream.write(data)
        os.replace(temporary, path)
    finally:
        if temporary:
            temporary.unlink(missing_ok=True)


def write_lock(path: Path, lock: Dict[str, Any]) -> None:
    text = json.dumps(lock, ensure_ascii=False, indent=2) + "\n"
    write_atomic(path, text.encode("utf-8"))


def generate(lock_path: Path, lock: Dict[str, Any], refresh_lock: bool) -> None:
    entries = language_entries(lock)
    generated: List[Tuple[Dict[str, Any], bytes, List[Tuple[str, int]], Path]] = []
    for entry in entries:
        rows, _ = validate_source(entry, REPO_ROOT)
        output_path = relative_path(REPO_ROOT, entry.get("output_path"))
        data = render_rows(rows)
        output_rows = parse_output(data, str(output_path))
        if output_rows != rows:
            fail(f"{entry['locale']}: rendered rows differ from source rows")
        generated.append((entry, data, output_rows, output_path))

    if refresh_lock:
        lock["generator"]["sha256"] = generator_sha256()
        for entry, data, rows, _ in generated:
            entry["artifact"] = output_metadata(entry, data, rows)
        write_lock(lock_path, lock)
    else:
        for entry, data, rows, _ in generated:
            check_locked_output(entry, data, rows)
    # Verify both languages before replacing either existing resource.
    for _, data, _, output_path in generated:
        write_atomic(output_path, data)
    print(f"generated {len(generated)} language resource(s) offline")
    for entry, data, rows, output_path in generated:
        print(f"{entry['locale']} rows={len(rows)} bytes={len(data)} sha256={sha256_bytes(data)} path={output_path}")


def verify(lock_path: Path, lock: Dict[str, Any]) -> None:
    if lock.get("schema_version") != 1:
        fail("unsupported lock schema_version")
    licensing = lock["licensing"]
    notice = file_bytes(relative_path(REPO_ROOT, licensing["notice_file"]))
    if len(notice) != licensing["notice_bytes"] or sha256_bytes(notice) != licensing["notice_sha256"]:
        fail("attribution notice identity mismatch")
    legal = licensing["legal_code"]
    text = file_bytes(relative_path(REPO_ROOT, legal["path"]))
    if len(text) != legal["bytes"] or sha256_bytes(text) != legal["sha256"]:
        fail("content licence identity mismatch")
    generator = lock.get("generator")
    if not isinstance(generator, dict):
        fail("lock.generator must be an object")
    locked_generator_sha = require_sha(generator.get("sha256"), "lock.generator.sha256")
    actual_generator_sha = generator_sha256()
    if actual_generator_sha != locked_generator_sha:
        fail(f"generator SHA-256 {actual_generator_sha} != locked {locked_generator_sha}")
    entries = language_entries(lock)
    for entry in entries:
        rows, _ = validate_source(entry, REPO_ROOT)
        output_path = relative_path(REPO_ROOT, entry.get("output_path"))
        data = file_bytes(output_path)
        output_rows = parse_output(data, str(output_path))
        if output_rows != rows:
            fail(f"{entry['locale']}: output is not the deterministic source transformation")
        check_locked_output(entry, data, output_rows)
    print(f"verified {len(entries)} language resource(s) offline; no network access is used")
    for entry in entries:
        output_path = relative_path(REPO_ROOT, entry["output_path"])
        data = file_bytes(output_path)
        print(f"{entry['locale']} rows={entry['artifact']['rows']} bytes={len(data)} sha256={sha256_bytes(data)} path={output_path}")


def parse_args(argv: Sequence[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(prog="stage_frequency.py")
    modes = parser.add_mutually_exclusive_group(required=True)
    modes.add_argument("--generate", action="store_true", help="render resources from pinned local sources")
    modes.add_argument("--verify", action="store_true", help="verify sources, outputs, lock and generator offline")
    parser.add_argument("--lock", type=Path, default=DEFAULT_LOCK, help="lock path (default: data/latin/frequency.lock.json)")
    parser.add_argument("--refresh-lock", action="store_true", help="update derived hashes after --generate; never fetches")
    return parser.parse_args(argv)


def main(argv: Sequence[str]) -> int:
    args = parse_args(argv)
    lock_path = args.lock if args.lock.is_absolute() else (REPO_ROOT / args.lock)
    lock = read_json(lock_path.resolve())
    try:
        if args.verify:
            if args.refresh_lock:
                fail("--refresh-lock is only valid with --generate")
            verify(lock_path.resolve(), lock)
        else:
            generate(lock_path.resolve(), lock, args.refresh_lock)
    except StageError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
