"""Guest pixel checks for Appletini SHR extensions, paged graphics, and linear text."""
import argparse
import ctypes
import tempfile
import time
from pathlib import Path

from PIL import Image

from slot7_boot import frame_window, make_guest_disk, run_guest, start_emulator
from slot7_video import capture_frame

HERE = Path(__file__).resolve().parent


def check_variant(frame, variant):
    rgb = frame.getpixel
    if variant == 1:  # packed R4G4B4
        assert rgb((0, 0)) == rgb((5, 0)) == (192, 48, 208)
        assert rgb((6, 0)) == (64, 224, 80)
    elif variant == 2:  # PAL256, two half-rows from a single 320-byte source row
        assert rgb((0, 0)) == rgb((0, 3)) == (240, 0, 0)
        assert rgb((320, 0)) == (0, 240, 0)
    elif variant == 3:  # 3200, reversed palette index and relocated line palette
        assert rgb((0, 0)) == (240, 0, 0)
    elif variant in (4, 7):  # lores four-scanline bands and loader hold
        assert min(rgb((130, 8))) > 210 and max(rgb((130, 12))) < 30
    elif variant == 5:  # lores page merge
        assert all(60 <= c <= 180 for c in rgb((130, 8)))
        assert rgb((130, 8)) == rgb((130, 12))
    elif variant == 6:  # ARM, base-aux write capture, SHOW and final composition
        assert rgb((0, 0)) == (170, 0, 0)
    elif variant == 8:  # RGGB uniform white reconstructed within the interior
        assert rgb((200, 100)) == (255, 255, 255)
    elif variant == 9:  # HGR interleaves individual field rows
        assert min(rgb((130, 8))) > 210 and max(rgb((130, 9))) < 30


def check_warm_reset(process, disk, marker):
    # Deliver Ctrl+Break to this emulator's input queue. Save/restore its
    # keyboard state so the user's keyboard and foreground window stay intact.
    user32 = ctypes.windll.user32
    thread = ctypes.windll.kernel32.GetCurrentThreadId()
    window = frame_window(process.pid)
    target = user32.GetWindowThreadProcessId(window, None)
    if not user32.AttachThreadInput(thread, target, True):
        raise RuntimeError("could not attach to test window input")
    keys = (ctypes.c_ubyte * 256)()
    try:
        if not user32.GetKeyboardState(keys):
            raise RuntimeError("could not read test keyboard")
        pressed = type(keys).from_buffer_copy(keys)
        pressed[0x11] |= 0x80
        user32.SetKeyboardState(pressed)
        user32.SendMessageW(window, 0x0100, 0x03, 1)  # WM_KEYDOWN, VK_CANCEL
    finally:
        user32.SetKeyboardState(keys)
        user32.AttachThreadInput(thread, target, False)
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        with disk.open("rb") as stream:
            stream.seek(marker * 512)
            result = stream.read(4)
        if result == b"RASS":
            return
        if result.startswith(b"!"):
            raise RuntimeError("warm reset corrupted an unrelated byte or kept the signed hold")
        time.sleep(0.05)
    raise TimeoutError(f"guest reset vector did not run, marker {result!r}")


def save_video_state(process, folder):
    # WM_USER_SAVESTATE saves directly to the isolated test configuration.
    result = ctypes.c_size_t()
    hwnd = frame_window(process.pid)
    if not ctypes.windll.user32.SendMessageTimeoutW(hwnd, 0x0402, 0, 0, 2, 15000, ctypes.byref(result)):
        raise RuntimeError("AppleWin did not complete the snapshot")
    files = list(folder.glob("*.aws.yaml"))
    if len(files) != 1:
        raise RuntimeError(f"unexpected snapshot files {files}")
    return files[0]


def check_restored_state(executable, folder, disk, snapshot, variant):
    # A fresh instance must recover the captured characters or held pixels.
    result = folder / "restored.png"
    process = start_emulator(executable, disk, ["-load-state", snapshot, "-screenshot-and-exit", result])
    try:
        process.wait(timeout=25)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
    with Image.open(result) as image:
        check_variant(image.convert("RGB"), variant)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("variants", nargs="*", type=int)
    args = parser.parse_args()
    for variant in args.variants or range(1, 12):
        with tempfile.TemporaryDirectory(prefix="applewin-extended-") as tmp:
            folder = Path(tmp)
            image, marker, _ = make_guest_disk(folder, HERE / "slot7_extended_video.a", [f"-Dvariant={variant}"])
            if variant == 11:
                config = ("Emulation Speed=40\nVideo Refresh Rate=1\n"
                          "[Configuration\\Slot 7]\nCard type=26\nAppletini Clock Hz=4294967295\n")
                run_guest(args.executable.resolve(), image, marker, config=config)
                print("PASS: Unlimited LINTXT register polling kept pace with emulated PAL frames")
                continue
            saved = []
            def check(process):
                if variant == 10:
                    check_warm_reset(process, image, marker)
                    return
                frame = capture_frame(process, folder)
                check_variant(frame, variant)
                if variant in (6, 7):
                    saved.append(save_video_state(process, folder))
            run_guest(args.executable.resolve(), image, marker, after_pass=check,
                      config=f"Save State Filename={folder / 'video.aws.yaml'}\n")
            if saved:
                check_restored_state(args.executable.resolve(), folder, image, saved[0], variant)
            print(f"PASS: Appletini video case {variant}")


if __name__ == "__main__":
    main()
