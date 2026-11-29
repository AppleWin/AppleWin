"""Play E1M1 from a supplied Appletini DOOM.hdv on native AppleWin.

Requires Windows, Python 3 and Pillow. Example:
  python test/Appletini/doom_smoke.py AppleWin.exe DOOM.hdv --frames captures
Use --symbols with the game's generated lgame.inc and rlayout.inc directory
when testing an HDV built with a different layout.
"""
import argparse
from array import array
import ctypes
import hashlib
import re
import shutil
import tempfile
import time
import wave
from pathlib import Path

from PIL import Image, ImageChops

from slot7_boot import close_emulator, frame_window, start_emulator

IMAGE_HASH = "b5568227b1b0f37efb7b46e143d20b3350970ba17c763a408fe79f40455996c1"
ADDRESSES = {
    "G_GAMESTATE": 0x1DBA, "G_GAMEMAP": 0x1DBE, "G_GAMETIC": 0x1DC0,
    "G_MENUACTIVE": 0x1E6B, "G_USERGAME": 0x1E02, "G_DEMOPLAY": 0x1E06,
    "VIEWX": 0x0310, "VIEWY": 0x0314,
}


def symbols(image, directory):
    if directory is None:
        if hashlib.sha256(image.read_bytes()).hexdigest() != IMAGE_HASH:
            raise ValueError("Supply --symbols for the layout of this DOOM.hdv")
        return ADDRESSES
    source = "\n".join((directory / name).read_text() for name in ("lgame.inc", "rlayout.inc"))
    values = dict(re.findall(r"(?m)^(\w+)\s*=\s*\$([0-9a-fA-F]+)", source))
    return {name: int(values[name], 16) for name in ADDRESSES}


def message(window, code, value=0):
    result = ctypes.c_size_t()
    if not ctypes.windll.user32.SendMessageTimeoutW(window, code, value, 0, 0x0002,
                                                     20000, ctypes.byref(result)):
        raise RuntimeError("AppleWin did not handle the test window message")


def guest_state(window, folder, addresses):
    message(window, 0x402)  # WM_USER_SAVESTATE
    mem = bytearray()
    with (folder / "DOOM.aws.yaml").open() as stream:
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
    return {name: int.from_bytes(mem[addr:addr + (4 if name in ("G_GAMETIC", "VIEWX", "VIEWY") else 1)], "little")
            for name, addr in addresses.items()}


def wait_state(window, folder, addresses, predicate, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        state = guest_state(window, folder, addresses)
        if predicate(state):
            return state
        time.sleep(0.5)
    raise TimeoutError(f"DOOM did not reach the requested state: {state}")


def capture(window, directory):
    before = set(directory.glob("*_[0-9]*.png"))
    message(window, 0x0312, 0x0404)  # AppleWin's PrintScreen handler
    path, = set(directory.glob("*_[0-9]*.png")) - before
    with Image.open(path) as source:
        frame = source.convert("RGB")
    if frame.size != (640, 400) or len(frame.getcolors(640 * 400)) < 25:
        raise RuntimeError("Expected a multicolour SHR gameplay image")
    return frame


def play(executable, image, addresses, directory, frames, timeout, clock_hz):
    disk = directory / "DOOM.hdv"
    shutil.copy2(image, disk)
    speed = 10 if clock_hz else 40
    config = (f"Emulation Speed={speed}\n"
              "[Configuration\\Slot 2]\nCard type=7\n"
              "[Configuration\\Slot 4]\nCard type=9\n")
    wav = directory / "phasor.wav"
    if clock_hz:
        config += f"[Configuration\\Slot 7]\nCard type=26\nAppletini Clock Hz={clock_hz}\n"
    arguments = ["-wav-mockingboard", wav] if clock_hz else ["-m"]
    process = start_emulator(executable, disk, arguments, config=config)
    try:
        deadline = time.monotonic() + timeout
        while not (window := frame_window(process.pid)):
            if process.poll() is not None or time.monotonic() >= deadline:
                raise RuntimeError("AppleWin did not start")
            time.sleep(0.1)
        state = wait_state(window, directory, addresses,
                           lambda s: s["G_GAMESTATE"] == 3 and 0 < s["G_GAMETIC"] < 0x100000, timeout)
        if not state["G_MENUACTIVE"]:
            message(window, 0x0102, 27)  # WM_CHAR, Escape
            wait_state(window, directory, addresses, lambda s: s["G_MENUACTIVE"] == 1, timeout)
        for _ in range(3):  # New Game, episode, skill
            message(window, 0x0102, 13)
            time.sleep(0.35)
        in_level = lambda s: (s["G_GAMESTATE"], s["G_GAMEMAP"], s["G_USERGAME"], s["G_DEMOPLAY"]) == (0, 1, 1, 0)
        before = wait_state(window, directory, addresses, lambda s: in_level(s) and s["VIEWY"] != 0, timeout)
        time.sleep(0.4)
        first = capture(window, directory)
        for _ in range(3):
            message(window, 0x0102, ord("W"))
            time.sleep(0.2)
        after = wait_state(window, directory, addresses,
                           lambda s: in_level(s) and (s["VIEWX"], s["VIEWY"]) != (before["VIEWX"], before["VIEWY"]), timeout)
        time.sleep(0.3)
        last = capture(window, directory)
        if ImageChops.difference(first, last).getbbox() is None:
            raise RuntimeError("Rendered E1M1 did not respond to movement")
        if frames:
            frames.mkdir(parents=True, exist_ok=True)
            first.save(frames / "e1m1.png")
            last.save(frames / "e1m1-walking.png")
        print(f"PASS: E1M1, W changed position from ({before['VIEWX']:08X},{before['VIEWY']:08X}) "
              f"to ({after['VIEWX']:08X},{after['VIEWY']:08X}) and the rendered frame changed.")
    finally:
        if process.poll() is None:
            close_emulator(process)
    if clock_hz:
        with wave.open(str(wav)) as recording:
            channels, width, rate, length, _, _ = recording.getparams()
            data = array("h", recording.readframes(length))
        if channels != 2 or width != 2 or length < rate:
            raise AssertionError(f"Expected Phasor waveform: {channels} channels, {rate} Hz, {length} frames")
        left, right = data[::2], data[1::2]
        if left == right or min(max(side) - min(side) for side in (left, right)) < 256:
            raise AssertionError("Expected distinct, active Phasor left and right channels")
        print(f"PASS: Phasor captured {length} stereo frames at {rate} Hz, range {min(data)}..{max(data)}")
        if frames:
            shutil.copyfile(wav, frames / "phasor.wav")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("image", type=Path)
    parser.add_argument("--symbols", type=Path)
    parser.add_argument("--frames", type=Path)
    parser.add_argument("--clock-hz", type=int, default=0, help="test the Appletini accelerator with Phasor audio at this clock rate")
    parser.add_argument("--timeout", type=int, default=120)
    args = parser.parse_args()
    addresses = symbols(args.image, args.symbols)
    with tempfile.TemporaryDirectory(prefix="applewin-doom-") as tmp:
        play(args.executable.resolve(), args.image, addresses, Path(tmp), args.frames, args.timeout, args.clock_hz)


if __name__ == "__main__":
    main()
