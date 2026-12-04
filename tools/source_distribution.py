"""Inventory local source and Git history, or export explicitly reviewed source bytes."""

import argparse
import csv
from contextvars import ContextVar
import hashlib
import io
import json
import os
from pathlib import Path, PurePosixPath
import stat
import subprocess
import sys
import tempfile
import zipfile


REVIEW_FIELDS = ("path", "disposition", "sha256", "evidence")
DISPOSITIONS = {"include", "candidate", "hold", "replace", "local-only", "exclude", "manifest"}
TEXT_SUFFIXES = {
    ".c", ".cmake", ".comp", ".cpp", ".h", ".hpp", ".inc", ".in", ".json", ".manifest",
    ".frag", ".glsl", ".md", ".ps1", ".py", ".props", ".rc", ".sh", ".sln", ".toml", ".tsv", ".txt", ".vert",
    ".vcxproj", ".xml", ".yaml", ".yml",
}
TEXT_NAMES = {".clang-format", ".gitignore", ".gitattributes", "CMakeLists.txt", "LICENSE", "VERSION"}
APPROVED_ICON_PATH = "branding/engine.ico"
APPROVED_ICON_SHA256 = "b421aea461df56f30d3cfc7d6c686c6c35a223daa094a0629f40838364668974"
REQUIRED_EXPORT = {"README.md", "NOTICE.md", "CONTRIBUTING.md"}
PRIVATE_NAMES = {".git", ".gitmodules", "assets", "build", "outputs", "work", "__pycache__"}
git_environment = ContextVar("git_environment", default=None)


def git(root, *args):
    return subprocess.run(
        ["git", "--no-replace-objects", "-C", os.fspath(root), *args],
        env=git_environment.get(),
        check=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    ).stdout


def fields(data):
    return (value.decode("utf-8") for value in data.split(b"\0") if value)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def safe_path(name):
    path = PurePosixPath(name)
    if (
        not name
        or path.is_absolute()
        or path.as_posix() != name
        or any(part in (".", "..") for part in name.split("/"))
        or any(c in name for c in '\\:\0\t\r\n')
    ):
        raise ValueError(f"Unsafe path: {name!r}")
    return path


def inventory(root):
    paths = {}
    for entry in fields(git(root, "ls-files", "--stage", "-z")):
        descriptor, name = entry.split("\t", 1)
        mode, _, merge_stage = descriptor.split()
        if merge_stage != "0":
            raise ValueError(f"Resolve the unmerged index entry before review: {name}")
        paths[name] = mode
    for name in fields(git(root, "ls-files", "--others", "--exclude-standard", "-z")):
        paths.setdefault(name, "untracked")
    return paths


def is_link(path):
    info = path.lstat()
    return stat.S_ISLNK(info.st_mode) or bool(
        getattr(info, "st_file_attributes", 0) & getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0)
    )


def current_file(root, name, mode):
    path = root
    if mode not in {"100644", "100755", "untracked"}:
        return None, f"unsupported Git mode {mode}"
    for part in safe_path(name).parts:
        path = path / part
        try:
            if is_link(path):
                return None, "link or reparse point"
        except FileNotFoundError:
            return None, "missing from working tree"
    if not path.is_file():
        return None, "not a regular file"
    return path.read_bytes(), ""


def read_review(review):
    with review.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream, delimiter="\t")
        if tuple(reader.fieldnames or ()) != REVIEW_FIELDS:
            raise ValueError(f"Unexpected ledger columns in {review}")
        rows = {}
        for row in reader:
            if None in row or any(row[column] is None for column in REVIEW_FIELDS):
                raise ValueError(f"Malformed ledger row at line {reader.line_num}")
            name = row["path"]
            safe_path(name)
            if name in rows or row["disposition"] not in DISPOSITIONS or not row["evidence"]:
                raise ValueError(f"Invalid or duplicate ledger row: {name}")
            digest = row["sha256"]
            if digest and (len(digest) != 64 or any(c not in "0123456789abcdef" for c in digest)):
                raise ValueError(f"Invalid SHA-256 in the ledger: {name}")
            if row["disposition"] == "include" and not digest:
                raise ValueError(f"A reviewed source must have a SHA-256: {name}")
            if row["disposition"] == "manifest" and (name != "docs/source-review.tsv" or digest):
                raise ValueError("Only the verification manifest may use the manifest disposition")
            rows[name] = row
        return rows


def source_payload(name, data):
    path = safe_path(name)
    if any(part.lower() in PRIVATE_NAMES for part in path.parts):
        raise ValueError(f"Private tree name is forbidden in an export: {name}")
    if name == APPROVED_ICON_PATH:
        if sha256(data) != APPROVED_ICON_SHA256:
            raise ValueError("Unrecognized application icon")
        return
    if path.name not in TEXT_NAMES and path.suffix.lower() not in TEXT_SUFFIXES:
        raise ValueError(f"Source export does not accept this file type: {name}")
    if b"\0" in data:
        raise ValueError(f"Source export found a binary payload: {name}")
    try:
        data.decode("utf-8-sig")
    except UnicodeDecodeError as error:
        raise ValueError(f"Source export requires valid UTF-8 text: {name}") from error


