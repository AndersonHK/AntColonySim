import csv
from pathlib import Path
import shutil
import stat
import sys
import unittest
from uuid import uuid4
import zipfile


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import source_distribution as source


class SourceDistributionTest(unittest.TestCase):
    def setUp(self):
        scratch = Path(__file__).resolve().parents[1] / "work"
        scratch.mkdir(exist_ok=True)
        self.workspace = scratch / f"source-test-{uuid4().hex}"
        self.workspace.mkdir()
        self.addCleanup(shutil.rmtree, self.workspace)
        self.root = self.workspace / "source"
        self.root.mkdir()
        source.git(self.root, "init", "-q")
        self.review = self.workspace / "review.tsv"
        self.approved = {
            "README.md": b"# Synthetic source fixture\n",
            "NOTICE.md": b"Generated fixture only.\n",
            "CONTRIBUTING.md": b"Generated fixture only.\n",
            "LICENSE.txt": b"Synthetic license field for exercising the exporter.\n",
            "main.cpp": b"int main() { return 0; }\n",
        }
        for name, data in self.approved.items():
            (self.root / name).write_bytes(data)

    def ledger(self, disposition=None):
        disposition = disposition or {}
        rows = {
            name: (disposition.get(name, "include"), source.sha256(data))
            for name, data in self.approved.items()
        }
        for name in disposition.keys() - rows.keys():
            rows[name] = (disposition[name], "")
        with self.review.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream, delimiter="\t")
            writer.writerow(source.REVIEW_FIELDS)
            for name, (state, digest) in rows.items():
                writer.writerow((name, state, digest, "generated test evidence"))

    def test_exact_export_and_atomic_nonreplacement(self):
        self.ledger()
        data = source.release_payloads(self.root, self.review)
        archive = self.workspace / "source.zip"
        second = self.workspace / "second.zip"
        source.export_archive(archive, data)
        source.export_archive(second, data)
        source.check_archive(archive, self.approved)
        self.assertEqual(archive.read_bytes(), second.read_bytes())
        with self.assertRaisesRegex(ValueError, "already exists"):
            source.export_archive(archive, data)
        self.assertEqual(archive.read_bytes(), second.read_bytes())
        with second.open("ab") as appended:
            appended.write(b"unexpected bytes after the end of the ZIP")
        with self.assertRaisesRegex(ValueError, "noncanonical"):
            source.check_archive(second, self.approved)
        with zipfile.ZipFile(archive, "a") as extra:
            extra.writestr(".git/config", "private")
        with self.assertRaisesRegex(ValueError, "differ"):
            source.check_archive(archive, self.approved)

    def test_unknown_held_and_changed_payloads_block(self):
        file = self.root / "unknown.md"
        file.write_text("synthetic")
        self.ledger()
        with self.assertRaisesRegex(ValueError, "unknown.md: no review disposition"):
            source.release_payloads(self.root, self.review)
        self.ledger({"unknown.md": "hold"})
        with self.assertRaisesRegex(ValueError, "unknown.md: hold"):
            source.release_payloads(self.root, self.review)
        self.ledger({"unknown.md": "local-only"})
        self.assertEqual(source.release_payloads(self.root, self.review), self.approved)
        (self.root / "main.cpp").write_text("int main() { return 1; }")
        with self.assertRaisesRegex(ValueError, "main.cpp: changed since review"):
            source.release_payloads(self.root, self.review)

    def test_license_remains_required(self):
        self.ledger({"LICENSE.txt": "local-only"})
        with self.assertRaisesRegex(ValueError, "LICENSE notice"):
            source.release_payloads(self.root, self.review)
        self.ledger({"main.cpp": "hold"})
        with self.assertRaisesRegex(ValueError, "main.cpp: hold") as problem:
            source.release_payloads(self.root, self.review)
        self.assertNotIn("LICENSE notice", str(problem.exception))

    def test_private_or_binary_payload_is_rejected_despite_review(self):
        with self.assertRaisesRegex(ValueError, "Private tree"):
            source.source_payload("assets/table.inc", b"synthetic")
        with self.assertRaisesRegex(ValueError, "binary payload"):
            source.source_payload("table.inc", b"synthetic\0")
        with self.assertRaisesRegex(ValueError, "file type"):
            source.source_payload("program.exe", b"synthetic")
        for pack in ("NATIVE-TABLES.BIN", "NATIVE-ROOMS.BIN"):
            with self.subTest(pack=pack), self.assertRaisesRegex(ValueError, "file type"):
                source.source_payload(pack, b"synthetic")
        with self.assertRaisesRegex(ValueError, "Unsafe path"):
            source.source_payload("../file.md", b"synthetic")

    def test_only_the_approved_icon_can_be_exported(self):
        logo = "branding/engine.ico"
        art = (Path(__file__).resolve().parents[1] / logo).read_bytes()
        (self.root / "branding").mkdir()
        (self.root / logo).write_bytes(art)
        self.ledger()
        with self.assertRaisesRegex(ValueError, "branding/engine.ico: no review disposition"):
            source.release_payloads(self.root, self.review)

        self.approved[logo] = art
        self.ledger()
        payloads = source.release_payloads(self.root, self.review)
        self.assertEqual(payloads, self.approved)
        archive = self.workspace / "branded-source.zip"
        source.export_archive(archive, payloads)
        source.check_archive(archive, self.approved)
        (self.root / logo).write_bytes(art + b"changed")
        with self.assertRaisesRegex(ValueError, "branding/engine.ico: changed since review"):
            source.release_payloads(self.root, self.review)
        with self.assertRaisesRegex(ValueError, "Unrecognized application icon"):
            source.source_payload(logo, art + b"changed")
        (self.root / logo).write_bytes(art)

        for name in ("branding/other.svg", "branding/alternate.ico"):
            with self.subTest(path=name):
                (self.root / name).write_bytes(art)
                self.approved[name] = art
                self.ledger()
                with self.assertRaisesRegex(ValueError, "file type"):
                    source.release_payloads(self.root, self.review)
                self.ledger({name: "exclude"})
                self.assertEqual(
                    source.release_payloads(self.root, self.review),
                    {path: data for path, data in self.approved.items() if path != name},
                )
                (self.root / name).unlink()
                del self.approved[name]

    def test_zip_cannot_substitute_symlink_for_regular_file(self):
        archive = self.workspace / "forged.zip"
        with zipfile.ZipFile(archive, "w") as stream:
            entry = zipfile.ZipInfo("README.md")
            entry.create_system = 3
            entry.external_attr = (stat.S_IFLNK | 0o777) << 16
            stream.writestr(entry, "a path")
        with self.assertRaisesRegex(ValueError, "Unexpected metadata"):
            source.check_archive(archive, {"README.md": b"a path"})


if __name__ == "__main__":
    unittest.main()
