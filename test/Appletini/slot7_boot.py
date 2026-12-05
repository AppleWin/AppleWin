"""Boot and test AppleWin's slot 7 Appletini using the bundled ProDOS image.

Requires Windows, Python 3 and the ACME 6502 cross-assembler on PATH.
Run: python test/Appletini/slot7_boot.py x64/Release/AppleWin-x64.exe
"""
import argparse
import ctypes
import itertools
import re
import subprocess
import tempfile
import time
from pathlib import Path
from ctypes import wintypes

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BLOCK_SIZE = 512


def read_word(image, offset):
    return int.from_bytes(image[offset:offset + 2], "little")


def make_guest_disk(directory, source=HERE / "slot7_boot.a", defines=()):
    """Install a guest .SYSTEM as ProDOS's first system program on a copy."""
    image = bytearray((ROOT / "bin" / "ProDOS_2_4_3.po").read_bytes())
    files = {}
    block = 2
    while block:
        for index in range(13):
            pos = block * BLOCK_SIZE + 4 + 39 * index
            if image[pos] >> 4 in (1, 2):
                length = image[pos] & 15
                files[image[pos + 1:pos + 1 + length].decode()] = pos
        block = read_word(image, block * BLOCK_SIZE + 2)

    # These two seedling files provide allocated blocks on the private copy.
    marker, data = (read_word(image, files[name] + 17)
                    for name in ("VIEW.README", "FASTDSK.CONF"))
    binary = directory / "TEST.SYSTEM"
    subprocess.run(["acme", "-f", "plain", "-o", binary, f"-Dmarker_block={marker}",
                    f"-Ddata_block={data}", *defines, source], check=True)
    guest = binary.read_bytes()

    # BASIC.SYSTEM is a sapling. Reuse its existing allocation and EOF, then
    # move its directory entry ahead of all other system files.
    entry = files["BASIC.SYSTEM"]
    eof = int.from_bytes(image[entry + 21:entry + 24], "little")
    if image[entry] >> 4 != 2 or len(guest) > eof:
        raise ValueError("BASIC.SYSTEM cannot hold the test guest")
    index = BLOCK_SIZE * read_word(image, entry + 17)
    for page, pos in enumerate(range(0, len(guest), BLOCK_SIZE)):
        block = image[index + page] + 256 * image[index + 256 + page]
        payload = guest[pos:pos + BLOCK_SIZE]
        image[block * BLOCK_SIZE:block * BLOCK_SIZE + len(payload)] = payload
    name = b"TEST.SYSTEM"
    image[entry] = (image[entry] & 0xf0) | len(name)
    image[entry + 1:entry + 16] = name.ljust(15, b"\0")
    first = 2 * BLOCK_SIZE + 4 + 39
    image[first:first + 39], image[entry:entry + 39] = image[entry:entry + 39], image[first:first + 39]
    for block in (marker, data):
        image[block * BLOCK_SIZE:(block + 1) * BLOCK_SIZE] = bytes(BLOCK_SIZE)
    path = directory / "guest.hdv"
    path.write_bytes(image)
    return path, marker, data


def frame_window(pid):
    """Find the emulator frame belonging to the test process."""
    result = []
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32 = ctypes.windll.user32

    @callback_type
    def visit(window, unused):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(window, ctypes.byref(owner))
        name = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(window, name, len(name))
        if owner.value == pid and name.value == "APPLE2FRAME":
            result.append(window)
            return False
        return True

    user32.EnumWindows(visit, 0)
    return result[0] if result else None


def message(window, code, value=0):
    result = ctypes.c_size_t()
    if not ctypes.windll.user32.SendMessageTimeoutW(window, code, value, 0, 0x0002,
                                                     20000, ctypes.byref(result)):
        raise RuntimeError("AppleWin did not handle the test window message")


def snapshot_main_memory(window, path):
    message(window, 0x402)  # WM_USER_SAVESTATE
    mem = bytearray()
    with path.open() as stream:
        for line in stream:
            if line.strip() == "Main Memory:":
                break
        for line in stream:
            match = re.fullmatch(r"\s*([0-9a-fA-F]{4}): ([0-9a-fA-F]+)\s*", line)
            if match is None or int(match[1], 16) != len(mem):
                break
            mem.extend(bytes.fromhex(match[2]))
    if len(mem) < 65536:
        raise ValueError("Incomplete AppleWin main memory snapshot")
    return mem


def close_emulator(process):
    window = frame_window(process.pid)
    if window:
        ctypes.windll.user32.PostMessageW(window, 0x0010, 0, 0)  # WM_CLOSE
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


def start_emulator(executable, image, extra_args=(), card="appletini", config=""):
    conf = image.parent / "guest.ini"
    header = (ROOT / "resource" / "version.h").read_text()
    version = re.search(r"#define APPLEWIN_VERSION ([\d,]+)", header)[1].replace(",", ".")
    conf.write_text(f"[Configuration]\nVersion={version}\n{config}")
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    return subprocess.Popen([executable, "-conf", conf, "-noreg", "-no-printscreen-key",
                                "-no-hook-system-key", "-no-di", "-model", "apple2ee",
                                "-s7", card, "-s7h1", image, *extra_args],
                               cwd=image.parent, startupinfo=startup)


def run_guest(executable, image, marker, timeout=40, extra_args=(), card="appletini", after_pass=None, config=""):
    process = start_emulator(executable, image, ["-m", *extra_args], card, config)
    state = b""
    try:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if process.poll() is not None:
                raise RuntimeError(f"AppleWin exited early, code {process.returncode}")
            with image.open("rb") as stream:
                stream.seek(marker * BLOCK_SIZE)
                state = stream.read(8)
            if state.startswith(b"PASS"):
                if after_pass:
                    after_pass(process)
                return
            if state.startswith(b"!"):
                raise RuntimeError(f"guest reported failure {state.hex(' ')}")
            time.sleep(0.1)
        raise TimeoutError(f"guest timed out, last result block starts {state.hex(' ')}")
    finally:
        if process.poll() is None:
            close_emulator(process)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="applewin-slot7-") as tmp:
        image, marker, data = make_guest_disk(Path(tmp))
        run_guest(args.executable.resolve(), image, marker)
        expected = bytes(x ^ mask for mask, x in itertools.product((0xa5, 0x5a), range(256)))
        with image.open("rb") as stream:
            stream.seek(data * BLOCK_SIZE)
            if stream.read(BLOCK_SIZE) != expected:
                raise RuntimeError("host data does not match the guest's 512-byte pattern")
        print(f"PASS: Applesoft PR#7 booted ProDOS, identified Appletini SP, "
              f"wrote and read block {data}, and the HDV contains all 512 expected bytes.")


if __name__ == "__main__":
    main()
