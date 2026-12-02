"""Build a current-user x64 Windows Installer from the trusted ZIP payload."""

import argparse
import re
import uuid
from contextlib import suppress
from pathlib import Path

from build_icon import icon_bytes
from package_windows import EXECUTABLES, PRODUCT_NAME, check_binary

PAYLOAD = {
    EXECUTABLES[0]: ("ApplicationExe", "ANTCOL~1.EXE"),
    EXECUTABLES[1]: ("ImporterExe", "ACSIMP~1.EXE"),
    "README.txt": ("Readme", "README.TXT"),
    "RELEASE-NOTES.txt": ("ReleaseNotes", "RELNOTES.TXT"),
    "NOTICES.txt": ("Notices", "NOTICES.TXT"),
}
RELEASE_FAMILY = uuid.UUID("f7678260-2400-4909-be52-8c473e0fedbd")
INSTALL_PREFERENCES = r"Software\AntColonySim"
# Read the previous per-user MSI's settings only when migrating an installed product.
LEGACY_PREFERENCES = r"Software\SimAntLegacyEngine"
PRODUCT = PRODUCT_NAME
PRODUCT_ICON = "AntColonySim.ico"
MISSING_SOURCE = (
    "Choose the folder containing your original DOS installation. "
    "It must contain SIMANT.EXE and the SHARED and HCEGANT archive pairs."
)
# Existence check before the transaction. The importer performs full validation.
VALIDATE_SOURCE = r"""
Session.Property("DOSDIR_READY") = "";
var source = Session.Property("DOSDIR");
try {
    var fs = new ActiveXObject("Scripting.FileSystemObject");
    var files = ["SIMANT.EXE", "SHARED.DAT", "SHARED.NDX", "HCEGANT.DAT", "HCEGANT.NDX"];
    var valid = /^(?:[a-zA-Z]:[\\/]|[\\/]{2})/.test(source) && fs.FolderExists(source);
    for (var i = 0; valid && i < files.length; ++i) {
        valid = fs.FileExists(fs.BuildPath(source, files[i]));
    }
    if (valid) Session.Property("DOSDIR_READY") = "1";
} catch (exception) {
    Session.Property("DOSDIR_READY") = "";
}
"""


def identity(value):
    return "{" + str(value).upper() + "}"


def validated_version(value):
    if not re.fullmatch(r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)", value):
        raise ValueError("ProductVersion must be a numeric major.minor.build version.")
    if any(number > cap for number, cap in zip(map(int, value.split(".")), (255, 255, 65535))):
        raise ValueError("ProductVersion exceeds Windows Installer limits.")
    return value


def release_rtf(text):
    result = [r"{\rtf1\ansi\deff0{\fonttbl{\f0 Segoe UI;}}\fs18 "]
    for character in text.replace("\r\n", "\n"):
        if character == "\n":
            result.append(r"\par " + "\n")
        elif character == "\t":
            result.append(r"\tab ")
        elif character in r"\{}":
            result.append("\\" + character)
        elif 32 <= ord(character) < 127:
            result.append(character)
        elif ord(character) >= 128:
            encoded = character.encode("utf-16-le")
            for index in range(0, len(encoded), 2):
                word = int.from_bytes(encoded[index:index + 2], "little", signed=True)
                result.append(fr"\u{word}?")
    return "".join(result) + "}"


def set_sequence(db, table, action, sequence):
    view = db.OpenView(f"UPDATE ^{table}^ SET ^Sequence^={sequence} WHERE ^Action^='{action}'".replace("^", chr(96)))
    try:
        view.Execute(None)
    finally:
        view.Close()


