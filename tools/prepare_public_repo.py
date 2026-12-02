"""Prepare a local, single-commit repository from an approved private source review."""

import argparse
from contextlib import contextmanager
import csv
import ctypes
from dataclasses import dataclass
import io
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
from uuid import uuid4

import source_distribution as review


LEDGER = "docs/source-review.tsv"
BRANCH = "refs/heads/main"
VERIFIER_FILES = {"CMakeLists.txt", "headless/Check.cpp", "tools/source_distribution.py",
                  "tools/verify_reviewed_source.py", ".github/workflows/reviewed-source.yml"}


@dataclass(frozen=True)
class PreparedRepository:
    path: Path
    commit: str
    ledger_sha256: str
    archive_sha256: str
    reviewed_files: int


@contextmanager
def isolated_git():
    # Limit the override to our Git subprocesses. Removing and restoring empty
    # variables in the process environment loses them on Windows.
    environment = {k: v for k, v in os.environ.items() if not k.upper().startswith("GIT_")}
    environment.update({
        "GIT_CONFIG_GLOBAL": os.devnull,
        "GIT_CONFIG_NOSYSTEM": "1",
        "GIT_NO_LAZY_FETCH": "1",
        "GIT_OPTIONAL_LOCKS": "0",
        "GIT_TERMINAL_PROMPT": "0",
        "GIT_CONFIG_COUNT": "2",
        "GIT_CONFIG_KEY_0": "core.fsmonitor",
        "GIT_CONFIG_VALUE_0": "false",
        "GIT_CONFIG_KEY_1": "core.hooksPath",
        "GIT_CONFIG_VALUE_1": os.devnull,
    })
    token = review.git_environment.set(environment)
    try:
        yield
    finally:
        review.git_environment.reset(token)


def git(root, *args, data=None, identity=None):
    environment = review.git_environment.get()
    if identity:
        name, email = identity
        environment = dict(environment if environment is not None else os.environ,
                           GIT_AUTHOR_NAME=name, GIT_AUTHOR_EMAIL=email,
                           GIT_COMMITTER_NAME=name, GIT_COMMITTER_EMAIL=email)
    return subprocess.run(
        ["git", "--no-replace-objects", "-C", os.fspath(root), *args],
        check=True, input=data, env=environment, capture_output=True,
    ).stdout


def public_ledger(payloads):
    stream = io.StringIO()
    writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
    writer.writerow(review.REVIEW_FIELDS)
    for name in sorted(payloads.keys() | {LEDGER}):
        if name == LEDGER:
            writer.writerow((name, "manifest", "",
                             "Repository verification manifest; omitted from its own payload digest."))
        else:
            writer.writerow((name, "include", review.sha256(payloads[name]),
                             "Approved source bytes from the release review."))
    return stream.getvalue().encode("utf-8")


def destination_path(root, requested):
    if requested.name in ("", ".", ".."):
        raise ValueError("Select a new repository directory")
    parent = requested.parent.resolve(strict=True)
    destination = parent / requested.name
    if destination.is_relative_to(root):
        raise ValueError("The new repository must be outside the private source checkout")
    if os.path.lexists(destination):
        raise FileExistsError(f"Repository destination already exists: {destination}")
    if not parent.is_dir():
        raise ValueError(f"The destination parent is not a directory: {parent}")
    return destination


def publish_directory(staged, destination):
    # POSIX rename() can silently replace an empty directory. Use exclusive rename.
    if os.name == "nt":
        os.rename(staged, destination)
        return
    library = ctypes.CDLL(None, use_errno=True)
    source_name = os.fsencode(staged)
    target_name = os.fsencode(destination)
    if sys.platform.startswith("linux") and hasattr(library, "renameat2"):
        rename = library.renameat2
        rename.argtypes = (ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_uint)
        # AT_FDCWD and RENAME_NOREPLACE, respectively.
        result = rename(-100, source_name, -100, target_name, 1)
    elif sys.platform == "darwin" and hasattr(library, "renamex_np"):
        rename = library.renamex_np
        rename.argtypes = (ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint)
        result = rename(source_name, target_name, 4)  # RENAME_EXCL
    else:
        raise OSError("This platform has no supported exclusive directory rename")
    if result:
        error = ctypes.get_errno()
        raise OSError(error, os.strerror(error), destination)


