"""Verify Appletini RAM, pending disk writes and a missing image across a native save state.

Run on Windows with ACME on PATH:
    python test/Appletini/snapshot.py x64/Release/AppleWin-x64.exe
"""
import argparse
import ctypes
import re
import subprocess
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

from slot7_boot import BLOCK_SIZE, HERE, ROOT, close_emulator, make_guest_disk


def launch(executable, directory, args):
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    return subprocess.Popen(
        [executable, "-conf", directory / "guest.ini", "-noreg", "-no-printscreen-key",
         "-no-hook-system-key", "-m", "-no-di", "-model", "apple2ee", *args],
        cwd=directory, startupinfo=startup)


def wait_for_marker(process, image, block, expected):
    deadline = time.monotonic() + 25
    while process.poll() is None and time.monotonic() < deadline:
        with image.open("rb") as stream:
            stream.seek(block * BLOCK_SIZE)
            result = stream.read(8)
        if result.startswith(expected):
            return
        if result.startswith(b"!"):
            raise RuntimeError(f"Guest failure {result.hex(' ')}")
        time.sleep(.03)
    raise RuntimeError(f"Guest did not report {expected!r}, exit code {process.poll()}")


def save_state(process):
    """Dispatch AppleWin's ordinary Save State command to this test instance."""
    user32 = ctypes.windll.user32
    handles = []
    callback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    @callback
    def find_frame(window, unused):
        pid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(window, ctypes.byref(pid))
        name = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(window, name, len(name))
        if pid.value == process.pid and name.value == "APPLE2FRAME":
            handles.append(window)
        return True

    user32.EnumWindows(find_frame, 0)
    if len(handles) != 1:
        raise RuntimeError("Cannot find the guest AppleWin frame")
    user32.SendMessageW(handles[0], 0x0402, 0, 0)  # WM_USER_SAVESTATE


def check_state(executable, directory, aux_args, ramworks_mb=8):
    implicit = "-r" not in aux_args
    # Switch between a 2-bank auxiliary card and Appletini's own 128 banks
    # across load. The .SYSTEM verifies data in both the active and base banks.
    num_banks = (255 if ramworks_mb == 16 else 128) if implicit else 2
    bank = num_banks - 1
    image, marker, data = make_guest_disk(directory, HERE / "snapshot.a",
                                          [f"-Daux_test_bank={bank}"])
    missing = directory / "missing.hdv"
    header = (ROOT / "resource/version.h").read_text()
    version = re.search(r"#define APPLEWIN_VERSION ([\d,]+)", header)[1].replace(",", ".")
    (directory / "guest.ini").write_text(
        f"[Configuration]\nVersion={version}\n[Configuration\\Slot 7]\n"
        f"Card type=26\nAppletini Clock Hz=33333333\nAppletini RAM32=1\n"
        f"Appletini RamWorks MB={ramworks_mb}\n"
        f"Last Harddisk Image 2={missing}\n")
    # Unit 1 is the ProDOS HDV, unit 2 remains reserved, and RAM32 gets unit 3.
    process = launch(executable, directory,
                     ["-s7", "appletini", "-s7h1", image, *aux_args])
    try:
        wait_for_marker(process, image, marker, b"SAVE")
        # The guest waits for 160 vertical blanks after sending the prefix
        # and first 123 bytes. Verify the recorded state before resuming.
        time.sleep(.12)
        save_state(process)
        state, = directory.glob("*.aws.yaml")
        saved = state.read_text()
        if aux_args == ["-aux", "empty"] and "Configured Auxiliary Card: Empty" not in saved:
            raise RuntimeError("The integrated snapshot lost the empty auxiliary slot")
        for pattern in ("Card: Appletini ONE", "CPU Clock Hz: 33333333",
                        "Speed Control: 0x03", "Preflight Family: 1", "RAM32 Enabled: true",
                        "RAM32 Unit: 2", "Unavailable Unit 2:", f"Num Aux Banks: 0x{num_banks:03X}",
                        f"RamWorks MB: {ramworks_mb}",
                        r"Command FIFO:\s+Length: 123", r"Preflight Prefix:\s+Length: 6"):
            if not re.search(pattern, saved):
                raise RuntimeError(f"Unexpected snapshot, missing {pattern!r}")
    finally:
        close_emulator(process)

    override = ["-r", "2"] if implicit else ["-r", "128"]
    process = launch(executable, directory, [*override, "-load-state", state])
    try:
        wait_for_marker(process, image, marker, b"PASS")
        if aux_args == ["-aux", "empty"]:
            save_state(process)
            if "Configured Auxiliary Card: Empty" not in state.read_text():
                raise RuntimeError("Loading the snapshot changed the configured auxiliary card")
    finally:
        close_emulator(process)
    with image.open("rb") as stream:
        stream.seek(data * BLOCK_SIZE)
        if stream.read(BLOCK_SIZE) != b"\x37" * 123 + b"\x41" * 389:
            raise RuntimeError("Restored partial write differs from expected HDV block")
    if missing.exists():
        raise RuntimeError("The missing image was created")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    for mb, aux_args in ((8, []), (8, ["-aux", "empty"]), (16, ["-aux", "empty"]), (16, ["-r", "2"])):
        with tempfile.TemporaryDirectory(prefix="applewin-appletini-state-") as tmp:
            check_state(args.executable.resolve(), Path(tmp), aux_args, mb)
    print("PASS: restored Appletini partial block write, reserved unit, RAM32, "
          "clock latch, and auxiliary RAM with integrated 8/16 MB RAM and a separate auxiliary card.")


if __name__ == "__main__":
    main()