def add_ui(msi, db, product, notes):
    msi.add_data(db, "TextStyle", [("Body", "Segoe UI", 9, None, 0), ("Heading", "Segoe UI", 13, None, 1)])

    def dialog(name, first, default, cancel="Cancel"):
        return msi.Dialog(db, name, 50, 50, 390, 235, 3, product + " Setup", first, default, cancel)

    welcome = dialog("ReleaseNotesDialog", "Next", "Next")
    welcome.text("Title", 18, 13, 352, 19, 3, r"{\Heading}Release notes")
    welcome.control("Notes", "ScrollableText", 18, 43, 354, 147, 7, None, release_rtf(notes), "Next", None)
    welcome.pushbutton("Next", 220, 206, 70, 18, 3, "Next >", "Cancel").event("NewDialog", "DosFolderDialog")
    welcome.pushbutton("Cancel", 301, 206, 70, 18, 3, "Cancel", "Next").event("EndDialog", "Exit")

    folder = dialog("DosFolderDialog", "Path", "Install")
    folder.text("Title", 18, 13, 352, 19, 3, r"{\Heading}Locate the DOS game files")
    folder.text("Description", 18, 46, 353, 68, 3,
                "Enter or browse to your original DOS installation directory. Setup validates its data "
                "and prepares a local copy for this Windows account. Updates and uninstall leave "
                "prepared data and saves in place.")
    folder.control("Path", "Edit", 18, 120, 273, 20, 7, "DOSDIR", None, "Browse", None)
    folder.pushbutton("Browse", 301, 120, 70, 20, 3, "Browse...", "Back").event("SpawnDialog", "BrowseDosDialog")
    folder.pushbutton("Back", 139, 206, 70, 18, 3, "< Back", "Install").event("NewDialog", "ReleaseNotesDialog")
    install = folder.pushbutton("Install", 220, 206, 70, 18, 3, "Install", "Cancel")
    install.event("DoAction", "ValidateDosSource", "1", 1)
    install.event("SpawnDialog", "InvalidDosDialog", "NOT DOSDIR_READY", 2)
    install.event("EndDialog", "Return", 'DOSDIR_READY = "1"', 3)
    folder.pushbutton("Cancel", 301, 206, 70, 18, 3, "Cancel", "Path").event("EndDialog", "Exit")

    browse = dialog("BrowseDosDialog", "Location", "Select")
    browse.text("Title", 18, 13, 352, 19, 3, r"{\Heading}Browse for existing DOS files")
    volumes = 0x003F0000  # Windows Installer volume kinds in the directory combo.
    browse.control("Location", "DirectoryCombo", 18, 43, 282, 18, 3 | volumes, "BROWSEDOS", None, "Up", None)
    browse.pushbutton("Up", 310, 43, 61, 18, 3, "Up", "Folders").event("DirectoryListUp", "0")
    browse.control("Folders", "DirectoryList", 18, 69, 353, 98, 7, "BROWSEDOS", None, "BrowsePath", None)
    browse.control("BrowsePath", "PathEdit", 18, 176, 353, 18, 7, "BROWSEDOS", None, "Select", None)
    select = browse.pushbutton("Select", 220, 206, 70, 18, 3, "Select", "Cancel")
    select.event("[DOSDIR]", "[BROWSEDOS]", "1", 1)
    select.event("EndDialog", "Return", "1", 2)
    browse.pushbutton("Cancel", 301, 206, 70, 18, 3, "Cancel", "Location").event("EndDialog", "Return")

    for name, text, end in (
        ("InvalidDosDialog", MISSING_SOURCE, "Return"),
        ("ExitDialog", "Setup is complete. Open the application from the Start menu.", "Return"),
        ("FatalError", "Setup could not install or prepare the local data. Check the selected DOS folder "
                       "and rerun setup with msiexec /L*V setup.log for details.", "Exit"),
        ("UserExit", "Setup was cancelled.", "Exit"),
    ):
        message = dialog(name, "Close", "Close", "Close")
        message.text("Description", 18, 35, 352, 90, 3, text)
        message.pushbutton("Close", 301, 206, 70, 18, 3, "Close", None).event("EndDialog", end)
    msi.add_data(db, "InstallUISequence", [
        ("SetBrowseFolder", "NOT Installed", 1210),
        ("ReleaseNotesDialog", "NOT Installed", 1220),
    ])


