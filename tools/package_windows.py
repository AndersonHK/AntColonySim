"""Assemble the AntColonySim Windows ZIP from an explicit file inventory."""

import argparse
from contextlib import contextmanager
import hashlib
import json
from pathlib import Path
import shutil
import struct
import uuid
import xml.etree.ElementTree as ET
import zipfile

ROOT = Path(__file__).resolve().parents[1]
PRODUCT_NAME = "AntColonySim"
EXECUTABLES = (f"{PRODUCT_NAME}.exe", "antcolonysim-import.exe")
DOCUMENTS = ("README.txt", "RELEASE-NOTES.txt", "NOTICES.txt")
PAYLOAD = (*EXECUTABLES, *DOCUMENTS)
TABLE_SECTION_BYTES = {"MAPS": 504, "ROCK": 204, "YARD": 1360, "SPDR": 800, "ROOM": 83, "RULE": 323}
APPLICATION_ICON_GROUP = 101
RT_ICON, RT_GROUP_ICON, RT_MANIFEST = 3, 14, 24
MANIFEST_ID = 1
ASM = "urn:schemas-microsoft-com:asm.v1"
APP = "urn:schemas-microsoft-com:asm.v3"
DPI_2005 = "http://schemas.microsoft.com/SMI/2005/WindowsSettings"
DPI_2016 = "http://schemas.microsoft.com/SMI/2016/WindowsSettings"
TRUST = f'''<trustInfo xmlns="{APP}"><security><requestedPrivileges>
<requestedExecutionLevel level="asInvoker" uiAccess="false"/>
</requestedPrivileges></security></trustInfo>'''
WINDOW_DPI = f'''<application xmlns="{APP}"><windowsSettings>
<dpiAware xmlns="{DPI_2005}">true/pm</dpiAware>
<dpiAwareness xmlns="{DPI_2016}">PerMonitorV2</dpiAwareness>
</windowsSettings></application>'''
COMMON_CONTROLS = '''<dependency><dependentAssembly><assemblyIdentity
    type="win32" name="Microsoft.Windows.Common-Controls" version="6.0.0.0"
    processorArchitecture="*" publicKeyToken="6595b64144ccf1df" language="*"/>
    </dependentAssembly></dependency>'''


@contextmanager
def packaging_directory(parent):
    # Inherit the build folder ACL so that the MSI builder can read these files too.
    path = parent / (".assembling-" + uuid.uuid4().hex)
    path.mkdir()
    try:
        yield path
    finally:
        shutil.rmtree(path)

def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def manifest_shape(element):
    if (element.tail or "").strip():
        raise ValueError("Unexpected Windows application manifest text")
    return (element.tag, tuple(sorted(element.attrib.items())), (element.text or "").strip(),
            tuple(sorted(manifest_shape(child) for child in element)))


def check_manifest(payload, *, game):
    # RC/MT can choose different whitespace and quotation styles. Check the actual XML,
    # including metadata that ElementTree normally discards, before comparing its structure.
    rejected = "Unexpected Windows application manifest content"
    try:
        text = payload.decode("utf-8-sig")
        if "<!" in text:
            raise ValueError(rejected)
        parser = ET.XMLPullParser(events=("start", "start-ns", "pi"))
        parser.feed(text)
        parser.close()
        root = None
        for event, value in parser.read_events():
            if event == "pi":
                raise ValueError(rejected)
            if event == "start-ns" and (value[0] or value[1] not in {ASM, APP, DPI_2005, DPI_2016}):
                raise ValueError(rejected)
            if event == "start" and root is None:
                root = value
        shape = manifest_shape(root)
    except (UnicodeError, ET.ParseError) as error:
        raise ValueError("Invalid Windows application manifest") from error

    variants = (TRUST, TRUST + WINDOW_DPI, TRUST + WINDOW_DPI + COMMON_CONTROLS) if game else (TRUST,)
    expected = [manifest_shape(ET.fromstring(f'<assembly xmlns="{ASM}" manifestVersion="1.0">'
                                             f'{contents}</assembly>')) for contents in variants]
    if shape not in expected:
        raise ValueError(rejected)