@contextmanager
def sibling_staging(parent):
    temporary = parent / f".reviewed-repo-{uuid4().hex}"
    # mkdir is exclusive. Use inherited Windows ACLs as for the requested destination.
    temporary.mkdir(mode=0o777 if os.name == "nt" else 0o700)
    try:
        yield temporary
    finally:
        remove_owned_tree(temporary, parent)


def remove_owned_tree(path, parent):
    if review.is_link(path) or path.resolve().parent != parent.resolve():
        raise OSError(f"The repository staging directory changed unexpectedly: {path}")
    root = path.resolve()

    def retry_readonly_file(remove, name, info):
        target = Path(name)
        if (os.name != "nt" or remove is not os.unlink or not isinstance(info[1], PermissionError) or
                review.is_link(target) or not target.resolve().is_relative_to(root)):
            raise info[1]
        # Git for Windows makes loose object files read-only.
        target.chmod(stat.S_IWRITE)
        remove(name)

    shutil.rmtree(root, onerror=retry_readonly_file)


def stage_commit(staged, files, identity):
    git(staged, "init", "--quiet", "--initial-branch=main", "--object-format=sha1", "--template=")
    git(staged, "config", "core.autocrlf", "false")
    for name, data in files.items():
        target = staged / review.safe_path(name)
        target.parent.mkdir(parents=True, exist_ok=True)
        with target.open("xb") as stream:
            stream.write(data)
    names = sorted(files)
    entries = "".join(f"./{name}\n" for name in names).encode("utf-8")
    blobs = git(staged, "hash-object", "-w", "--no-filters", "--stdin-paths", data=entries)
    ids = blobs.decode("ascii").splitlines()
    if len(ids) != len(names):
        raise ValueError("Git did not insert one blob per reviewed file")
    expected = dict(zip(names, ids))
    index = "".join(f"100644 {blob}\t{name}\0" for name, blob in expected.items()).encode("utf-8")
    git(staged, "update-index", "-z", "--index-info", data=index)
    tree = git(staged, "write-tree").decode("ascii").strip()
    commit = git(staged, "commit-tree", tree, "-m", "Introduce AntColonySim, a native ant colony simulator",
                 "-m", "Publish the independently reviewed C++ engine, DOS save support, "
                 "platform adapters, headless tests and Windows packaging. The game "
                 "and graphical importer prepare data from the player's own DOS installation.",
                 "-m", "Start the public history from the reviewed source tree. "
                 "Original game data, development captures and private Git objects are excluded.",
                 identity=identity).decode("ascii").strip()
    git(staged, "update-ref", BRANCH, commit, "0" * 40)
    return commit, expected


def verify_commit(staged, commit, files, expected):
    logical_index = {}
    for row in review.fields(git(staged, "ls-files", "--stage", "-z")):
        key, name = row.split("\t", 1)
        logical_index[name] = tuple(key.split())
    tree = {}
    for row in review.fields(git(staged, "ls-tree", "-r", "-z", commit)):
        key, name = row.split("\t", 1)
        tree[name] = tuple(key.split())
    if (logical_index != {name: ("100644", blob, "0") for name, blob in expected.items()} or
            tree != {name: ("100644", "blob", blob) for name, blob in expected.items()}):
        raise ValueError("The committed tree or Git index differs from the approved paths")
    blobs = io.BytesIO(git(staged, "cat-file", "--batch",
                          data="".join(f"{oid}\n" for oid in expected.values()).encode("ascii")))
    for name, oid in expected.items():
        data = files[name]
        if (blobs.readline() != f"{oid} blob {len(data)}\n".encode("ascii") or
                blobs.read(len(data)) != data or blobs.read(1) != b"\n" or
                (staged / name).read_bytes() != data):
            raise ValueError(f"The committed or working tree bytes differ: {name}")
    if blobs.read():
        raise ValueError("Unexpected Git blob output")
    if (git(staged, "rev-list", "--all", "--parents").decode("ascii").splitlines() != [commit] or
            git(staged, "for-each-ref", "--format=%(refname)").decode("ascii").splitlines() != [BRANCH] or
            git(staged, "symbolic-ref", "HEAD").decode("ascii").strip() != BRANCH or
            git(staged, "remote") or
            os.path.lexists(staged / ".git/objects/info/alternates") or
            os.path.lexists(staged / ".git/objects/info/http-alternates")):
        raise ValueError("The prepared repository has unexpected history, refs or object sources")
    if git(staged, "status", "--porcelain=v1", "--untracked-files=all"):
        raise ValueError("The approved source does not produce a clean Git checkout")


