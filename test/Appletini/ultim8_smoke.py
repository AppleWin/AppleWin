"""Play the Brooks title and Ultima V Phasor arrangement on the 1.0.2 release HDV."""
import argparse
from array import array
import hashlib
from pathlib import Path
import shutil
import tempfile
import time
import wave
import zlib

from PIL import Image

from slot7_boot import close_emulator, frame_window, message, read_word, snapshot_main_memory, start_emulator


IMAGE_HASH = "262e1204b5c61f0e184ee3a34706e002fd6257a5f418d92d5e2eb5db9282226d"
# RGB SHA-256 from independently decoding both fields and line palettes of TITLE.3200.
TITLE_RGB_HASH = "a44adec9468e1eb809dd4ed612f08a9d2096dbfd92eb4f836beb6c1d544a5172"
CLOCKS = (0, 2800000, 7000000, 14000000, 33333333, 0xfffffffe, 0xffffffff)


def menu(ram, shortcuts):
    rows = read_word(ram, 0x0c)  # MENU_ROWS, four bytes per item
    return ram[rows:rows + 4 * len(shortcuts):4] == shortcuts


def wait_for(process, label, probe, timeout):
    end = time.monotonic() + timeout
    while process.poll() is None and time.monotonic() < end:
        result = probe()
        if result:
            return result
        time.sleep(0.25)
    raise RuntimeError(f"Ultim8 did not reach {label} (AppleWin exit code {process.poll()})")


def capture_picture(window, temp, output, name):
    before = set(temp.glob("*.png"))
    message(window, 0x0312, 0x0404)
    picture, = set(temp.glob("*.png")) - before
    if output:
        shutil.copyfile(picture, output / f"{name}.png")
    return picture


def check_audio(wav, cuts, output):
    with wave.open(str(wav)) as recording:
        rate = recording.getframerate()
        if (recording.getnchannels(), recording.getsampwidth(), rate) != (2, 2, 44100):
            raise AssertionError("Expected 44.1 kHz 16-bit stereo Phasor output")
        for name, byte_offset in cuts:
            # The live WAV may have a pending stdio buffer. Sample an earlier
            # half second, wholly within the two seconds reserved for this song.
            end = min(byte_offset // 4, recording.getnframes()) - rate // 4
            if end < rate // 2:
                raise AssertionError(f"Missing {name} recording")
            recording.setpos(end - rate // 2)
            pcm = recording.readframes(rate // 2)
            samples = array("h", pcm)
            left, right = samples[::2], samples[1::2]
            if left == right or min(max(side) - min(side) for side in (left, right)) < 256:
                raise AssertionError(f"{name} has no distinct, active stereo output")
            if output:
                with wave.open(str(output / f"{name}.wav"), "wb") as clip:
                    clip.setparams((2, 2, rate, 0, "NONE", "not compressed"))
                    clip.writeframes(pcm)


def run(exe, image, temp, hz, ram_mb, output, timeout):
    disk = temp / "Ultim8.hdv"
    shutil.copyfile(image, disk)
    config = ("Emulation Speed=10\nVideo Emulation=4\nVideo Style=3\nVideo Refresh Rate=1\n"
              "[Configuration\\Slot Auxiliary]\nCard type=0\n"
              "[Configuration\\Slot 4]\nCard type=9\n"
              f"[Configuration\\Slot 7]\nCard type=26\nAppletini RamWorks MB={ram_mb}\nAppletini Clock Hz={hz}\n")
    wav = temp / "phasor.wav"
    process = start_emulator(exe, disk, ["-s4", "phasor", "-wav-mockingboard", wav], config=config)
    try:
        window = wait_for(process, "the emulator window", lambda: frame_window(process.pid), timeout)
        def wait_ram(label, predicate):
            def probe():
                ram = snapshot_main_memory(window, temp / "Ultim8.aws.yaml")
                return ram if predicate(ram) else None
            return wait_for(process, label, probe, timeout)

        # CRC of the 32,000 pixel bytes of the release's MAIN Brooks field.
        wait_ram("the Brooks title", lambda ram: zlib.crc32(ram[0x2000:0x9d00]) == 0x2e692031)
        # In this release $0EBD is music_state and $0EBE is the slot page.
        # The initial Stones arrangement uses the Phasor's compatibility mode.
        wait_ram("Stones on the slot 4 Phasor", lambda ram: ram[0x0ebd:0x0ebf] == b"\x01\xc4")
        time.sleep(2)
        cuts = [("stones", wav.stat().st_size)]
        with Image.open(capture_picture(window, temp, output, "title")) as title:
            if title.size != (640, 400) or hashlib.sha256(title.convert("RGB").tobytes()).hexdigest() != TITLE_RGB_HASH:
                raise AssertionError("Displayed title differs from the released Brooks fields and palettes")

        message(window, 0x0102, 13)
        wait_ram("the HGR launcher after Return", lambda ram: menu(ram, b"012345XC"))
        # Allow the HGR menu to finish drawing before capturing it.
        if output:
            time.sleep(.6)
            capture_picture(window, temp, output, "launcher")
        for key, shortcuts in (("X", b"PMI"), ("M", b"1234"), ("4", b"123456N")):
            message(window, 0x0102, ord(key))
            wait_ram(f"the menu after {key}", lambda ram: menu(ram, shortcuts))
        message(window, 0x0102, ord("1"))  # Ultima V (Phasor), Ultima Theme
        wait_ram("the four-chip arrangement", lambda ram: ram[0x0ebd:0x0ebf] == b"\x01\xc4"
                 and ram[0x0e:0x10] == b"\x10\xc4" and ram[0x0ec4] != 0)
        time.sleep(2)
        cuts.append(("ultima-theme", wav.stat().st_size))
        if output:
            capture_picture(window, temp, output, "jukebox")
    finally:
        close_emulator(process)
    check_audio(wav, cuts, output)
    print(f"PASS {hz} Hz, {ram_mb} MB: Brooks title, HGR launcher, Extras, native Phasor jukebox and stereo audio", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("image", type=Path)
    parser.add_argument("--hz", type=int, choices=CLOCKS, nargs="+", default=CLOCKS)
    parser.add_argument("--ram-mb", type=int, choices=(8, 16), default=8)
    parser.add_argument("--timeout", type=float, default=35, help="seconds per guest transition")
    parser.add_argument("--evidence", type=Path, help="keep screenshots and audio clips for each speed")
    args = parser.parse_args()
    if hashlib.sha256(args.image.read_bytes()).hexdigest() != IMAGE_HASH:
        parser.error("Supply the released U8Ultima-1.0.2.hdv")
    for hz in args.hz:
        output = args.evidence / str(hz) if args.evidence else None
        if output:
            output.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="applewin-ultim8-") as tmp:
            run(args.executable.resolve(), args.image, Path(tmp), hz, args.ram_mb, output, args.timeout)


if __name__ == "__main__":
    main()