def review_tree(root, review, *, collect=False):
    ledger = read_review(review)
    entries = inventory(root)
    names = {}
    audit = []
    payloads = {}
    blocked = []
    for name in sorted(set(entries) | set(ledger)):
        path = safe_path(name)
        folded = tuple(part.casefold() for part in path.parts)
        previous = names.setdefault(folded, name)
        if previous != name:
            raise ValueError(f"Case-insensitive name collision: {previous!r}, {name!r}")
        row = ledger.get(name)
        disposition = row["disposition"] if row else "unreviewed"
        data, issue = current_file(root, name, entries[name]) if name in entries else (None, "absent")
        digest = sha256(data) if data is not None else ""
        if not row:
            blocked.append(f"{name}: no review disposition")
        elif disposition == "include":
            if data is None or digest != row["sha256"]:
                blocked.append(f"{name}: {issue or 'changed since review'}")
            else:
                try:
                    source_payload(name, data)
                except ValueError as error:
                    blocked.append(str(error))
                else:
                    if collect:
                        payloads[name] = data
        elif disposition in {"candidate", "hold", "replace"} and issue not in {
            "missing from working tree", "absent",
        }:
            blocked.append(f"{name}: {disposition}")
        audit.append({
            "path": name, "mode": entries.get(name, "absent"), "disposition": disposition,
            "sha256": digest, "reviewed_sha256": row["sha256"] if row else "",
            "changed_since_review": bool(row and row["sha256"] and digest != row["sha256"]),
            "issue": issue, "evidence": row["evidence"] if row else "",
        })
    return audit, payloads, blocked


def history(root, audit):
    by_path = {file["path"]: file["disposition"] for file in audit}
    revisions = git(root, "rev-list", "--all", "HEAD").decode("ascii").splitlines()
    versions = {}
    for revision in revisions:
        for record in fields(git(root, "ls-tree", "-r", "-l", "-z", "--full-tree", revision)):
            descriptor, name = record.split("\t", 1)
            mode, kind, object_id, length = descriptor.split()
            key = name, object_id
            if key not in versions:
                versions[key] = {
                    "path": name, "object": object_id, "mode": mode, "kind": kind,
                    "size": int(length) if length != "-" else None, "witness_commit": revision,
                    "current_path_disposition": by_path.get(name, "historical-only"),
                    "export_disposition": "excluded-history",
                }
    return {
        "scope": "local refs and HEAD, excluding unreachable Git objects",
        "refnames": git(root, "for-each-ref", "--format=%(refname)").decode("utf-8").splitlines(),
        "commits": revisions,
        "path_blob_versions": [versions[key] for key in sorted(versions)],
    }


def release_payloads(root, review):
    _, payloads, blocked = review_tree(root, review, collect=True)
    missing = REQUIRED_EXPORT - payloads.keys()
    if not any(name in payloads for name in ("LICENSE", "LICENSE.md", "LICENSE.txt", "COPYING.txt")):
        missing.add("LICENSE notice")
    blocked.extend(f"{name}: missing reviewed release file" for name in sorted(missing))
    if blocked:
        raise ValueError("Source export blocked:\n  " + "\n  ".join(blocked))
    return payloads


def check_archive(path, payloads):
    with zipfile.ZipFile(path) as archive:
        if archive.comment:
            raise ValueError("Unexpected ZIP comment")
        names = [entry.filename for entry in archive.infolist()]
        if len(names) != len(set(names)) or set(names) != payloads.keys():
            raise ValueError("ZIP members differ from the reviewed file list")
        for entry in archive.infolist():
            name = entry.filename
            mode = entry.external_attr >> 16
            if not stat.S_ISREG(mode) or entry.comment or entry.extra:
                raise ValueError(f"Unexpected metadata in ZIP member: {name}")
            expected = payloads[name]
            if entry.file_size != len(expected) or archive.read(entry) != expected:
                raise ValueError(f"ZIP bytes differ from the reviewed file: {name}")
    canonical = io.BytesIO()
    write_payloads(canonical, payloads)
    if path.read_bytes() != canonical.getvalue():
        raise ValueError("ZIP contains unexpected framing or noncanonical bytes")


def write_payloads(destination, payloads):
    with zipfile.ZipFile(destination, "w", compression=zipfile.ZIP_STORED) as archive:
        for name, data in sorted(payloads.items()):
            entry = zipfile.ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = (stat.S_IFREG | 0o644) << 16
            archive.writestr(entry, data)


def export_archive(path, payloads):
    temporary = None
    if os.path.lexists(path):
        raise ValueError(f"Export destination already exists: {path}")
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, prefix=".source-", suffix=".zip",
                                         delete=False) as stream:
            temporary = Path(stream.name)
        write_payloads(temporary, payloads)
        check_archive(temporary, payloads)
        os.link(temporary, path)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def main():
    script_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=script_root)
    parser.add_argument("--review", type=Path)
    commands = parser.add_subparsers(dest="command", required=True)
    audit_action = commands.add_parser("audit", help="emit local inventory as JSON")
    audit_action.add_argument("--history", action="store_true")
    commands.add_parser("export", help="write a ZIP containing only reviewed source").add_argument(
        "archive", type=Path
    )
    commands.add_parser("check-zip", help="verify a ZIP against the reviewed source").add_argument(
        "archive", type=Path
    )
    args = parser.parse_args()
    try:
        root = args.root.resolve(strict=True)
        review = args.review or root / "docs" / "source-review.tsv"
        if args.command == "audit":
            files, _, blocked = review_tree(root, review)
            report = {"files": files, "release_review_blockers": blocked}
            if args.history:
                report["history"] = history(root, files)
            print(json.dumps(report, indent=2, ensure_ascii=True))
        else:
            payloads = release_payloads(root, review)
            if args.command == "export":
                export_archive(args.archive, payloads)
            else:
                check_archive(args.archive, payloads)
            print(f"Verified {len(payloads)} reviewed files in {args.archive}")
    except (OSError, ValueError, subprocess.CalledProcessError, zipfile.BadZipFile) as error:
        print(f"source_distribution: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
