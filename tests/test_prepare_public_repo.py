import csv
import os
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch
from uuid import uuid4


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import prepare_public_repo as preparation
import source_distribution as source
import verify_reviewed_source as verifier


class PreparePublicRepositoryTest(unittest.TestCase):
    def setUp(self):
        scratch = Path(__file__).resolve().parents[1] / "work"
        scratch.mkdir(exist_ok=True)
        self.workspace = scratch.resolve() / f"prepare-repo-test-{uuid4().hex}"
        self.workspace.mkdir()
        self.addCleanup(preparation.remove_owned_tree, self.workspace, self.workspace.parent)
        self.root = self.workspace / "private checkout"
        self.root.mkdir()
        self.destination = self.workspace / "fresh repo"
        self.review = self.workspace / "private.tsv"
        self.approved = {
            "README.md": b"# Synthetic export\r\n",
            "NOTICE.md": b"Public fixture notice.\n",
            "CONTRIBUTING.md": b"Public fixture contribution guide.\n",
            "LICENSE.txt": b"Synthetic fixture license.\n",
            "CMakeLists.txt": b"# Synthetic build entry.\n",
            "headless/Check.cpp": b"int main() { return 0; }\n",
            "tools/source_distribution.py": b"# Synthetic inventory-tool path.\n",
            "tools/verify_reviewed_source.py": b"# Synthetic verifier path.\n",
            ".github/workflows/reviewed-source.yml": b"name: Synthetic verifier workflow\n",
        }
        self.identity = ("Synthetic Maintainer", "maintainer@example.invalid")
        self.enterContext(preparation.isolated_git())
        self.git("init", "--quiet", "--template=")
        self.git("config", "core.autocrlf", "false")
        secret = self.root / "private-history.txt"
        secret.write_bytes(b"historical input absent from the public tree\n")
        self.commit("Private fixture history")
        self.old_commit = self.git("rev-parse", "HEAD").strip()
        self.old_blob = self.git("rev-parse", "HEAD:private-history.txt").strip()
        self.git("tag", "private-tag")
        self.git("branch", "private-branch")
        self.git("remote", "add", "origin", "https://private.example.invalid/no-network")
        secret.unlink()
        for name, data in self.approved.items():
            self.write(name, data)
        self.write("local-only.md", b"Private source note.\n")
        self.ledger()
        self.write(preparation.LEDGER, self.review.read_bytes())
        self.commit("Approved fixture source")

    def git(self, *args):
        return preparation.git(self.root, *args)

    def commit(self, message):
        self.git("add", "-A")
        preparation.git(self.root, "commit", "-q", "-m", message, identity=self.identity)

    def write(self, name, data):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def ledger(self, overrides=None):
        rows = {name: ("include", source.sha256(data)) for name, data in self.approved.items()}
        rows.update({
            preparation.LEDGER: ("local-only", ""),
            "local-only.md": ("local-only", ""),
            "private-history.txt": ("exclude", ""),
        })
        rows.update(overrides or {})
        with self.review.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
            writer.writerow(source.REVIEW_FIELDS)
            for name, (disposition, digest) in sorted(rows.items()):
                writer.writerow((name, disposition, digest, "Private evidence fixture omitted."))

    def invoke(self, destination=None, ledger=None):
        return preparation.prepare(self.root, ledger or self.review, destination or self.destination,
                                   *self.identity)

    def assert_no_staging(self):
        self.assertEqual(list(self.workspace.glob(".reviewed-repo-*")), [])

    def test_fresh_commit_matches_source_and_existing_verifier(self):
        before = self.git("rev-parse", "HEAD")
        injected = dict(os.environ, GIT_DIR=str(self.root / ".git"),
                        GIT_ALTERNATE_OBJECT_DIRECTORIES=str(self.root / ".git/objects"))
        with patch.object(os, "environ", injected):
            result = self.invoke(ledger=self.root / preparation.LEDGER)
        self.assertEqual(result.path, self.destination)
        self.assertEqual(result.reviewed_files, len(self.approved))
        self.assertEqual(self.git("rev-parse", "HEAD"), before)
        ledger = self.destination / preparation.LEDGER
        self.assertNotIn(b"Private evidence fixture", ledger.read_bytes())
        self.assertNotIn(b"local-only.md", ledger.read_bytes())
        self.assertEqual(source.release_payloads(self.destination, ledger), self.approved)

        def public_git(*args):
            return preparation.git(self.destination, *args)

        self.assertEqual(public_git("rev-list", "--all", "--parents").splitlines(),
                         [result.commit.encode("ascii")])
        self.assertEqual(public_git("for-each-ref", "--format=%(refname)").splitlines(),
                         [b"refs/heads/main"])
        self.assertFalse(public_git("remote"))
        self.assertFalse((self.destination / ".git/objects/info/alternates").exists())
        for oid in (self.old_commit, self.old_blob):
            with self.assertRaises(subprocess.CalledProcessError):
                public_git("cat-file", "-e", oid.decode("ascii"))
        self.assertFalse((self.destination / "local-only.md").exists())
        scratch = self.workspace / "ci"
        scratch.mkdir()
        extracted = verifier.stage_reviewed_source(
            self.destination, scratch, result.commit, result.ledger_sha256, result.archive_sha256)
        self.assertEqual({p.relative_to(extracted).as_posix(): p.read_bytes()
                          for p in extracted.rglob("*") if p.is_file()}, self.approved)
        self.assert_no_staging()

    def test_review_hold_blocks_without_creating_output(self):
        self.ledger({"headless/Check.cpp": ("hold", source.sha256(self.approved["headless/Check.cpp"]))})
        with self.assertRaisesRegex(ValueError, "headless/Check.cpp: hold"):
            self.invoke()
        self.assertFalse(self.destination.exists())
        self.assert_no_staging()

    def test_dirty_checkout_and_hidden_index_changes_block(self):
        self.write("dirty.md", b"Uncommitted.\n")
        with self.assertRaisesRegex(ValueError, "clean, complete checkout"):
            self.invoke()
        (self.root / "dirty.md").unlink()
        self.git("update-index", "--assume-unchanged", "--", "README.md")
        with self.assertRaisesRegex(ValueError, "clean, complete checkout"):
            self.invoke()
        self.assertFalse(self.destination.exists())
        self.assert_no_staging()

    def test_existing_inside_and_racing_destinations_are_protected(self):
        with self.assertRaisesRegex(ValueError, "outside"):
            self.invoke(self.root / "nested")
        self.assertFalse((self.root / "nested").exists())
        self.destination.mkdir()
        with self.assertRaises(FileExistsError):
            self.invoke()
        self.assertEqual(list(self.destination.iterdir()), [])
        self.destination.rmdir()
        publish = preparation.publish_directory

        def race(staged, target):
            target.mkdir()
            publish(staged, target)

        with patch.object(preparation, "publish_directory", race), self.assertRaises(OSError):
            self.invoke()
        self.assertEqual(list(self.destination.iterdir()), [])
        self.assert_no_staging()

    def test_private_ledger_cannot_be_an_approved_file(self):
        private_path = self.root / preparation.LEDGER
        self.ledger({preparation.LEDGER: ("include", source.sha256(private_path.read_bytes()))})
        with self.assertRaisesRegex(ValueError, "private review ledger"):
            self.invoke()
        self.assertFalse(self.destination.exists())
        self.assert_no_staging()


if __name__ == "__main__":
    unittest.main()
