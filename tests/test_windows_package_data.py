"""Check the Windows package's artwork and external data boundaries."""

from pathlib import Path
import json
import shutil
import struct
import sys
import unittest
from uuid import uuid4
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import package_windows as package


MANIFEST = b'''<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3">
    <security><requestedPrivileges>
      <requestedExecutionLevel level="asInvoker" uiAccess="false"/>
    </requestedPrivileges></security>
  </trustInfo>
</assembly>'''


def synthetic_pe(ico=None, *, group_id=package.APPLICATION_ICON_GROUP, foreign_frame=False,
                 extra_frame=False, planes=None, manifest=None, manifest_id=1,
                 extra_resource=None, unreferenced=b"", section_padding=b""):
    image = bytearray(512)
    image[:2] = b"MZ"
    struct.pack_into("<I", image, 60, 64)
    root_count = 2 * (ico is not None) + (manifest is not None) + (extra_resource is not None)
    struct.pack_into("<4sHH", image, 64, b"PE\0\0", 0x8664, int(root_count > 0))
    struct.pack_into("<H", image, 84, 240)
    struct.pack_into("<H", image, 88, 0x20b)
    if not root_count:
        return image

    rva = 4096
    resource = bytearray(16 + 8 * root_count)

    def write_directory(offset, children):
        struct.pack_into("<HH", resource, offset + 12, 0, len(children))
        for index, child in enumerate(children):
            struct.pack_into("<II", resource, offset + 16 + index * 8, *child)

    def directory(children):
        offset = len(resource)
        resource.extend(bytes(16 + 8 * len(children)))
        write_directory(offset, children)
        return offset | 0x80000000

    def resource_data(payload):
        leaf = len(resource)
        resource.extend(struct.pack("<IIII", rva + leaf + 16, len(payload), 0, 0))
        resource.extend(payload)
        return directory([(1033, leaf)])

    records = []
    if ico is not None:
        count, = struct.unpack_from("<H", ico, 4)
        group = bytearray(ico[:6])
        frames = []
        for index in range(count):
            entry = 6 + index * 16
            frame_id = index + 1
            size, start = struct.unpack_from("<II", ico, entry + 8)
            payload = bytearray(ico[start:start + size])
            if foreign_frame and index == 0:
                payload[-1] ^= 1
            group_entry = bytearray(ico[entry:entry + 12])
            if planes is not None:
                struct.pack_into("<H", group_entry, 4, planes)
            group.extend(group_entry + struct.pack("<H", frame_id))
            frames.append((frame_id, resource_data(payload)))
        if extra_frame:
            frames.append((count + 1, resource_data(b"unreviewed")))
        records.extend([(3, directory(frames)), (14, directory([(group_id, resource_data(group))]))])
    if manifest is not None:
        records.append((24, directory([(manifest_id, resource_data(manifest))])))
    if extra_resource is not None:
        kind, name, contents = extra_resource
        records.append((kind, directory([(name, resource_data(contents))])))
    write_directory(0, records)
    resource.extend(unreferenced)
    struct.pack_into("<II", image, 88 + 112 + 2 * 8, rva, len(resource))
    struct.pack_into("<8sIIII", image, 88 + 240, b".rsrc", len(resource), rva,
                     len(resource) + len(section_padding), len(image))
    return image + resource + section_padding


