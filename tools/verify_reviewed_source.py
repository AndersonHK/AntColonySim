"""Build a reviewed source ZIP in temporary storage and verify its synthetic tests."""

import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zipfile

import source_distribution as review


def exact_hash(value, length):
    if not re.fullmatch(f"[0-9a-fA-F]{{{length}}}", value):
        raise argparse.ArgumentTypeError(f"Expected exactly {length} hexadecimal digits")
    return value.lower()


def stage_reviewed_source(root, scratch, commit, ledger_sha256, archive_sha256):
    if review.git(root, "rev-parse", "HEAD").decode("ascii").strip() != commit:
        raise ValueError("The checkout does not match the separately approved commit")
    if review.git(root, "status", "--porcelain=v1", "--untracked-files=all"):
        raise ValueError("Use a clean checkout of the reviewed revision")

    ledger = root / "docs" / "source-review.tsv"
    if review.sha256(ledger.read_bytes()) != ledger_sha256:
        raise ValueError("The source ledger does not match its approved SHA-256")
    payloads = review.release_payloads(root, ledger)
    extra = review.inventory(root).keys() - payloads.keys() - {"docs/source-review.tsv"}
    if extra:
        raise ValueError("The tagged tree contains files outside the reviewed archive and ledger")
    if "CMakeLists.txt" not in payloads or "headless/Check.cpp" not in payloads:
        raise ValueError("The reviewed ZIP must include the portable build and its headless tests")

    archive = scratch / "reviewed-source.zip"
    review.export_archive(archive, payloads)
    if review.sha256(archive.read_bytes()) != archive_sha256:
        raise ValueError("The canonical ZIP does not match its approved SHA-256")
    source = scratch / "source"
    source.mkdir()
    # The export gate has already checked every member name, mode, and exact bytes.
    with zipfile.ZipFile(archive) as bundle:
        bundle.extractall(source)
    return source


def run_core_checks(source, build):
    subprocess.run(
        ["cmake", "-S", str(source), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release",
         "-DANTCOLONYSIM_BUILD_HOST=OFF", "-DANTCOLONYSIM_BUILD_IMPORTER=OFF", "-DBUILD_TESTING=ON",
         "-DANTCOLONYSIM_TEST_DATA:PATH="], check=True,
    )
    subprocess.run(
        ["cmake", "--build", str(build), "--config", "Release", "--target", "AntColonySimCheck",
         "--parallel", "1"], check=True,
    )
    subprocess.run(
        ["ctest", "--test-dir", str(build), "-C", "Release", "-R", "^antcolonysim-core$",
         "--no-tests=error", "--output-on-failure"], check=True,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--commit", required=True, type=lambda value: exact_hash(value, 40))
    parser.add_argument("--ledger-sha256", required=True, type=lambda value: exact_hash(value, 64))
    parser.add_argument("--archive-sha256", required=True, type=lambda value: exact_hash(value, 64))
    args = parser.parse_args()
    try:
        with tempfile.TemporaryDirectory(prefix="reviewed-source-") as directory:
            scratch = Path(directory)
            source = stage_reviewed_source(
                args.root.resolve(strict=True), scratch, args.commit, args.ledger_sha256, args.archive_sha256,
            )
            run_core_checks(source, scratch / "build")
    except (OSError, ValueError, subprocess.CalledProcessError, zipfile.BadZipFile) as error:
        print(f"verify_reviewed_source: {error}", file=sys.stderr)
        return 1
    print(f"Verified reviewed source ZIP {args.archive_sha256} at commit {args.commit}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
