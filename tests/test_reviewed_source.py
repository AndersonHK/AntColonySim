import csv
from pathlib import Path
import sys
import shutil
import stat
import unittest
from uuid import uuid4

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import source_distribution as review
from verify_reviewed_source import stage_reviewed_source


class ReviewedSourceTest(unittest.TestCase):
    def setUp(self):
        scratch = Path(__file__).resolve().parents[1] / "work"
        scratch.mkdir(exist_ok=True)
        self.work = scratch / f"source-gate-test-{uuid4().hex}"
        self.work.mkdir()
        self.addCleanup(self.remove_fixture)
        self.root = self.work / "checkout"
        self.root.mkdir()
        review.git(self.root, "init", "-q")
        review.git(self.root, "config", "core.autocrlf", "false")
        self.payloads = {
            "README.md": b"Synthetic fixture\n",
            "NOTICE.md": b"Synthetic notice\n",
            "CONTRIBUTING.md": b"Synthetic instructions\n",
            "LICENSE.txt": b"Synthetic license fixture\n",
            "CMakeLists.txt": b"# Synthetic build fixture\n",
            "headless/Check.cpp": b"int main() {}\n",
        }
        for name, data in self.payloads.items():
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.ledger = self.root / "docs" / "source-review.tsv"
        self.ledger.parent.mkdir()
        with self.ledger.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
            writer.writerow(review.REVIEW_FIELDS)
            writer.writerow(("docs/source-review.tsv", "local-only", "", "Separate digest fixture"))
            for name, data in self.payloads.items():
                writer.writerow((name, "include", review.sha256(data), "Synthetic review fixture"))
        archive = self.work / "approved.zip"
        review.export_archive(archive, self.payloads)
        self.archive_sha = review.sha256(archive.read_bytes())
        self.stage = self.work / "stage"
        self.stage.mkdir()
        self.commit = self.commit_tree()

    def remove_fixture(self):
        for blob in (self.root / ".git" / "objects").rglob("*"):
            if blob.is_file():
                blob.chmod(stat.S_IRUSR | stat.S_IWUSR)
        shutil.rmtree(self.work)

    def commit_tree(self):
        review.git(self.root, "add", ".")
        review.git(self.root, "-c", "user.name=Synthetic Test", "-c", "user.email=test@example.invalid",
                   "-c", "commit.gpgsign=false", "commit", "-qm", "Synthetic release fixture")
        return review.git(self.root, "rev-parse", "HEAD").decode("ascii").strip()

    def verify(self, commit=None, ledger=None, archive=None):
        return stage_reviewed_source(self.root, self.stage, commit or self.commit,
                                     ledger or review.sha256(self.ledger.read_bytes()),
                                     archive or self.archive_sha)

    def test_exact_clean_tree_is_staged(self):
        result = self.verify()
        self.assertEqual((result / "headless" / "Check.cpp").read_bytes(), self.payloads["headless/Check.cpp"])
        self.assertFalse((result / "docs" / "source-review.tsv").exists())

    def test_wrong_hashes_block_before_source_extraction(self):
        with self.assertRaisesRegex(ValueError, "approved commit"):
            self.verify(commit="0" * 40)
        with self.assertRaisesRegex(ValueError, "approved SHA-256"):
            self.verify(ledger="0" * 64)
        with self.assertRaisesRegex(ValueError, "canonical ZIP"):
            self.verify(archive="0" * 64)
        self.assertFalse((self.stage / "source").exists())

    def test_unapproved_checkout_bytes_block(self):
        extra = self.root / "private.md"
        extra.write_bytes(b"Synthetic local-only fixture\n")
        with self.assertRaisesRegex(ValueError, "clean checkout"):
            self.verify()
        with self.ledger.open("a", encoding="utf-8") as out:
            out.write("private.md\tlocal-only\t\tSynthetic exclusion fixture\n")
        with self.assertRaisesRegex(ValueError, "tagged tree contains files outside"):
            self.verify(commit=self.commit_tree())


if __name__ == "__main__":
    unittest.main()
