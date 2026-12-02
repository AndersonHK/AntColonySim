"""Qualify the portable binary package using the owner's compatible DOS copy."""

import argparse
from hashlib import sha256
import os
from pathlib import Path
import shutil
import subprocess
import sys
import uuid
import zipfile

from package_windows import EXECUTABLES, PAYLOAD, check_binary, prepared_signatures


def hashes(directory):
    return {p.name: sha256(p.read_bytes()).hexdigest() for p in directory.iterdir() if p.is_file()}


def verify_importer_window(importer):
    from smoke_window import WM_CLOSE, WindowApi, wait_for

    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    process = subprocess.Popen([str(importer)], startupinfo=startup)
    try:
        api = WindowApi()
        window = wait_for(process, 8, "importer window", lambda: next(
            (h for h, kind, title in api.windows(process)
             if kind == "AntColonySim.Native.Importer" and title == "AntColonySim Importer"), None))
        if api.window_visible(window) or not api.post_message(window, WM_CLOSE, 0, 0):
            raise ValueError("Importer did not respect the hidden verification session")
        if process.wait(timeout=8):
            raise ValueError("Cancelling the importer window failed")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


def verify(archive, original, working, smoke):
    working.mkdir(parents=True, exist_ok=True)
    run = working / ("test install " + uuid.uuid4().hex)
    run.mkdir()
    try:
        with zipfile.ZipFile(archive) as z:
            if sorted(z.namelist()) != sorted(PAYLOAD) or z.testzip() is not None:
                raise ValueError("Unexpected portable package contents")
            for name in PAYLOAD:
                (run / name).write_bytes(z.read(name))
        initial = hashes(original)
        importer = run / EXECUTABLES[1]
        verify_importer_window(importer)
        usage = subprocess.run([str(importer), "--usage-check"], capture_output=True)
        if usage.returncode != 2 or b"Usage: antcolonysim-import" not in usage.stderr:
            raise ValueError("The importer did not report command-line usage")
        data = run / "data"
        command = [str(importer),str(original),str(data)]
        imported = subprocess.run(command, check=True, capture_output=True)
        if b"Private game data verified" not in imported.stdout:
            raise ValueError("The importer did not report command-line success")
        first = hashes(data)
        profile_name = "NATIVE-PROFILE.BIN"
        if profile_name not in first:
            raise ValueError("Fresh import is missing the private edition profile")
        subprocess.run(command,check=True)
        if first != hashes(data) or initial != hashes(original):
            raise ValueError("Second import changed the original or prepared resources")
        legacy = run / "legacy data"
        legacy.mkdir()
        for name in first.keys() - {profile_name}:
            shutil.copy2(data / name, legacy / name)
        (legacy / "Personal.ant").write_bytes(b"synthetic saved file")
        before_upgrade = hashes(legacy)
        upgrade = [str(importer), str(original), str(legacy)]
        prior_file = legacy / "FONT4"
        prior_file.write_bytes(prior_file.read_bytes() + b"\0")
        incompatible = hashes(legacy)
        refused = subprocess.run(upgrade, capture_output=True)
        if refused.returncode == 0 or hashes(legacy) != incompatible:
            raise ValueError("Incompatible prior data was changed by additive import")
        shutil.copy2(data / prior_file.name, prior_file)
        subprocess.run(upgrade, check=True)
        if hashes(legacy) != {**before_upgrade, profile_name: first[profile_name]}:
            raise ValueError("Additive import altered a previous prepared file")
        invalid = run / "Wrong edition"
        invalid.mkdir()
        (invalid / "SIMANT.EXE").write_bytes(b"unsupported edition")
        fail = subprocess.run([str(importer),str(invalid),str(data)],capture_output=True)
        if fail.returncode != 1 or b"Unsupported SIMANT.EXE" not in fail.stderr or first != hashes(data):
            raise ValueError("Invalid original installation changed prepared data")
        pack = prepared_signatures(data)
        for name in EXECUTABLES:
            check_binary(run / name,pack)
        env=os.environ.copy()
        env.pop("ANTCOLONYSIM_DATA",None)
        env.pop("SIMANT_DATA",None)  # Ignore the inherited compatibility setting as well.
        # Deliberately omit --data and run from a different directory. This exercises
        # discovery beside the executable and uses the smoke tool's isolated settings.
        subprocess.run([sys.executable, "-B",str(smoke),str(run / EXECUTABLES[0]),
                        "--require-audio","--require-vulkan","--require-depth",
                        "--scratch-dir",str(working)], cwd=working,env=env,check=True)
        if hashes(original)!=initial:
            raise ValueError("Playtest modified the original installation")
        print("Portable GUI and command-line import, external data hashes, both public icons and hidden gameplay passed.")
    finally:
        shutil.rmtree(run)


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive",type=Path)
    parser.add_argument("original",type=Path)
    parser.add_argument("--work",type=Path,required=True)
    args=parser.parse_args()
    verify(args.archive.resolve(strict=True),args.original.resolve(strict=True),args.work.resolve(),
           Path(__file__).resolve().with_name("smoke_window.py"))
