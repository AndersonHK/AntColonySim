"""Device-free structural checks of the current-user installer."""

import importlib.util
import os
import sys
import tempfile
import unittest
import uuid
from contextlib import ExitStack
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import build_msi
from build_icon import icon_bytes
from test_windows_package_data import MANIFEST, synthetic_pe


def read_icon_stream(package):
    import ctypes

    installer = ctypes.WinDLL("msi")
    uint = ctypes.c_uint
    pointer = ctypes.POINTER(uint)
    open_database = installer.MsiOpenDatabaseW
    open_database.argtypes = (ctypes.c_wchar_p, ctypes.c_void_p, pointer)
    open_view = installer.MsiDatabaseOpenViewW
    open_view.argtypes = (uint, ctypes.c_wchar_p, pointer)
    installer.MsiViewExecute.argtypes = (uint, uint)
    installer.MsiViewFetch.argtypes = (uint, pointer)
    installer.MsiRecordDataSize.argtypes = (uint, uint)
    installer.MsiRecordDataSize.restype = uint
    installer.MsiRecordReadStream.argtypes = (uint, uint, ctypes.c_void_p, pointer)
    installer.MsiCloseHandle.argtypes = (uint,)

    def check(status):
        if status:
            raise ctypes.WinError(status)

    with ExitStack() as handles:
        def acquire(function, *args):
            value = uint()
            check(function(*args, ctypes.byref(value)))
            handles.callback(installer.MsiCloseHandle, value)
            return value

        database = acquire(open_database, str(package), None)
        sql = f"SELECT ^Data^ FROM ^Icon^ WHERE ^Name^='{build_msi.PRODUCT_ICON}'".replace("^", chr(96))
        view = acquire(open_view, database, sql)
        check(installer.MsiViewExecute(view, 0))
        record = acquire(installer.MsiViewFetch, view)
        size = uint(installer.MsiRecordDataSize(record, 1))
        data = ctypes.create_string_buffer(size.value)
        check(installer.MsiRecordReadStream(record, 1, data, ctypes.byref(size)))
        return data.raw[:size.value]


