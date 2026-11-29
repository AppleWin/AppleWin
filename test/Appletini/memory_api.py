"""Run the slot 7 Appletini physical-memory API regression inside AppleWin."""
import argparse
from pathlib import Path
import tempfile

from slot7_boot import HERE, make_guest_disk, run_guest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    for mb, api_max, cpu_max in ((8, 126, 127), (16, 254, 254)):
        with tempfile.TemporaryDirectory(prefix="applewin-amem-") as tmp:
            defines = [f"-Dapi_max={api_max}", f"-Dcpu_max={cpu_max}"]
            image, marker, _ = make_guest_disk(Path(tmp), HERE / "memory_api.a", defines)
            config = f"[Configuration\\Slot 7]\nCard type=26\nAppletini RamWorks MB={mb}\n"
            run_guest(args.executable.resolve(), image, marker, config=config, extra_args=("-aux", "empty"))
        print(f"PASS: {mb} MB, isolated CPU banks 0..{cpu_max}, both bank switches, "
              f"AMEM limit {api_max}, ordered COPY/FILL and error handling.")


if __name__ == "__main__":
    main()