def add_installation(msi, db, version, staged):
    family, product, registry = RELEASE_FAMILY, PRODUCT, INSTALL_PREFERENCES
    upgrade = identity(family)

    def data(table, *items):
        msi.add_data(db, table, items)

    def component(name, folder, key):
        # Every key path now belongs to the AntColonySim registry tree.
        key_name = f"component:{name}:{registry}"
        data("Component", (name, identity(uuid.uuid5(family, key_name)), folder, 260, None, key))
        data("FeatureComponents", ("Main", name))

    data("Property", ("UpgradeCode", upgrade), ("INSTALLLEVEL", "1"), ("ARPNOMODIFY", "1"),
         ("DefaultUIFont", "Body"),
         ("SecureCustomProperties", "DOSDIR;INSTALLDIR;SAVEDINSTALLDIR;SAVEDDOSDIR;"
                                    "LEGACYINSTALLDIR;LEGACYDOSDIR;OLDERPRODUCTS;NEWERPRODUCTS"))
    data("Upgrade", (upgrade, None, version, None, 1, None, "OLDERPRODUCTS"),
         (upgrade, version, None, None, 2, None, "NEWERPRODUCTS"))
    data("LaunchCondition", ("VersionNT64", "This package requires 64-bit Windows."),
         ("NOT ALLUSERS", "Install this package for the current Windows account."),
         ("Installed OR NOT NEWERPRODUCTS", "A newer version is already installed."))
    data("Directory", ("TARGETDIR", None, "SourceDir"), ("LocalAppDataFolder", "TARGETDIR", "."),
         ("UserPrograms", "LocalAppDataFolder", "Programs"), ("INSTALLDIR", "UserPrograms", "ANTCOL~1|" + product),
         ("ProgramMenuFolder", "TARGETDIR", "."), ("StartMenuDir", "ProgramMenuFolder", "ANTCOL~1|" + product))
    data("AppSearch", ("SAVEDINSTALLDIR", "InstalledLocation"), ("SAVEDDOSDIR", "ImportedSource"),
         ("LEGACYINSTALLDIR", "LegacyInstalledLocation"), ("LEGACYDOSDIR", "LegacyImportedSource"))
    data("RegLocator", ("InstalledLocation", 1, registry, "InstallLocation", 18),
         ("ImportedSource", 1, registry, "DosSource", 18),
         ("LegacyInstalledLocation", 1, LEGACY_PREFERENCES, "InstallLocation", 18),
         ("LegacyImportedSource", 1, LEGACY_PREFERENCES, "DosSource", 18))
    data("CustomAction",
         ("RestoreInstallFolder", 51, "INSTALLDIR", "[SAVEDINSTALLDIR]"),
         ("RestoreDosSource", 51, "DOSDIR", "[SAVEDDOSDIR]"),
         ("RestoreLegacyInstallFolder", 51, "INSTALLDIR", "[LEGACYINSTALLDIR]"),
         ("RestoreLegacyDosSource", 51, "DOSDIR", "[LEGACYDOSDIR]"),
         ("SetBrowseFolder", 51, "BROWSEDOS", "[WindowsFolder]"),
         ("ValidateDosSource", 37, None, VALIDATE_SOURCE),
         ("ReportMissingDosSource", 19, None, MISSING_SOURCE),
         ("PrepareLocalData", 18 + 1024, "ImporterExe", '"[DOSDIR]\\." "[INSTALLDIR]data"'))
    data("Error", (1722, "A setup program could not complete. For data import, verify the selected "
                         "original DOS installation and review the installer log. "
                         "Action [2], file [3], arguments [4]."))
    for sequence in ("InstallUISequence", "InstallExecuteSequence"):
        set_sequence(db, sequence, "LaunchConditions", 250)
        data(sequence, ("RestoreInstallFolder", "SAVEDINSTALLDIR AND NOT INSTALLDIR", 710),
             ("RestoreDosSource", "SAVEDDOSDIR AND NOT DOSDIR", 711),
             ("RestoreLegacyInstallFolder", "OLDERPRODUCTS AND LEGACYINSTALLDIR AND NOT INSTALLDIR", 712),
             ("RestoreLegacyDosSource", "OLDERPRODUCTS AND LEGACYDOSDIR AND NOT DOSDIR", 713))
    # Let the former package remove its own components inside the transaction,
    # before authoring a script for the new filenames and shortcuts.
    set_sequence(db, "InstallExecuteSequence", "RemoveExistingProducts", 1510)
    installing = 'NOT Installed AND NOT REMOVE~="ALL"'
    data("InstallExecuteSequence", ("ValidateDosSource", installing, 1004),
         ("ReportMissingDosSource", installing + " AND NOT DOSDIR_READY", 1005),
         ("PrepareLocalData", installing + " AND $ComponentImporterExe=3", 4100))

    msi.Feature(db, "Main", product, "Application files and per-user shortcuts", 1, directory="INSTALLDIR")
    cab = msi.CAB("Application.cab")
    for filename, (file_id, short) in PAYLOAD.items():
        owner, registry_id = "Component" + file_id, "Installed" + file_id
        component(owner, "INSTALLDIR", registry_id)
        data("Registry", (registry_id, 1, registry + r"\Components", file_id, version, owner))
        path = staged / filename
        position, _ = cab.append(str(path), filename, file_id)
        data("File", (file_id, owner, short + "|" + filename, path.stat().st_size, None, None, 512, position))

    component("Preferences", "INSTALLDIR", "InstallLocation")
    data("Registry", ("InstallLocation", 1, registry, "InstallLocation", "[INSTALLDIR]", "Preferences"),
         ("DosSource", 1, registry, "DosSource", "[DOSDIR]", "Preferences"))
    component("MenuShortcut", "StartMenuDir", "MenuInstalled")
    data("Registry", ("MenuInstalled", 1, registry + r"\Components", "StartMenu", version, "MenuShortcut"))
    data("Shortcut", ("LaunchApplication", "StartMenuDir", "ANTCOL~1|" + product, "MenuShortcut",
                      "[#ApplicationExe]", '--data "[INSTALLDIR]data"', product,
                      None, None, None, 1, "INSTALLDIR"))
    data("RemoveFile", ("RemoveEmptyStartMenu", "MenuShortcut", None, "StartMenuDir", 2))
    cab.commit(db)