@unittest.skipUnless(os.name == "nt" and importlib.util.find_spec("msilib"), "requires Windows msilib")
class MsiPackageCheck(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.gettempdir()) / ("antcolonysim-msi-fixture-" + uuid.uuid4().hex)
        self.root.mkdir()
        self.payload = self.root / "stage"
        self.payload.mkdir()
        for name in build_msi.PAYLOAD:
            (self.payload / name).write_text("Synthetic payload for " + name + "\n", encoding="utf-8")
        (self.payload / "RELEASE-NOTES.txt").write_text("Build changes\nTabs\tand braces {a}\nRésumé\n", encoding="utf-8")
        (self.payload / "AntColonySim.exe").write_bytes(synthetic_pe(icon_bytes(), manifest=MANIFEST))
        (self.payload / "antcolonysim-import.exe").write_bytes(synthetic_pe(icon_bytes(), manifest=MANIFEST))

    def tearDown(self):
        for file in self.payload.iterdir():
            file.unlink()
        self.payload.rmdir()
        for file in self.root.iterdir():
            file.unlink()
        self.root.rmdir()

    def test_package_tables_and_upgrade_identity(self):
        import msilib

        first = self.root / "one.msi"
        second = self.root / "two.msi"
        one = build_msi.build_msi(self.payload, first, "0.1.2")
        two = build_msi.build_msi(self.payload, second, "0.1.3")
        self.assertNotEqual(one, two)
        self.assertEqual(one, "{CFE80221-CA6E-5C48-BBA1-4E3B082C3A7C}")
        database = msilib.OpenDatabase(str(second), msilib.MSIDBOPEN_READONLY)
        where = build_msi.query
        upgrades = set(where(
            database,
            "SELECT ^UpgradeCode^, ^VersionMin^, ^VersionMax^, ^Attributes^, ^ActionProperty^ FROM ^Upgrade^",
            (str, str, str, int, str),
        ))
        family = "{F7678260-2400-4909-BE52-8C473E0FEDBD}"
        self.assertEqual(upgrades, {
            (family, "", "0.1.3", 1, "OLDERPRODUCTS"),
            (family, "0.1.3", "", 2, "NEWERPRODUCTS"),
        })
        props = dict(where(database, "SELECT ^Property^, ^Value^ FROM ^Property^", (str, str)))
        self.assertEqual(props["ProductName"], "AntColonySim")
        self.assertFalse(props.get("ALLUSERS"))
        dirs = {name: (parent, path) for name, parent, path in where(
            database, "SELECT ^Directory^, ^Directory_Parent^, ^DefaultDir^ FROM ^Directory^", (str,) * 3)}
        self.assertEqual(dirs["INSTALLDIR"], ("UserPrograms", "ANTCOL~1|AntColonySim"))
        self.assertEqual(dirs["StartMenuDir"], ("ProgramMenuFolder", "ANTCOL~1|AntColonySim"))
        files = {key: name.split("|")[-1] for key, name in where(
            database, "SELECT ^File^, ^FileName^ FROM ^File^", (str, str))}
        self.assertEqual(files["ApplicationExe"], "AntColonySim.exe")
        self.assertEqual(files["ImporterExe"], "antcolonysim-import.exe")
        shortcuts = list(where(database, "SELECT ^Name^, ^Target^, ^Arguments^ FROM ^Shortcut^", (str,) * 3))
        self.assertEqual(shortcuts, [("ANTCOL~1|AntColonySim", "[#ApplicationExe]", '--data "[INSTALLDIR]data"')])
        components = dict(where(database, "SELECT ^Component^, ^ComponentId^ FROM ^Component^", (str, str)))
        for name, component in components.items():
            expected = build_msi.identity(uuid.uuid5(
                build_msi.RELEASE_FAMILY, f"component:{name}:{build_msi.INSTALL_PREFERENCES}"))
            previous = build_msi.identity(uuid.uuid5(build_msi.RELEASE_FAMILY, "component:" + name))
            intermediate = build_msi.identity(uuid.uuid5(build_msi.RELEASE_FAMILY, f"component:{name}:antcolonysim"))
            self.assertEqual(component, expected)
            self.assertNotIn(component, (previous, intermediate))
        self.assertEqual(len(set(components.values())), len(components))
        actions = {
            name: (kind, source, target)
            for name, kind, source, target in where(
                database,
                "SELECT ^Action^, ^Type^, ^Source^, ^Target^ FROM ^CustomAction^",
                (str, int, str, str),
            )
        }
        self.assertEqual(actions["PrepareLocalData"],
                         (1042, "ImporterExe", '"[DOSDIR]\\." "[INSTALLDIR]data"'))
        self.assertEqual(actions["ValidateDosSource"][0], 37)
        self.assertEqual(actions["ReportMissingDosSource"][0], 19)
        self.assertEqual(actions["RestoreInstallFolder"], (51, "INSTALLDIR", "[SAVEDINSTALLDIR]"))
        self.assertEqual(actions["RestoreDosSource"], (51, "DOSDIR", "[SAVEDDOSDIR]"))
        self.assertEqual(actions["RestoreLegacyInstallFolder"], (51, "INSTALLDIR", "[LEGACYINSTALLDIR]"))
        self.assertEqual(actions["RestoreLegacyDosSource"], (51, "DOSDIR", "[LEGACYDOSDIR]"))
        locators = {key: (hive, path, value) for key, hive, path, value in where(
            database, "SELECT ^Signature_^, ^Root^, ^Key^, ^Name^ FROM ^RegLocator^", (str, int, str, str))}
        search = dict(where(database, "SELECT ^Property^, ^Signature_^ FROM ^AppSearch^", (str, str)))
        self.assertEqual({prop: locators[signature] for prop, signature in search.items()}, {
            "SAVEDINSTALLDIR": (1, build_msi.INSTALL_PREFERENCES, "InstallLocation"),
            "SAVEDDOSDIR": (1, build_msi.INSTALL_PREFERENCES, "DosSource"),
            "LEGACYINSTALLDIR": (1, build_msi.LEGACY_PREFERENCES, "InstallLocation"),
            "LEGACYDOSDIR": (1, build_msi.LEGACY_PREFERENCES, "DosSource"),
        })
        timing = dict(where(database, "SELECT ^Action^, ^Sequence^ FROM ^InstallExecuteSequence^", (str, int)))
        conditions = dict(where(database, "SELECT ^Action^, ^Condition^ FROM ^InstallExecuteSequence^", (str, str)))
        self.assertIn('NOT REMOVE~="ALL"', conditions["PrepareLocalData"])
        self.assertIn("$ComponentImporterExe=3", conditions["PrepareLocalData"])
        self.assertLess(timing["FindRelatedProducts"], timing["RestoreInstallFolder"])
        self.assertLess(timing["AppSearch"], timing["RestoreDosSource"])
        for table in ("InstallExecuteSequence", "InstallUISequence"):
            restore = {action: (condition, sequence) for action, condition, sequence in where(
                database, f"SELECT ^Action^, ^Condition^, ^Sequence^ FROM ^{table}^", (str, str, int))
                if action.startswith("Restore")}
            self.assertEqual(restore, {
                "RestoreInstallFolder": ("SAVEDINSTALLDIR AND NOT INSTALLDIR", 710),
                "RestoreDosSource": ("SAVEDDOSDIR AND NOT DOSDIR", 711),
                "RestoreLegacyInstallFolder": ("OLDERPRODUCTS AND LEGACYINSTALLDIR AND NOT INSTALLDIR", 712),
                "RestoreLegacyDosSource": ("OLDERPRODUCTS AND LEGACYDOSDIR AND NOT DOSDIR", 713),
            })
        self.assertLess(timing["ValidateDosSource"], timing["InstallInitialize"])
        self.assertLess(timing["InstallInitialize"], timing["RemoveExistingProducts"])
        self.assertLess(timing["RemoveExistingProducts"], timing["ProcessComponents"])
        self.assertLess(timing["InstallFiles"], timing["PrepareLocalData"])
        self.assertLess(timing["PrepareLocalData"], timing["InstallFinalize"])
        controls = {
            (dialog, control): (kind, prop, text)
            for dialog, control, kind, prop, text in where(
                database,
                "SELECT ^Dialog_^, ^Control^, ^Type^, ^Property^, ^Text^ FROM ^Control^",
                (str, str, str, str, str),
            )
        }
        self.assertEqual(controls["DosFolderDialog", "Path"][:2], ("Edit", "DOSDIR"))
        self.assertEqual(controls["BrowseDosDialog", "Folders"][:2], ("DirectoryList", "BROWSEDOS"))
        self.assertEqual(controls["ReleaseNotesDialog", "Notes"][0], "ScrollableText")
        self.assertIn(r"R\u233?sum\u233?", controls["ReleaseNotesDialog", "Notes"][2])
        self.assertIn(r"\{a\}", controls["ReleaseNotesDialog", "Notes"][2])
        writes = set(where(database, "SELECT ^Root^, ^Key^ FROM ^Registry^", (int, str)))
        self.assertEqual(writes, {(1, build_msi.INSTALL_PREFERENCES),
                                  (1, build_msi.INSTALL_PREFERENCES + r"\Components")})
        remove = list(where(database, "SELECT ^FileName^, ^DirProperty^, ^InstallMode^ FROM ^RemoveFile^",
                            (str, str, int)))
        self.assertEqual(remove, [("", "StartMenuDir", 2)])

    def test_stage_and_version_rejections(self):
        output = self.root / "reject.msi"
        with self.assertRaisesRegex(ValueError, "ProductVersion"):
            build_msi.build_msi(self.payload, output, "256.0.0")
        (self.payload / "foreign.dat").write_bytes(b"untrusted")
        with self.assertRaisesRegex(ValueError, "exactly the five"):
            build_msi.build_msi(self.payload, output, "0.1.0")
        self.assertFalse(output.exists())

    def test_public_application_icon_is_an_msi_stream(self):
        import msilib

        package = self.root / "icon.msi"
        build_msi.build_msi(self.payload, package, "0.1.3")
        database = msilib.OpenDatabase(str(package), msilib.MSIDBOPEN_READONLY)
        where = build_msi.query
        properties = dict(where(database, "SELECT ^Property^, ^Value^ FROM ^Property^", (str, str)))
        self.assertEqual(properties["ARPPRODUCTICON"], build_msi.PRODUCT_ICON)
        files = {name.split("|")[-1] for (name,) in where(database, "SELECT ^FileName^ FROM ^File^", (str,))}
        self.assertEqual(files, set(build_msi.PAYLOAD))
        shortcuts = list(where(database, "SELECT ^Target^, ^Icon_^ FROM ^Shortcut^", (str, str)))
        self.assertEqual(shortcuts, [("[#ApplicationExe]", "")])
        icons = list(where(database, "SELECT ^Name^ FROM ^Icon^", (str,)))
        self.assertEqual(icons, [(build_msi.PRODUCT_ICON,)])
        database.Close()
        self.assertEqual(read_icon_stream(package), icon_bytes())

    def test_msi_rejects_an_executable_with_different_art(self):
        (self.payload / "AntColonySim.exe").write_bytes(
            synthetic_pe(icon_bytes(), manifest=MANIFEST, foreign_frame=True))
        output = self.root / "unreviewed-icon.msi"
        with self.assertRaisesRegex(ValueError, "icon frame"):
            build_msi.build_msi(self.payload, output, "0.1.3")
        self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main()
