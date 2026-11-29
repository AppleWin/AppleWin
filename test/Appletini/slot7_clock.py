"""Check Appletini CPU acceleration and 1 MHz peripheral timing in a real guest."""
import argparse
import ctypes
from pathlib import Path
import struct
import tempfile
import time

from slot7_boot import HERE, frame_window, make_guest_disk, run_guest


def measure(exe, hz, ignore, pal=False):
    with tempfile.TemporaryDirectory(prefix="applewin-clock-") as tmp:
        disk, block, _ = make_guest_disk(Path(tmp), HERE / "slot7_clock.a")
        config = ("[Configuration\\Slot 4]\nCard type=9\n"
                  f"[Configuration\\Slot 7]\nCard type=26\nAppletini Clock Hz={hz}\nAppletini Ignore C074={int(ignore)}\n")
        def reboot(process):
            # The first run ended with C074=3 followed by 0. Reboot the same
            # emulator, then require a fresh set of readings from its .SYSTEM.
            window = frame_window(process.pid)
            if not window or not ctypes.windll.user32.PostMessageW(window, 0x407, 0, 0):
                raise RuntimeError("Could not request an AppleWin reboot")
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline:
                with disk.open("rb") as stream:
                    stream.seek(block * 512 + 32)
                    if stream.read(1) == b"\x02":
                        return
                time.sleep(0.1)
            raise TimeoutError("Clock guest did not complete its second boot")

        run_guest(exe, disk, block, config=config, extra_args=["-50hz" if pal else "-60hz"],
                  after_pass=reboot)
        with disk.open("rb") as stream:
            stream.seek(block * 512 + 4)
            result = list(struct.iter_unpack("<HH", stream.read(7 * 4)))
            stream.seek(block * 512 + 40)
            intervals = stream.read(7 * 4)[::4]
            if intervals != bytes([8]) * 7:
                raise AssertionError(f"Phasor timer detection interval in bus clocks: {list(intervals)}")
    native = 20 * 256 * 9  # DEC absolute + taken BNE
    bus_hz = 1015625 if pal else 1020484
    frame_clocks = 65 * (312 if pal else 262)
    modes = [True, False, True, False, True, False, False]
    for mode, (cpu_loop, vbl) in zip(modes, result):
        fast = hz != 0 and (ignore or mode)
        # The timer start is a sound-slot write. Its first 512 cycles run
        # at native speed before the accelerator resumes for the CPU loop.
        expected = 512 + (native - 512) * bus_hz / hz if fast else native
        # Includes the loop prologue, tail and reads of VIA registers.
        if fast and hz == 0xffffffff:
            # Turbo adapts to host throughput, with the base CPU rate as its floor.
            if not 0 < cpu_loop <= native * 1.025:
                raise AssertionError(f"Invalid adaptive CPU cycle count {cpu_loop}")
        elif abs(cpu_loop - expected) > max(expected * 0.025, 30):
            raise AssertionError(f"CPU loop used {cpu_loop} bus cycles, expected about {expected:.1f}: {result}")
        if abs(vbl - frame_clocks) > 32:
            raise AssertionError(f"VBL took {vbl} bus cycles, expected {frame_clocks}: {result}")
    print(f"PASS {hz}Hz, ignore={ignore}, {'PAL' if pal else 'NTSC'}; (VIA loop, frame) {result}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    exe = args.executable.resolve()
    for hz in (0, 2800000, 7000000, 14000000, 33333333, 0xffffffff):
        measure(exe, hz, False)
    measure(exe, 33333333, False, pal=True)
    measure(exe, 33333333, True)


if __name__ == "__main__":
    main()