def pe_resources(data, at_rva, rva, size, *, game, branded):
    if rva == size == 0:
        return {}, {}
    if not rva or size < 16:
        raise ValueError("Invalid PE resource directory")
    base = at_rva(rva, size)
    resource = memoryview(data)[base:base + size]
    occupied = bytearray(size)

    def claim(offset, length):
        if offset < 0 or offset + length > size or any(occupied[offset:offset + length]):
            raise ValueError("Invalid or overlapping PE resource data")
        occupied[offset:offset + length] = b"\1" * length

    def entries(offset):
        if offset + 16 > size:
            raise ValueError("Truncated PE resource directory")
        named, numeric = struct.unpack_from("<HH", resource, offset + 12)
        start, count = offset + 16, named + numeric
        if start + count * 8 > size:
            raise ValueError("Truncated PE resource entries")
        claim(offset, 16 + count * 8)
        return struct.iter_unpack("<II", resource[start:start + count * 8])

    def subtree(value):
        if not value & 0x80000000:
            raise ValueError("Invalid PE resource tree")
        return entries(value & 0x7fffffff)

    types = {RT_ICON: {}, RT_GROUP_ICON: {}, RT_MANIFEST: {}}
    found = set()
    for kind, names in entries(0):
        if kind not in types:
            raise ValueError(f"Unexpected PE resource type {kind}")
        if not branded and kind != RT_MANIFEST:
            raise ValueError("Embedded icon resource is allowed only in the packaged executables")
        if kind in found:
            raise ValueError("Duplicate PE resource type")
        found.add(kind)
        children = types[kind]
        for name, languages in subtree(names):
            if not 0 < name <= 0xffff or name in children:
                raise ValueError("Invalid or duplicate PE resource ID")
            if kind == RT_MANIFEST and name != MANIFEST_ID:
                raise ValueError("Expected PE application manifest resource ID 1")
            language_entries = list(subtree(languages))
            if len(language_entries) != 1:
                raise ValueError("Expected one language per PE resource")
            language, leaf = language_entries[0]
            if language > 0xffff or leaf + 16 > size:
                raise ValueError("Invalid PE resource leaf")
            claim(leaf, 16)
            payload_rva, length = struct.unpack_from("<II", resource, leaf)
            if not length:
                raise ValueError("Empty PE resource")
            payload = at_rva(payload_rva, length)
            claim(payload - base, length)
            children[name] = (language, data[payload:payload + length])
    if RT_MANIFEST in found:
        if set(types[RT_MANIFEST]) != {MANIFEST_ID}:
            raise ValueError("Expected PE application manifest resource ID 1")
        check_manifest(types[RT_MANIFEST][MANIFEST_ID][1], game=game)
    if any(value for value, used in zip(resource, occupied) if not used):
        raise ValueError("Unexpected data outside the reviewed PE resources")
    return types[RT_ICON], types[RT_GROUP_ICON]


def check_application_icon(frames, groups):
    from build_icon import icon_bytes

    ico = icon_bytes()
    if set(groups) != {APPLICATION_ICON_GROUP}:
        raise ValueError("Expected the reviewed colony icon group in the game executable")
    language, group = groups[APPLICATION_ICON_GROUP]
    count, = struct.unpack_from("<H", ico, 4)
    if group[:6] != ico[:6] or len(group) != 6 + 14 * count or len(frames) != count:
        raise ValueError("Game icon group differs from the reviewed colony icon")
    seen = set()
    for index in range(count):
        entry = 6 + 16 * index
        group_entry = 6 + 14 * index
        resource_entry = group[group_entry:group_entry + 12]
        source_entry = ico[entry:entry + 12]
        # The Windows resource compiler normalizes an ICO's zero color planes to one.
        if source_entry[4:6] == b"\0\0" and resource_entry[4:6] == b"\x01\0":
            source_entry = source_entry[:4] + b"\x01\0" + source_entry[6:]
        if resource_entry != source_entry:
            raise ValueError("Game icon directory differs from the reviewed colony icon")
        frame_id, = struct.unpack_from("<H", group, group_entry + 12)
        length, offset = struct.unpack_from("<II", ico, entry + 8)
        if frame_id in seen or frames.get(frame_id) != (language, ico[offset:offset + length]):
            raise ValueError("Game icon frame differs from the reviewed colony icon")
        seen.add(frame_id)