def query(db, sql, columns):
    view = db.OpenView(sql.replace("^", chr(96)))
    try:
        view.Execute(None)
        while record := view.Fetch():
            yield tuple(record.GetString(i) if typ is str else record.GetInteger(i)
                        for i, typ in enumerate(columns, 1))
    finally:
        view.Close()


def verify_inventory(msi, path, staged, version):
    family, product = RELEASE_FAMILY, PRODUCT
    db = msi.OpenDatabase(str(path), msi.MSIDBOPEN_READONLY)
    props = dict(query(db, "SELECT ^Property^, ^Value^ FROM ^Property^", (str, str)))
    if props.get("ProductCode") != identity(uuid.uuid5(family, "product:" + version)):
        raise ValueError("MSI identity does not correspond to the release.")
    if (props.get("ProductName") != product or props.get("ProductVersion") != version or
            props.get("UpgradeCode") != identity(family) or props.get("ALLUSERS")):
        raise ValueError("Incorrect MSI product, version, current-user context, or upgrade family.")
    files = {name.split("|")[-1]: size for name, size in
             query(db, "SELECT ^FileName^, ^FileSize^ FROM ^File^", (str, int))}
    if files != {name: (staged / name).stat().st_size for name in PAYLOAD}:
        raise ValueError("MSI file table does not match the ZIP staging payload.")
    registry_keys = set(query(db, "SELECT ^Root^, ^Key^ FROM ^Registry^", (int, str)))
    if registry_keys != {(1, INSTALL_PREFERENCES), (1, INSTALL_PREFERENCES + r"\Components")}:
        raise ValueError("MSI writes outside the current user's AntColonySim settings keys.")
    shortcuts = list(query(db, "SELECT ^Name^, ^Directory_^, ^Target^, ^Arguments^ FROM ^Shortcut^",
                           (str, str, str, str)))
    if shortcuts != [("ANTCOL~1|" + product, "StartMenuDir", "[#ApplicationExe]", '--data "[INSTALLDIR]data"')]:
        raise ValueError("MSI Start menu shortcut does not match the staged application.")
    icons = list(query(db, "SELECT ^Name^ FROM ^Icon^", (str,)))
    if props.get("ARPPRODUCTICON") != PRODUCT_ICON or icons != [(PRODUCT_ICON,)]:
        raise ValueError("MSI Programs and Features icon does not match the public stream.")
    summary = db.GetSummaryInformation(0)
    template = summary.GetProperty(msi.PID_TEMPLATE)
    if isinstance(template, bytes):
        template = template.decode("ascii")
    word_count = summary.GetProperty(msi.PID_WORDCOUNT)
    if template != "x64;1033" or word_count != 10:
        raise ValueError(f"Incorrect x64 current-user package summary ({template!r}, {word_count!r}).")