def prepare(root, private_review, requested, author_name, author_email):
    identity = author_name, author_email
    if any(not value.strip() or any(c in value for c in "\r\n\0<>") for value in identity):
        raise ValueError("Supply a public author name and email without control characters")
    root = Path(root).resolve(strict=True)
    private_review = Path(private_review).resolve(strict=True)
    destination = destination_path(root, Path(requested))
    with isolated_git():
        if Path(os.fsdecode(git(root, "rev-parse", "--show-toplevel").rstrip(b"\r\n"))).resolve() != root:
            raise ValueError("The private source must be the root of a Git checkout")
        revision = git(root, "rev-parse", "--verify", "HEAD")
        if (git(root, "status", "--porcelain=v1", "--untracked-files=all") or
                any(row[0] != "H" for row in review.fields(git(root, "ls-files", "-v", "-z")))):
            raise ValueError("Use a clean, complete checkout of the private reviewed source")
        reviewed_ledger = private_review.read_bytes()
        payloads = review.release_payloads(root, private_review)
        if (revision != git(root, "rev-parse", "--verify", "HEAD") or
                reviewed_ledger != private_review.read_bytes() or
                git(root, "status", "--porcelain=v1", "--untracked-files=all")):
            raise ValueError("The private checkout or ledger changed during source review")
        if missing := VERIFIER_FILES - payloads.keys():
            raise ValueError("Missing approved verifier inputs: " + ", ".join(sorted(missing)))
        if (any(name.casefold() == LEDGER for name in payloads) or
                reviewed_ledger in payloads.values()):
            raise ValueError("The private review ledger must be excluded from the approved payload")
        if any(part.endswith((" ", ".")) for name in payloads for part in review.safe_path(name).parts):
            raise ValueError("Approved source contains a path with a Windows alias")
        ledger = public_ledger(payloads)
        archive = io.BytesIO()
        review.write_payloads(archive, payloads)
        files = {**payloads, LEDGER: ledger}
        with sibling_staging(destination.parent) as directory:
            staged = directory / "repository"
            staged.mkdir()
            commit, expected = stage_commit(staged, files, identity)
            verify_commit(staged, commit, files, expected)
            if review.release_payloads(staged, staged / LEDGER) != payloads:
                raise ValueError("The public ledger does not reproduce the privately approved release")
            publish_directory(staged, destination)
    return PreparedRepository(destination, commit, review.sha256(ledger),
                              review.sha256(archive.getvalue()), len(payloads))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--review", type=Path)
    parser.add_argument("--author-name", required=True)
    parser.add_argument("--author-email", required=True)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    try:
        result = prepare(args.root, args.review or args.root / LEDGER, args.destination,
                         args.author_name, args.author_email)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        detail = error.stderr.decode("utf-8", errors="replace").strip() if (
            isinstance(error, subprocess.CalledProcessError) and error.stderr) else str(error)
        print(f"prepare_public_repo: {detail}", file=sys.stderr)
        return 1
    print(f"Prepared local repository at {result.path} ({result.reviewed_files} reviewed files)")
    print(f"commit={result.commit}\nledger_sha256={result.ledger_sha256}"
          f"\narchive_sha256={result.archive_sha256}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