def check_binary(path, table_pack):
    data = path.read_bytes()
    if len(data) < 64 or data[:2] != b"MZ":
        raise ValueError(f"Expected a Windows executable: {path.name}")
    pe = struct.unpack_from("<I", data, 60)[0]
    if pe + 24 > len(data) or data[pe:pe+4] != b"PE\0\0":
        raise ValueError(f"Expected a Windows executable: {path.name}")
    machine, sections = struct.unpack_from("<HH", data, pe+4)
    optional = pe+24
    optional_size, = struct.unpack_from("<H", data, pe+20)
    section_table = optional + optional_size
    if (machine != 0x8664 or optional_size < 112 + 7 * 8 or section_table + 40 * sections > len(data)
            or struct.unpack_from("<H", data, optional)[0] != 0x20b):
        raise ValueError(f"Expected a 64-bit x86 PE image: {path.name}")

    def section_at_rva(rva, size):
        for index in range(sections):
            _, start, raw_size, raw = struct.unpack_from("<IIII", data, section_table+40*index+8)
            if start <= rva < start + raw_size and rva + size <= start + raw_size:
                offset = raw + rva - start
                if offset + size <= len(data):
                        return offset, raw, raw + raw_size
        raise ValueError("Unmapped PE directory")

    def at_rva(rva, size):
        return section_at_rva(rva, size)[0]

    rva, size = struct.unpack_from("<II", data, optional+112+2*8)
    game = path.name == EXECUTABLES[0]
    branded = path.name in EXECUTABLES
    try:
        frames, groups = pe_resources(data, at_rva, rva, size, game=game, branded=branded)
        if rva and size:
            base, raw, end = section_at_rva(rva, size)
            if end > len(data) or any(data[raw:base]) or any(data[base + size:end]):
                raise ValueError("Unexpected data outside the reviewed PE resources")
        if branded:
            check_application_icon(frames, groups)
    except ValueError as error:
        raise ValueError(f"{path.name}: {error}") from error
    debug, size = struct.unpack_from("<II", data, optional+112+6*8)
    if debug:
        start = at_rva(debug, size)
        if size % 28:
            raise ValueError(f"Invalid PE debug directory in {path.name}")
        for i in range(0,size,28):
            kind,length,_,raw = struct.unpack_from("<IIII", data, start+i+12)
            if kind == 2 and data[raw:raw+4] == b"RSDS":
                pdb = data[raw+24:raw+length].split(b"\0",1)[0]
                if b"/" in pdb or b"\\" in pdb or b":" in pdb:
                    raise ValueError(f"Build directory exposed in {path.name}")
    for name, payload in table_pack:
        if payload in data:
            raise ValueError(f"Private data section {name} embedded in {path.name}")


def sections(path):
    data = path.read_bytes()
    if len(data) < 12 or data[:8] != b"SATBLPK1":
        raise ValueError("Expected a private importer's data pack")
    version,count = struct.unpack_from("<HH",data,8)
    if version != 3 or count != len(TABLE_SECTION_BYTES):
        raise ValueError("Invalid private data version")
    pos = 12
    result = []
    for _ in range(count):
        if len(data) - pos < 8:
            raise ValueError("Truncated private section header")
        tag,size = struct.unpack_from("<4sI",data,pos)
        pos += 8
        name = tag.decode("ascii")
        if TABLE_SECTION_BYTES.get(name) != size or pos+size > len(data):
            raise ValueError("Invalid private section length")
        result.append((name,data[pos:pos+size]))
        pos += size
    if pos != len(data) or {name for name, _ in result} != TABLE_SECTION_BYTES.keys():
        raise ValueError("Unexpected private data inventory")
    return result


def profile_signature(path):
    data = path.read_bytes()
    if len(data) < 12 or data[:8] != b"SAEVENTS":
        raise ValueError("Invalid private event composition header")
    version, count = struct.unpack_from("<HH", data, 8)
    if version != 1 or not 1 <= count <= 32:
        raise ValueError("Invalid private event composition version or count")
    pos = 12
    keys = set()
    for _ in range(count):
        if len(data) - pos < 6:
            raise ValueError("Truncated private event composition record")
        key, playback, reserved, frames = struct.unpack_from("<HBBH", data, pos)
        pos += 6
        if (not key or key in keys or playback > 2 or reserved or
                not 1 <= frames <= 256 or len(data) - pos < 8 * frames):
            raise ValueError("Invalid private event composition record")
        keys.add(key)
        for _ in range(frames):
            duration, overlay, x, y = struct.unpack_from("<HHhh", data, pos)
            pos += 8
            if (not duration or (overlay != 0xffff and overlay > 0x7fff) or
                    (overlay == 0xffff and (x or y))):
                raise ValueError("Invalid private event composition frame")
    chunk_sizes = {b"YARD": 38, b"SCOR": 42, b"ACTR": 148, b"RSTR": 24}
    chunks = set()
    while pos != len(data):
        if len(data) - pos < 6:
            raise ValueError("Truncated private presentation data")
        tag, size = struct.unpack_from("<4sH", data, pos)
        pos += 6
        if tag in chunks or chunk_sizes.get(tag) != size or len(data) - pos < size:
            raise ValueError("Unexpected private event composition data")
        chunks.add(tag)
        pos += size
    return "private edition profile", data