class PackageDataCheck(unittest.TestCase):
    def setUp(self):
        scratch = Path(__file__).resolve().parents[1] / "work"
        scratch.mkdir(exist_ok=True)
        self.root = scratch / f"package-data-test-{uuid4().hex}"
        self.root.mkdir()
        self.addCleanup(shutil.rmtree, self.root)

        tables = bytearray(b"SATBLPK1" + struct.pack("<HH", 3, 6))
        for tag, declared_size in package.TABLE_SECTION_BYTES.items():
            tables.extend(struct.pack("<4sI", tag.encode("ascii"), declared_size))
            tables.extend(b"\xa7" * declared_size)
        (self.root / "NATIVE-TABLES.BIN").write_bytes(tables)
        self.rooms = b"SAROOM01\x26\x00" + b"\x01\x01\x0b\x33\x09\x00\x00\x5a" * 38
        (self.root / "NATIVE-ROOMS.BIN").write_bytes(self.rooms)

    def test_house_data_is_detected_inside_binary(self):
        signatures = package.prepared_signatures(self.root)
        self.assertEqual(signatures[-1], ("private house scenes", self.rooms))
        exe = self.root / "synthetic.exe"
        pe = synthetic_pe()
        exe.write_bytes(pe)
        package.check_binary(exe, signatures)
        exe.write_bytes(pe + self.rooms)
        with self.assertRaisesRegex(ValueError, "private house scenes embedded"):
            package.check_binary(exe, signatures)

    def test_truncated_room_data_is_rejected(self):
        (self.root / "NATIVE-ROOMS.BIN").write_bytes(self.rooms[:-1])
        with self.assertRaisesRegex(ValueError, "scene size"):
            package.prepared_signatures(self.root)

    def test_branded_zip_inventory_is_the_same_as_msi_staging(self):
        from build_icon import icon_bytes
        import build_msi

        binaries = self.root / "binaries"
        binaries.mkdir()
        (binaries / "AntColonySim.exe").write_bytes(synthetic_pe(icon_bytes(), manifest=MANIFEST))
        (binaries / "antcolonysim-import.exe").write_bytes(synthetic_pe(icon_bytes(), manifest=MANIFEST))
        output = self.root / "output"
        package.package(binaries, output, self.root)
        version = (package.ROOT / "VERSION").read_text().strip()
        archive = output / f"antcolonysim-{version}-windows-x64-playtest.zip"
        expected = {"AntColonySim.exe", "antcolonysim-import.exe", "README.txt", "RELEASE-NOTES.txt", "NOTICES.txt"}
        self.assertEqual(expected, set(build_msi.PAYLOAD))
        with ZipFile(archive) as zipped:
            self.assertEqual(len(zipped.namelist()), len(expected))
            self.assertEqual(set(zipped.namelist()), expected)
            for name in expected:
                self.assertEqual(zipped.read(name), (output / "payload" / name).read_bytes())
        receipt = json.loads((output / "windows-receipt.json").read_text(encoding="utf-8"))
        self.assertEqual(receipt["product"], "AntColonySim")
        self.assertEqual(set(receipt["files"]), expected)

    def test_optional_edition_profile_is_rejected_inside_binary(self):
        events = b"SAEVENTS" + struct.pack("<HHHBBHHHhh", 1, 1, 19, 1, 0, 1,
                                           200, 71, -7, 25)
        file = self.root / "NATIVE-PROFILE.BIN"
        file.write_bytes(events)
        signatures = package.prepared_signatures(self.root)
        self.assertEqual(signatures[-1], ("private edition profile", events))
        exe = self.root / "synthetic.exe"
        exe.write_bytes(synthetic_pe() + events)
        with self.assertRaisesRegex(ValueError, "private edition profile embedded"):
            package.check_binary(exe, signatures)
        file.write_bytes(events[:-1])
        with self.assertRaisesRegex(ValueError, "event composition record"):
            package.prepared_signatures(self.root)

        score_chunk = b"SCOR" + struct.pack("<H", 42) + b"\xa5" * 42
        actor_chunk = b"ACTR" + struct.pack("<H", 148) + b"\xbb" * 148
        raid_chunk = b"RSTR" + struct.pack("<H", 24) + b"\xc1" * 24
        file.write_bytes(events + score_chunk + actor_chunk + raid_chunk)
        self.assertEqual(package.prepared_signatures(self.root)[-1][1],
                         events + score_chunk + actor_chunk + raid_chunk)
        file.write_bytes(events + score_chunk + score_chunk)
        with self.assertRaisesRegex(ValueError, "Unexpected private event composition data"):
            package.prepared_signatures(self.root)

    def test_game_requires_the_reviewed_icon_group_and_frames(self):
        from build_icon import icon_bytes

        ico = icon_bytes()
        exe = self.root / package.EXECUTABLES[0]
        exe.write_bytes(synthetic_pe(ico))
        package.check_binary(exe, [])
        exe.write_bytes(synthetic_pe(ico, planes=1))
        package.check_binary(exe, [])
        for options, expected in [
            ({"group_id": package.APPLICATION_ICON_GROUP + 1}, "icon group"),
            ({"foreign_frame": True}, "icon frame"),
            ({"extra_frame": True}, "icon group differs"),
            ({"planes": 2}, "icon directory differs"),
        ]:
            with self.subTest(options=options):
                exe.write_bytes(synthetic_pe(ico, **options))
                with self.assertRaisesRegex(ValueError, expected):
                    package.check_binary(exe, [])
        exe.write_bytes(synthetic_pe())
        with self.assertRaisesRegex(ValueError, "icon group"):
            package.check_binary(exe, [])

    def test_importer_requires_the_reviewed_icon(self):
        from build_icon import icon_bytes

        exe = self.root / package.EXECUTABLES[1]
        exe.write_bytes(synthetic_pe(icon_bytes()))
        package.check_binary(exe, [])
        for data, expected in ((synthetic_pe(), "icon group"),
                               (synthetic_pe(icon_bytes(), foreign_frame=True), "icon frame")):
            exe.write_bytes(data)
            with self.assertRaisesRegex(ValueError, expected):
                package.check_binary(exe, [])

    def test_only_reviewed_pe_resources_may_accompany_the_manifest(self):
        from build_icon import icon_bytes

        for name in package.EXECUTABLES:
            ico = icon_bytes()
            exe = self.root / name
            exe.write_bytes(synthetic_pe(ico, manifest=MANIFEST, section_padding=bytes(4)))
            package.check_binary(exe, [])
            for options, expected in [
                ({"extra_resource": (10, 1, b"unreviewed data")}, "Unexpected PE resource type 10"),
                ({"manifest_id": 2}, "manifest resource ID 1"),
                ({"unreferenced": b"unreviewed data"}, "outside the reviewed PE resources"),
                ({"section_padding": b"unreviewed data"}, "outside the reviewed PE resources"),
            ]:
                with self.subTest(executable=name, options=options):
                    exe.write_bytes(synthetic_pe(ico, manifest=MANIFEST, **options))
                    with self.assertRaisesRegex(ValueError, expected):
                        package.check_binary(exe, [])

    def test_common_controls_manifest_is_specific_to_game(self):
        from build_icon import icon_bytes

        contents = package.TRUST + package.WINDOW_DPI + package.COMMON_CONTROLS
        manifest = f'<assembly xmlns="{package.ASM}" manifestVersion="1.0">{contents}</assembly>'.encode()
        game = self.root / package.EXECUTABLES[0]
        game.write_bytes(synthetic_pe(icon_bytes(), manifest=manifest))
        package.check_binary(game, [])
        game.write_bytes(synthetic_pe(icon_bytes(), manifest=manifest.replace(b"6.0.0.0", b"7.0.0.0")))
        with self.assertRaisesRegex(ValueError, "Windows application manifest"):
            package.check_binary(game, [])
        importer = self.root / package.EXECUTABLES[1]
        importer.write_bytes(synthetic_pe(icon_bytes(), manifest=manifest))
        with self.assertRaisesRegex(ValueError, "Windows application manifest"):
            package.check_binary(importer, [])

    def test_manifest_cannot_hold_extra_text_or_metadata(self):
        exe = self.root / package.EXECUTABLES[1]
        for payload in (
            MANIFEST + b"unreviewed data",
            MANIFEST + b"<!-- unreviewed data -->",
            MANIFEST + b"<?other unreviewed?>",
            MANIFEST.replace(b"</assembly>", b"<description>Unreviewed</description></assembly>"),
            MANIFEST.replace(b'manifestVersion="1.0"', b'manifestVersion="1.0" xmlns:q="unused"'),
        ):
            with self.subTest(manifest=payload):
                exe.write_bytes(synthetic_pe(manifest=payload))
                with self.assertRaisesRegex(ValueError, "Windows application manifest"):
                    package.check_binary(exe, [])


if __name__ == "__main__":
    unittest.main()
