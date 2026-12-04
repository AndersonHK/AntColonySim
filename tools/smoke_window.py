"""Exercise the hidden Windows host, with an optional real-time autosave restore."""

import argparse
from contextlib import contextmanager
import hashlib
import ctypes
from ctypes import wintypes
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import uuid


GAME_WINDOW_CLASS = "AntColonySim.Native.GameWindow"
GAME_WINDOW_TITLE = "AntColonySim"
SNAPSHOT_MESSAGE = 0x8003
CANVAS_WIDTH, CANVAS_HEIGHT = 640, 480
QUICK_POINT = (370, 165)
WM_CLOSE = 0x0010
WM_ENTERSIZEMOVE, WM_EXITSIZEMOVE = 0x0231, 0x0232
WM_KEYDOWN, WM_KEYUP = 0x0100, 0x0101
WM_LBUTTONDOWN, WM_LBUTTONUP = 0x0201, 0x0202
VK_RETURN, VK_ESCAPE = 0x0D, 0x1B
MK_LBUTTON = 0x0001
AUTOSAVE_SECONDS = 120
FIXED_SEED = 0x3751


class MonitorInfo(ctypes.Structure):
    _fields_ = [("size", wintypes.DWORD), ("monitor", wintypes.RECT), ("work", wintypes.RECT),
                ("flags", wintypes.DWORD), ("device", wintypes.WCHAR * 32)]


class DeviceMode(ctypes.Structure):
    # Use the screen member of DEVMODEW's printer/display union.
    _fields_ = [("device", wintypes.WCHAR * 32), ("spec_version", wintypes.WORD),
                ("driver_version", wintypes.WORD), ("size", wintypes.WORD),
                ("driver_extra", wintypes.WORD), ("fields", wintypes.DWORD),
                ("position", wintypes.POINT), ("orientation", wintypes.DWORD),
                ("fixed_output", wintypes.DWORD), ("printer_fields", wintypes.SHORT * 5),
                ("form_name", wintypes.WCHAR * 32), ("log_pixels", wintypes.WORD),
                ("bits_per_pixel", wintypes.DWORD), ("width", wintypes.DWORD),
                ("height", wintypes.DWORD), ("display_flags", wintypes.DWORD),
                ("refresh_rate", wintypes.DWORD), ("extra_fields", wintypes.DWORD * 8)]


