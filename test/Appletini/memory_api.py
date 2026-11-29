"""Run the slot 7 Appletini physical-memory API regression inside AppleWin."""
import argparse
from pathlib import Path
import tempfile

from slot7_boot import HERE, make_guest_disk, run_guest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="applewin-amem-") as tmp:
        image, marker, _ = make_guest_disk(Path(tmp), HERE / "memory_api.a")
        run_guest(args.executable.resolve(), image, marker, extra_args=("-r", "128"))
    print("PASS: guest AMEM STATUS, ordered COPY/FILL across cached pages, "
          "physical bank isolation, overlap refusal and result counters.")


if __name__ == "__main__":
    main()