def build_msi(staging, destination, version):
    try:
        import msilib
        from msilib import schema, sequence
    except ImportError as error:
        raise RuntimeError("The Windows Python environment must provide msilib.") from error

    version = validated_version(version)
    staging, destination = Path(staging).resolve(), Path(destination).resolve()
    if {entry.name for entry in staging.iterdir()} != set(PAYLOAD):
        raise ValueError("Staging must contain exactly the five trusted release files.")
    for name in PAYLOAD:
        path = staging / name
        if not path.is_file() or path.is_symlink() or path.resolve().parent != staging:
            raise ValueError("Invalid trusted payload path: " + name)
    for executable in EXECUTABLES:
        check_binary(staging / executable, ())
    icon = icon_bytes()
    notes = (staging / "RELEASE-NOTES.txt").read_text(encoding="utf-8-sig")
    destination.parent.mkdir(parents=True, exist_ok=True)

    temporary = destination.parent / (".build-msi-" + uuid.uuid4().hex)
    temporary.mkdir()
    package = temporary / "Application.msi"
    icon_file = temporary / PRODUCT_ICON
    try:
        product_code = identity(uuid.uuid5(RELEASE_FAMILY, "product:" + version))
        database = msilib.init_database(str(package), schema, PRODUCT, product_code, version, PRODUCT)
        try:
            summary = database.GetSummaryInformation(20)
            summary.SetProperty(msilib.PID_TEMPLATE, "x64;1033")
            summary.SetProperty(msilib.PID_WORDCOUNT, 10)
            summary.SetProperty(msilib.PID_PAGECOUNT, 500)
            summary.Persist()
            summary = None
            msilib.add_tables(database, sequence)
            add_installation(msilib, database, version, staging)
            icon_file.write_bytes(icon)
            msilib.add_data(database, "Icon", [(PRODUCT_ICON, msilib.Binary(str(icon_file)))])
            msilib.add_data(database, "Property", [("ARPPRODUCTICON", PRODUCT_ICON)])
            add_ui(msilib, database, PRODUCT, notes)
            database.Commit()
        finally:
            database = None
        verify_inventory(msilib, package, staging, version)
        package.replace(destination)
    finally:
        with suppress(OSError):
            package.unlink(missing_ok=True)
            icon_file.unlink(missing_ok=True)
            temporary.rmdir()
    return product_code


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--payload", type=Path, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--output", type=Path, required=True)
    options = parser.parse_args()
    print(build_msi(options.payload, options.output, options.version))
