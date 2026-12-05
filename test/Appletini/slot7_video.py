"""Check Appletini scanout against a known image drawn by a 65C02 guest."""
import argparse
import ctypes
import tempfile
import time
from pathlib import Path

from PIL import Image

from slot7_boot import frame_window, make_guest_disk, run_guest

HERE = Path(__file__).resolve().parent


def capture_frame(process, folder):
    # Use the emulator's screenshot command even with the global hotkey disabled.
    window = frame_window(process.pid)
    if not window:
        raise RuntimeError("could not find the emulator window")
    time.sleep(0.15)  # the guest set its final switch just after writing the marker
    ctypes.windll.user32.SendMessageW(window, 0x0312, 0x0404, 0)
    shots = list(folder.glob("*.png"))
    if len(shots) != 1:
        raise RuntimeError(f"expected one screenshot, found {shots}")
    with Image.open(shots[0]) as image:
        return image.convert("RGB")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    for config in ((), ("-r", "128")):
        test_scanout(args.executable.resolve(), config)
    print("PASS: SHR used base auxiliary pixels, scanline control and palette with both integrated and explicit RamWorks.")


def test_scanout(executable, config):
    with tempfile.TemporaryDirectory(prefix="applewin-shr-") as tmp:
        folder = Path(tmp)
        image, marker, _ = make_guest_disk(folder, HERE / "slot7_video.a")
        def check(process):
            frame = capture_frame(process, folder)
            assert frame.size == (640, 400), frame.size
            for y in (0, 1):
                assert [frame.getpixel((x, y)) for x in range(4)] == [
                    (240, 0, 0), (240, 0, 0), (0, 240, 0), (0, 240, 0)
                ], "SHR scanout changed with the CPU's auxiliary bank"
        run_guest(executable, image, marker, extra_args=config, after_pass=check)



if __name__ == "__main__":
    main()
