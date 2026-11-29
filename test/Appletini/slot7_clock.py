"""Check Appletini CPU acceleration and 1 MHz peripheral timing in a real guest."""
import argparse
import ctypes
from pathlib import Path
import struct
import tempfile
import time

from slot7_boot import HERE, frame_window, make_guest_disk, run_guest


TURBO = 0xfffffffe
UNLIMITED = 0xffffffff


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
            stream.seek(block * 512 + 80)
            mixes = [ticks for ticks, in struct.iter_unpack("<Hxx", stream.read(7 * 4))]
            if intervals != bytes([8]) * 7:
                raise AssertionError(f"Phasor timer detection interval in bus clocks: {list(intervals)}")
    # One whole outer turn includes the DEC/BNE loop and its bookkeeping.
    # Both loops save one native clock on their final untaken branch.
    native_dec = 20 * 2314 - 1
    native_mix = 48 * 1024 - 1
    # F1.3.11 FPGA simulation: warm DEC and CPUSPEED turns take 2,308
    # and 736 fabric clocks respectively at 133 1/3 MHz.
    fabric_hz = 400_000_000 / 3
    turbo_dec_hz = fabric_hz * 2314 / 2308
    turbo_mix_hz = fabric_hz * 1024 / 736
    bus_hz = 1015625 if pal else 1020484
    frame_clocks = 65 * (312 if pal else 262)
    modes = [True, False, True, False, True, False, False]
    for mode, (cpu_loop, vbl), mix in zip(modes, result, mixes):
        fast = hz != 0 and (ignore or mode)
        loops = (("DEC", cpu_loop, native_dec, turbo_dec_hz),
                 ("CPUSPEED", mix, native_mix, turbo_mix_hz))
        for name, observed, native, turbo_hz in loops:
            # The timer start is a sound-slot write. Its first 512 cycles run
            # at native speed before the accelerator resumes for the CPU loop.
            if fast and hz == UNLIMITED:
                if not 0 < observed <= native * 1.025:
                    raise AssertionError(f"Invalid adaptive CPU cycle count {observed}")
                continue
            effective = turbo_hz if hz == TURBO else hz
            expected = 512 + (native - 512) * bus_hz / effective if fast else native
            # Includes the loop prologue, tail and reads of VIA registers.
            tolerance = 10 if fast and hz == TURBO else max(expected * 0.025, 30)
            if abs(observed - expected) > tolerance:
                raise AssertionError(f"{name} used {observed} bus cycles, expected about {expected:.1f}")
        if abs(vbl - frame_clocks) > 32:
            raise AssertionError(f"VBL took {vbl} bus cycles, expected {frame_clocks}: {result}")
    print(f"PASS clock {hz}, ignore={ignore}, {'PAL' if pal else 'NTSC'}",
          f"(VIA loop, frame) {result}, CPUSPEED loop {mixes}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    exe = args.executable.resolve()
    for hz in (0, 2800000, 7000000, 14000000, 33333333, TURBO, UNLIMITED):
        measure(exe, hz, False)
    measure(exe, 33333333, False, pal=True)
    measure(exe, 33333333, True)
    measure(exe, TURBO, False, pal=True)
    measure(exe, TURBO, True)


if __name__ == "__main__":
    main()