def prepared_signatures(prepared):
    signatures = sections(prepared / "NATIVE-TABLES.BIN")
    scenes = (prepared / "NATIVE-ROOMS.BIN").read_bytes()
    if scenes[:10] != b"SAROOM01\x26\x00":
        raise ValueError("Invalid private house scene header")
    pos = 10
    for _ in range(38):
        if len(scenes) - pos < 2 or scenes[pos] > 3 or not scenes[pos + 1]:
            raise ValueError("Invalid private house scene record")
        pos += 2 + 6 * scenes[pos + 1]
    if pos != len(scenes):
        raise ValueError("Invalid private house scene size")
    signatures.append(("private house scenes", scenes))
    profile = prepared / "NATIVE-PROFILE.BIN"
    if profile.exists():
        signatures.append(profile_signature(profile))
    return signatures


def package(binaries, output, prepared):
    version = (ROOT / "VERSION").read_text().strip()
    output.mkdir(parents=True, exist_ok=True)
    archive = output / f"{PRODUCT_NAME.lower()}-{version}-windows-x64-playtest.zip"
    with packaging_directory(output) as private:
        stage = private / "payload"
        stage.mkdir()
        table_pack = prepared_signatures(prepared)
        for name in PAYLOAD:
            path = (binaries if name in EXECUTABLES else ROOT / "packaging/windows") / name
            if not path.is_file():
                raise ValueError(f"Missing release input: {path}")
            if name in EXECUTABLES:
                check_binary(path, table_pack)
            if name == "NOTICES.txt":
                license_text = (ROOT / "LICENSE").read_bytes()
                (stage / name).write_bytes(path.read_bytes().rstrip() + b"\n\n" + license_text)
            else:
                shutil.copyfile(path, stage / name)
        zip_path = private / archive.name
        with zipfile.ZipFile(zip_path, "w") as z:
            for name in PAYLOAD:
                entry = zipfile.ZipInfo(name, date_time=(2000, 1, 1, 0, 0, 0))
                entry.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(entry, (stage / name).read_bytes())
        with zipfile.ZipFile(zip_path) as z:
            if z.namelist() != list(PAYLOAD) or z.testzip() is not None:
                raise ValueError("Portable package inventory or CRC mismatch")
            for name in PAYLOAD:
                if z.read(name) != (stage / name).read_bytes():
                    raise ValueError(f"Packaged bytes differ: {name}")
        # The MSI builder consumes this same allowlisted inventory.
        published_stage = output / "payload"
        published_stage.mkdir(exist_ok=True)
        extras = {p.name for p in published_stage.iterdir()} - set(PAYLOAD)
        if extras:
            raise ValueError(f"Unexpected files in MSI staging directory: {sorted(extras)}")
        for name in PAYLOAD:
            (stage / name).replace(published_stage / name)
        zip_path.replace(archive)
        receipt = {"product": PRODUCT_NAME, "version": version, "scope": "Windows x64 playtest",
                   "files": {n: sha256(published_stage/n) for n in PAYLOAD}, "zip_sha256": sha256(archive)}
        manifest = private / "windows-receipt.json"
        manifest.write_text(json.dumps(receipt, indent=2)+"\n", encoding="utf-8")
        manifest.replace(output / manifest.name)
    print(f"{archive.name} {sha256(archive)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binaries", type=Path, default=ROOT / "build/x64/Release")
    parser.add_argument("--output", type=Path, default=ROOT / "build/packages")
    parser.add_argument("--prepared-data", type=Path, required=True, help="private input for binary exclusion checks only")
    args = parser.parse_args()
    package(args.binaries.resolve(), args.output.resolve(), args.prepared_data.resolve())
