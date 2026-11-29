"""Test gapped slot 7 units, 2MG data offset and write protection in AppleWin."""
import argparse
from pathlib import Path
import struct
import tempfile

from slot7_boot import BLOCK_SIZE, HERE, make_guest_disk, run_guest


def check(executable, locked):
    blocks = 1600  # AppleWin recognizes an 800 KiB ProDOS 2MG as a hard disk.
    header = struct.pack("<4s4sHHIIIII32x", b"2IMG", b"TEST", 64, 1, 1,
                         0x80000000 if locked else 0, blocks, 64, blocks * BLOCK_SIZE)
    payload = bytes(x ^ mask for mask in (0x3c, 0xc3) for x in range(256))
    image = bytearray(header + bytes((blocks - 1) * BLOCK_SIZE) + payload)
    with tempfile.TemporaryDirectory(prefix="applewin-units-") as tmp:
        directory = Path(tmp)
        boot, marker, _ = make_guest_disk(directory, HERE / "slot7_units.a",
                                          [f"-Dblocks={blocks}", f"-Dlocked={int(locked)}"])
        unit = directory / "unit8.2mg"
        unit.write_bytes(image)
        run_guest(executable, boot, marker, extra_args=["-s7h8", unit])
        if not locked:
            image[-BLOCK_SIZE] += 1
            image[-1] -= 1
        if unit.read_bytes() != image:
            raise AssertionError("Unexpected change in the 2MG header, data, or write-protected image")
    print(f"PASS: two devices, units 2–7 absent; unit 8 read block {blocks-1} "
          f"after its 64-byte 2MG header; {'write returned $2B' if locked else 'write reached the correct block'}.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    exe = parser.parse_args().executable.resolve()
    check(exe, False)
    check(exe, True)