class WindowApi:
    def __init__(self):
        dll = ctypes.WinDLL("user32", use_last_error=True)

        def bind(name, result, *args):
            target = getattr(dll, name)
            target.restype = result
            target.argtypes = args
            return target

        hwnd = wintypes.HWND
        self.enum_callback = ctypes.WINFUNCTYPE(wintypes.BOOL, hwnd, wintypes.LPARAM)
        self.enum_windows = bind("EnumWindows", wintypes.BOOL, self.enum_callback, wintypes.LPARAM)
        self.window_process = bind("GetWindowThreadProcessId", wintypes.DWORD, hwnd,
                                   ctypes.POINTER(wintypes.DWORD))
        self.text = bind("GetWindowTextW", ctypes.c_int, hwnd, wintypes.LPWSTR, ctypes.c_int)
        self.class_name = bind("GetClassNameW", ctypes.c_int, hwnd, wintypes.LPWSTR, ctypes.c_int)
        self.client_rect = bind("GetClientRect", wintypes.BOOL, hwnd, ctypes.POINTER(wintypes.RECT))
        self.window_rect = bind("GetWindowRect", wintypes.BOOL, hwnd, ctypes.POINTER(wintypes.RECT))
        self.window_style = bind("GetWindowLongW", wintypes.LONG, hwnd, ctypes.c_int)
        self.set_window_pos = bind("SetWindowPos", wintypes.BOOL, hwnd, hwnd, ctypes.c_int,
                                   ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.UINT)
        self.monitor_from_window = bind("MonitorFromWindow", wintypes.HANDLE, hwnd, wintypes.DWORD)
        self.monitor_info = bind("GetMonitorInfoW", wintypes.BOOL, wintypes.HANDLE, ctypes.POINTER(MonitorInfo))
        self.monitor_callback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HANDLE, wintypes.HDC,
                                                   ctypes.POINTER(wintypes.RECT), wintypes.LPARAM)
        self.enum_monitors = bind("EnumDisplayMonitors", wintypes.BOOL, wintypes.HDC,
                                  ctypes.POINTER(wintypes.RECT), self.monitor_callback, wintypes.LPARAM)
        self.display_settings = bind("EnumDisplaySettingsExW", wintypes.BOOL, wintypes.LPCWSTR,
                                     wintypes.DWORD, ctypes.POINTER(DeviceMode), wintypes.DWORD)
        self.foreground_window = bind("GetForegroundWindow", hwnd)
        self.window_visible = bind("IsWindowVisible", wintypes.BOOL, hwnd)
        self.window_dpi = bind("GetDpiForWindow", wintypes.UINT, hwnd)
        self.post_message = bind("PostMessageW", wintypes.BOOL, hwnd, wintypes.UINT,
                                 wintypes.WPARAM, wintypes.LPARAM)
        self.send_timeout = bind("SendMessageTimeoutW", wintypes.LPARAM, hwnd, wintypes.UINT,
                                 wintypes.WPARAM, wintypes.LPARAM, wintypes.UINT, wintypes.UINT,
                                 ctypes.POINTER(ctypes.c_size_t))
        self.virtual_key_scan = bind("MapVirtualKeyW", wintypes.UINT, wintypes.UINT, wintypes.UINT)
        set_dpi_context = bind("SetThreadDpiAwarenessContext", ctypes.c_void_p, ctypes.c_void_p)
        if not set_dpi_context(ctypes.c_void_p(-4)):  # DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
            raise ctypes.WinError(ctypes.get_last_error())

    def owned(self, process, window):
        pid = wintypes.DWORD()
        return bool(self.window_process(window, ctypes.byref(pid))) and pid.value == process.pid

    def title(self, window):
        buffer = ctypes.create_unicode_buffer(512)
        self.text(window, buffer, len(buffer))
        return buffer.value

    def windows(self, process):
        found = []
        name = ctypes.create_unicode_buffer(256)

        @self.enum_callback
        def collect(window, _):
            if self.owned(process, window):
                self.class_name(window, name, len(name))
                found.append((window, name.value, self.title(window)))
            return True

        ctypes.set_last_error(0)
        if not self.enum_windows(collect, 0):
            error = ctypes.get_last_error()
            if error:
                raise ctypes.WinError(error)
        return found

    def post(self, process, window, message, wparam=0, lparam=0):
        if process.poll() is not None or not self.owned(process, window):
            raise RuntimeError("candidate no longer owns its window")
        if not self.post_message(window, message, wparam, lparam):
            raise ctypes.WinError(ctypes.get_last_error())

    def key(self, process, window, key):
        key_data = (self.virtual_key_scan(key, 0) << 16) | 1
        self.post(process, window, WM_KEYDOWN, key, key_data)
        self.post(process, window, WM_KEYUP, key, key_data | (3 << 30))

    def bounds(self, window):
        rect = wintypes.RECT()
        if not self.window_rect(window, ctypes.byref(rect)):
            raise ctypes.WinError(ctypes.get_last_error())
        return rect.left, rect.top, rect.right, rect.bottom

    def toggle_fullscreen(self, process, window):
        self.post(process, window, 0x0104, VK_RETURN, (1 << 29) | 1)  # WM_SYSKEYDOWN
        self.post(process, window, 0x0105, VK_RETURN, (7 << 29) | 1)  # WM_SYSKEYUP

    def monitor_bounds(self, window):
        info = self.monitor_details(self.monitor_from_window(window, 2))
        return info.monitor.left, info.monitor.top, info.monitor.right, info.monitor.bottom

    def monitor_details(self, monitor):
        info = MonitorInfo()
        info.size = ctypes.sizeof(info)
        if not self.monitor_info(monitor, ctypes.byref(info)):
            raise ctypes.WinError(ctypes.get_last_error())
        return info

    def display_configuration(self):
        monitors = []

        @self.monitor_callback
        def collect(monitor, _dc, _rect, _context):
            monitors.append(monitor)
            return True

        if not self.enum_monitors(None, None, collect, 0) or not monitors:
            raise RuntimeError("Could not enumerate the active displays")
        configuration = []
        for monitor in monitors:
            info = self.monitor_details(monitor)
            mode = DeviceMode()
            mode.size = ctypes.sizeof(mode)
            if not self.display_settings(info.device, 0xFFFFFFFF, ctypes.byref(mode), 0):
                raise RuntimeError(f"Could not read current settings for {info.device}")
            configuration.append((info.device, mode.position.x, mode.position.y, mode.width,
                                  mode.height, mode.refresh_rate, mode.orientation, mode.bits_per_pixel,
                                  info.monitor.left, info.monitor.top, info.monitor.right, info.monitor.bottom,
                                  info.work.left, info.work.top, info.work.right, info.work.bottom))
        return sorted(configuration)

    def client_size(self, window):
        rect = wintypes.RECT()
        if not self.client_rect(window, ctypes.byref(rect)):
            raise RuntimeError("Could not read candidate client size")
        return rect.right - rect.left, rect.bottom - rect.top

    def resize_client(self, process, window, width, height):
        if not self.owned(process, window):
            raise RuntimeError("Refusing to resize a window outside the candidate")
        left, top, right, bottom = self.bounds(window)
        client_width, client_height = self.client_size(window)
        # SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE preserves focus and placement.
        if not self.set_window_pos(window, None, 0, 0, width + right - left - client_width,
                                   height + bottom - top - client_height, 0x0016):
            raise RuntimeError("Could not resize the candidate client")

    def click(self, process, window, point, double=False, frame=None):
        rect = wintypes.RECT()
        dpi = self.window_dpi(window)
        if not self.client_rect(window, ctypes.byref(rect)) or dpi == 0:
            raise RuntimeError("could not read candidate client size and DPI")
        width, height = rect.right - rect.left, rect.bottom - rect.top
        x, y = point
        if frame and "frame_width" in frame:
            x = int(frame["frame_left"]) + (2 * x + 1) * int(frame["frame_pixel_width"]) // (2 * int(frame["frame_width"]))
            y = int(frame["frame_top"]) + (2 * y + 1) * int(frame["frame_pixel_height"]) // (2 * int(frame["frame_height"]))
        else:
            scale = max(1, min(width // CANVAS_WIDTH, height // CANVAS_HEIGHT))
            x = (width - CANVAS_WIDTH * scale) // 2 + x * scale + scale // 2
            y = (height - CANVAS_HEIGHT * scale) // 2 + y * scale + scale // 2
        if not (0 <= x < min(width, 32768) and 0 <= y < min(height, 32768)):
            raise RuntimeError(f"Test click falls outside {width}x{height} client at {dpi} DPI")

        position = x | (y << 16)
        self.post(process, window, WM_LBUTTONDOWN, MK_LBUTTON, position)
        self.post(process, window, WM_LBUTTONUP, 0, position)
        if double:
            self.post(process, window, 0x0203, MK_LBUTTON, position)
            self.post(process, window, WM_LBUTTONUP, 0, position)
        return x, y


def wait_for(process, seconds, description, query, poll_interval=0.05):
    deadline = time.monotonic() + seconds
    while True:
        status = process.poll()
        if status is not None:
            raise RuntimeError(f"candidate exited with code {status} while waiting for {description}")
        value = query()
        if value:
            return value
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise RuntimeError(f"timed out waiting for {description}")
        time.sleep(min(poll_interval, remaining))


def hold(process, seconds):
    try:
        status = process.wait(timeout=seconds)
    except subprocess.TimeoutExpired:
        return
    raise RuntimeError(f"candidate exited with code {status} before input")


def describe_windows(api, process):
    if process.poll() is not None:
        return f"process exit {process.returncode}"
    windows = api.windows(process)
    return ", ".join(f"{kind} {title!r}" for _, kind, title in windows[:3]) or "no owned windows"


def restore_autosave(verifier, snapshot, data):
    with snapshot.open("rb") as checkpoint:
        if checkpoint.read(8) != b"ACSNAP\r\n":
            raise RuntimeError("The current autosave lacks its native snapshot header")
    command = [str(verifier), "--verify-session", str(snapshot)]
    if data is not None:
        command.append(str(data))
    result = subprocess.run(command, cwd=verifier.parent, creationflags=subprocess.CREATE_NO_WINDOW,
                            capture_output=True, encoding="utf-8", errors="replace", timeout=45)
    if result.returncode != 0:
        raise RuntimeError(f"The published native autosave could not restore: {result.stderr.strip()}")
    return result.stdout.strip()


@contextmanager
def isolated_directory(parent):
    if parent is None:
        with tempfile.TemporaryDirectory() as directory:
            yield Path(directory)
        return
    parent = parent.resolve(strict=True)
    if not parent.is_dir():
        raise ValueError("--scratch-dir must point to an existing directory")
    directory = parent / f"antcolonysim-smoke-{uuid.uuid4().hex}"
    directory.mkdir()
    try:
        yield directory
    finally:
        target = directory.resolve(strict=True)
        if target.parent != parent or target != directory:
            raise RuntimeError("The isolated smoke directory moved outside its designated parent")
        shutil.rmtree(target)


def smoke(candidate, data, report, require_audio, forage, verifier=None,
          require_depth=False, responsive=False):
    api = WindowApi()
    display_before = api.display_configuration() if verifier else None
    foreground_before = api.foreground_window() if verifier else None
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    settings = report.parent / "settings"
    if responsive:
        settings.mkdir()
        (settings / "display-scale.txt").write_text("125\n", encoding="ascii")
    command = [str(candidate), "--silent", "--settings-dir", str(settings), "--seed", str(FIXED_SEED), "--runtime-report", str(report)]
    if data is not None:
        command.extend(["--data", str(data)])
    process = subprocess.Popen(command, cwd=candidate.parent, startupinfo=startup)
    window = None

    def state():
        result = ctypes.c_size_t()
        if not api.send_timeout(window, SNAPSHOT_MESSAGE, 0, 0, 2, 2000, ctypes.byref(result)):
            raise RuntimeError("Game did not answer runtime snapshot")
        if api.title(window) != GAME_WINDOW_TITLE:
            raise RuntimeError("Window title changed")
        return dict(line.split("=", 1) for line in report.read_text(encoding="utf-8").splitlines())

    def until(description, predicate, seconds=6):
        return wait_for(process, seconds, description, lambda: predicate(state()))

    def click(x, y, double=False):
        return api.click(process, window, (x,y), double, state())

    def require_expanded_edit(snap):
        right_gutter = int(snap["frame_width"]) - int(snap["view_x"]) - int(snap["view_width"])
        bottom_gutter = int(snap["frame_height"]) - int(snap["view_y"]) - int(snap["view_height"])
        if not (2 <= right_gutter < 18 and 17 <= bottom_gutter < 33):
            raise RuntimeError("Edit did not fill the game desktop with whole map tiles")

    def resize(width, height):
        result = ctypes.c_size_t()

        def sizing(message):
            if not api.owned(process, window) or not api.send_timeout(
                    window, message, 0, 0, 2, 2000, ctypes.byref(result)):
                raise RuntimeError("The game did not answer the resize message")

        def ready(snap):
            if api.client_size(window) != (width, height) or int(snap["indexed_shader"]) < previous + 2:
                return False
            shown_width, shown_height = int(snap["frame_pixel_width"]), int(snap["frame_pixel_height"])
            source_width, source_height = int(snap["frame_width"]), int(snap["frame_height"])
            if not (0 <= width - shown_width <= 4 and 0 <= height - shown_height <= 4):
                return False
            if abs(shown_width * source_height - shown_height * source_width) > max(source_width, source_height):
                raise RuntimeError("The resized image stretched one axis")
            return True
        sizing(WM_ENTERSIZEMOVE)
        try:
            previous = int(state()["indexed_shader"])
            api.resize_client(process, window, width, height)
            until(f"Vulkan presentation during {width}x{height} resize", ready)
        finally:
            if process.poll() is None:
                sizing(WM_EXITSIZEMOVE)
        snap = state()
        require_expanded_edit(snap)
        print(f"Rendered {width}x{height} with logical frame {snap['frame_width']}x{snap['frame_height']} "
              f"and local viewport {snap['view_width']}x{snap['view_height']} ({snap['renderer']}).")

    def world(x, y, double=False):
        def projected_tile():
            snap = state()
            dx = (x - int(snap["left"])) * 16 + 8
            dy = (y - int(snap["top"])) * 16 + 8
            if 0 <= dx < int(snap["view_width"]) and 0 <= dy < int(snap["view_height"]):
                return ((int(snap["view_x"]) + dx, int(snap["view_y"]) + dy), snap)
            return None

        target = projected_tile()
        if target is None:
            api.key(process, window, 0x08)  # Backspace centers on the ant after a resize.
            target = wait_for(process, 6, f"visible world tile ({x}, {y})", projected_tile)
        point, snap = target
        return api.click(process, window, point, double, snap)

    try:
        window = wait_for(process, 8, f"{GAME_WINDOW_TITLE} window",
            lambda: next((h for h,k,t in api.windows(process)
                          if k == GAME_WINDOW_CLASS and t == GAME_WINDOW_TITLE),None))
        bounds=api.monitor_bounds(window)
        until("title screen", lambda s:s["opening_scene"]=="1" and s["volume_percent"]=="30",8)
        api.key(process,window,VK_RETURN)
        until("title goes straight to scenario chooser",lambda s:s["opening_scene"]=="2" and s["in_game"]=="0")
        chooser_size = api.client_size(window)
        click(370,165)
        until("Quick Game", lambda s:s["sessions"]=="1")
        initial = state()
        require_expanded_edit(initial)
        normal_size = api.client_size(window)
        if normal_size != chooser_size or initial["windowed_maximized"] != "0" or initial["fullscreen"] != "0":
            raise RuntimeError("Starting with Edit expanded changed the host window placement")
        if responsive and normal_size != (800, 600):
            raise RuntimeError(f"125% startup scale produced {normal_size} instead of 800x600")
        session_started = time.monotonic()
        snapshot = settings / "Saves" / "Autosave.antx"
        if verifier:
            if "autosaves_written" not in initial:
                raise RuntimeError("The runtime report lacks the autosave counter")
            if initial["autosaves_written"] != "0" or snapshot.exists():
                raise RuntimeError("A fresh session did not start with an empty autosave counter and directory")
        if responsive:
            resize(1440, 810)
        entrance_x, entrance_y = (int(initial[key]) for key in ("black_entrance_x", "black_entrance_y"))
        entrance_column = int(initial["black_entrance_column"])
        world(entrance_column, 0)
        until("nest exit", lambda s: s["under"] == "0" and
              abs(int(s["ant_x"]) - entrance_x) <= 1 and abs(int(s["ant_y"]) - entrance_y) <= 1)
        if responsive:
            resize(480, 720)
        world(entrance_x, entrance_y)
        until("return down the hole", lambda s: s["under"] == "1" and
              int(s["ant_x"]) == entrance_column and int(s["ant_y"]) == 1)
        if responsive:
            resize(*normal_size)
        world(entrance_column + 5, 3, True)
        until("excavation",lambda s:int(s["dig_events"])>0)
        # Both diagram modes used to terminate the shipping executable on first paint.
        for row, mode in [(2, "2"), (3, "3")]:
            old_frames=int(state()["presented"])
            click(112,8)
            click(112,25+15*row)
            until("rendered yard mode " + mode, lambda s: s["yard_mode"] == mode and
                  int(s["presented"]) > old_frames)
        click(65,8)
        click(65,25)
        until("back to local view",lambda s:s["yard_mode"]=="-1")
        # Set master volume through the real Options menu. The test directory is isolated.
        click(150,8); click(185,130)
        click(369,237)
        until("70 percent master volume",lambda s:s["volume_percent"]=="70")
        api.key(process,window,VK_ESCAPE)
        # Ultra on the Speed menu. No further world clicks while workers forage.
        click(215,8);click(220,100)
        until("Ultra speed",lambda s:s["speed"]=="12")
        if forage:
            until("both colonies forage, consume food and hatch adults without orders",
                lambda s: all(int(s[key])>0 for key in ("black_delivered","red_delivered","black_eaten",
                              "red_eaten","black_hatched","red_hatched")),120)
        if verifier:
            def autosave():
                snap = state()
                if api.window_visible(window) or api.foreground_window() == window:
                    raise RuntimeError("The hidden autosave test made the candidate visible or foreground")
                if int(snap["audio_device_opens"]) != 0:
                    raise RuntimeError("The hidden autosave test opened an audio device")
                if int(snap["autosaves_written"]) == 0:
                    return None
                elapsed = time.monotonic() - session_started
                if elapsed < AUTOSAVE_SECONDS - 1:
                    raise RuntimeError(f"Autosave appeared early at {elapsed:.3f} real seconds")
                if int(snap["autosaves_written"]) != 1 or not snapshot.is_file():
                    raise RuntimeError("The first reported autosave did not produce exactly one current snapshot")
                return snap, elapsed

            timeout = AUTOSAVE_SECONDS + 30 - (time.monotonic() - session_started)
            saved_report, elapsed = wait_for(process, max(0, timeout), "real-time autosave",
                                             autosave, poll_interval=0.25)
            if any(path != snapshot for path in snapshot.parent.glob("*.antx")):
                raise RuntimeError("A first autosave unexpectedly published an older generation")
            if int(saved_report["turn"]) <= 0:
                raise RuntimeError("The autosave test never advanced the live game")
            restored = restore_autosave(verifier, snapshot, data)
            if api.display_configuration() != display_before or api.foreground_window() != foreground_before:
                raise RuntimeError("Desktop display settings or foreground focus changed during the autosave test")
            print(f"Native autosave written after {elapsed:.2f} real seconds and restored directly. {restored}")
        if require_audio:
            # Weather and wildlife submit ambient cues as the simulation advances.
            channels = ("music_clips", "ambient_clips", "effects_clips", "dig_voices_started")
            until("offline music, ambient and excavation effects",
                  lambda snap: all(int(snap[key]) > 0 for key in channels), 45)
        final=state()
        expected_hash=hashlib.sha256(candidate.read_bytes()).hexdigest()
        if final["build_sha256"]!=expected_hash:
            raise RuntimeError("Running executable identity differs from candidate on disk")
        if final["renderer"] != "Vulkan" or int(final["presented"]) < 2 or int(final["indexed_shader"]) < 1:
            raise RuntimeError(f"Hardware Vulkan presentation and indexed composition are required: {final}")
        if require_depth and int(final.get("depth_readback", "0")) < 10:
            raise RuntimeError(f"Vulkan depth and cutout readback failed: {final}")
        if int(final["audio_device_opens"]) != 0:
            raise RuntimeError("A headless game attempted to open the system audio endpoint")
        if api.monitor_bounds(window)!=bounds:
            raise RuntimeError("The desktop mode changed")
        api.post(process,window,WM_CLOSE)
        if process.wait(timeout=3)!=0: raise RuntimeError("Game did not close cleanly")
        if verifier and (api.display_configuration() != display_before or
                         api.foreground_window() != foreground_before):
            raise RuntimeError("Closing the hidden host changed the desktop or foreground focus")
        print(f"Title to chooser, game desktop, exit and return, excavation, volume and speed passed. {final}")
    except (OSError, RuntimeError, subprocess.TimeoutExpired) as exc:
        try:
            details = describe_windows(api, process)
        except OSError:
            details = "could not enumerate candidate windows"
        raise RuntimeError(f"{exc} ({details})") from None
    finally:
        if process.poll() is None and window is not None:
            try:
                api.post(process, window, WM_CLOSE)
                process.wait(timeout=1)
            except (OSError, RuntimeError, subprocess.TimeoutExpired):
                pass
        if process.poll() is None:
            process.kill()
            process.wait(timeout=2)


def smoke_scale_transition(candidate, data, directory):
    api = WindowApi()
    settings = directory / "settings"
    settings.mkdir()
    preference = settings / "display-scale.txt"
    preference.write_text("200\n", encoding="ascii")
    report = directory / "runtime.txt"
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    command = [str(candidate), "--silent", "--settings-dir", str(settings),
               "--runtime-report", str(report), "--seed", str(FIXED_SEED)]
    if data is not None:
        command += ["--data", str(data)]

    def launch():
        process = subprocess.Popen(command, cwd=candidate.parent, startupinfo=startup)
        try:
            window = wait_for(process, 8, "hidden scale-transition window", lambda: next(
                (h for h, k, t in api.windows(process) if k == GAME_WINDOW_CLASS and t == GAME_WINDOW_TITLE), None))
            return process, window
        except (OSError, RuntimeError):
            if process.poll() is None:
                process.kill()
                process.wait()
            raise

    def state(window):
        result = ctypes.c_size_t()
        if not api.send_timeout(window, SNAPSHOT_MESSAGE, 0, 0, 2, 2000, ctypes.byref(result)):
            raise RuntimeError("The window did not answer the scale-transition probe")
        if api.window_visible(window):
            raise RuntimeError("A scale transition exposed the hidden window")
        return dict(line.split("=", 1) for line in report.read_text(encoding="utf-8").splitlines())

    def until(process, window, description, predicate):
        return wait_for(process, 6, description, lambda: predicate(state(window)))

    def change_scale(process, window, percent):
        api.post(process, window, 0x0106, ord('o'), 1 << 29)  # WM_SYSCHAR, Alt+O
        for key in (38, VK_RETURN):
            api.key(process, window, key)
        if percent == 400:
            api.key(process, window, 35)  # End
        else:
            api.key(process, window, 36)  # Home
            for _ in range(6):
                api.key(process, window, 39)
        api.key(process, window, VK_RETURN)
        until(process, window, f"{percent}% selected", lambda _: preference.read_text().strip() == str(percent))

    def wait_size(process, window, width, height):
        return until(process, window, f"client {width}x{height}", lambda snap:
                     snap["fullscreen"] == "0" and api.client_size(window) == (width, height))

    def fitted_size(window, width, height):
        work = api.monitor_details(api.monitor_from_window(window, 2)).work
        left, top, right, bottom = api.bounds(window)
        client_width, client_height = api.client_size(window)
        available_width = work.right - work.left - (right - left - client_width)
        available_height = work.bottom - work.top - (bottom - top - client_height)
        if width <= available_width and height <= available_height:
            return width, height
        if width * available_height > height * available_width:
            return available_width, height * available_width // width
        return width * available_height // height, available_height

    process, window = launch()
    try:
        until(process, window, "title", lambda s: s["opening_scene"] == "1")
        api.key(process, window, VK_RETURN)
        until(process, window, "chooser", lambda s: s["opening_scene"] == "2")
        api.click(process, window, QUICK_POINT, False, state(window))
        until(process, window, "Quick Game", lambda s: s["in_game"] == "1")
        fresh = fitted_size(window, 1280, 960)
        fresh_larger = fitted_size(window, 2560, 1920)
        wait_size(process, window, *fresh)
        api.toggle_fullscreen(process, window)
        until(process, window, "fullscreen from the fresh window", lambda s: s["fullscreen"] == "1")
        change_scale(process, window, 400)
        api.toggle_fullscreen(process, window)
        wait_size(process, window, *fresh_larger)
        change_scale(process, window, 200)
        wait_size(process, window, *fresh)
        print(f"Fresh hidden client grew from {fresh[0]}x{fresh[1]} to {fresh_larger[0]}x{fresh_larger[1]}.")
        api.resize_client(process, window, 643, 483)
        wait_size(process, window, 643, 483)
        larger = fitted_size(window, 1286, 966)
        work = api.monitor_details(api.monitor_from_window(window, 2)).work
        left, top, right, bottom = api.bounds(window)
        if not api.owned(process, window) or not api.set_window_pos(
                window, None, work.right - (right - left), work.bottom - (bottom - top), 0, 0, 0x0015):
            raise RuntimeError("Could not move the custom test window to the work-area edge")
        api.toggle_fullscreen(process, window)
        until(process, window, "fullscreen at 200%", lambda s: s["fullscreen"] == "1")
        change_scale(process, window, 400)
        api.toggle_fullscreen(process, window)
        wait_size(process, window, *larger)
        left, top, right, bottom = api.bounds(window)
        if left < work.left or top < work.top or right > work.right or bottom > work.bottom:
            raise RuntimeError("The grown window escaped the work area")
        change_scale(process, window, 200)
        wait_size(process, window, 643, 483)
        api.toggle_fullscreen(process, window)
        until(process, window, "fullscreen again", lambda s: s["fullscreen"] == "1")
        change_scale(process, window, 400)
        api.post(process, window, WM_CLOSE)
        if process.wait(timeout=4):
            raise RuntimeError("The fullscreen scale test did not close cleanly")
        process, window = launch()
        until(process, window, "fullscreen after restart", lambda s: s["fullscreen"] == "1")
        api.toggle_fullscreen(process, window)
        wait_size(process, window, *larger)
        print(f"Hidden fullscreen 200% to 400% restored 643x483 as {larger[0]}x{larger[1]}, including after restart.")
        api.post(process, window, WM_CLOSE)
        if process.wait(timeout=4):
            raise RuntimeError("The restored scale test did not close cleanly")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", type=Path, help="native Windows candidate EXE")
    parser.add_argument("--data", type=Path, help="external game directory passed to the candidate")
    parser.add_argument("--require-depth", action="store_true", help="check ordered and reversed Vulkan depth readback")
    parser.add_argument("--require-audio", action="store_true", help="require silent PCM submissions on all three independent channels")
    parser.add_argument("--responsive", action="store_true", help="verify hidden wide and narrow gameplay presentation and clicks")
    parser.add_argument("--scale-transition", action="store_true", help="verify fullscreen scale changes and restart")
    parser.add_argument("--forage", action="store_true", help="also wait for an autonomous food and brood cycle in both colonies")
    parser.add_argument("--autosave", action="store_true", help="wait two real minutes for autosave and verify direct restore")
    parser.add_argument("--save-verifier", type=Path, help="AntColonySimCheck.exe path for --autosave")
    parser.add_argument("--scratch-dir", type=Path, help="existing writable parent for the isolated test directory")
    args = parser.parse_args()
    if sys.platform != "win32":
        parser.error("the smoke test requires Windows")
    if args.save_verifier and not args.autosave:
        parser.error("--save-verifier requires --autosave")

    try:
        candidate = args.candidate.resolve(strict=True)
        if not candidate.is_file() or candidate.suffix.casefold() != ".exe":
            raise ValueError("candidate must be a Windows executable file")
        data = args.data.resolve(strict=True) if args.data else None
        if data is not None and not data.is_dir():
            raise ValueError("--data must point to a directory")
        verifier = None
        if args.autosave:
            verifier = (args.save_verifier or candidate.with_name("AntColonySimCheck.exe")).resolve(strict=True)
            if not verifier.is_file() or verifier.suffix.casefold() != ".exe":
                raise ValueError("the save verifier must be a Windows executable file")
        with isolated_directory(args.scratch_dir) as directory:
            if args.scale_transition:
                smoke_scale_transition(candidate, data, directory)
            else:
                smoke(candidate, data, directory / "runtime.txt", args.require_audio,
                      args.forage, verifier, args.require_depth, args.responsive)
    except (OSError, RuntimeError, ValueError, subprocess.TimeoutExpired) as exc:
        print(f"smoke_window: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

