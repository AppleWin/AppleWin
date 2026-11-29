# Appletini ONE slot 7 firmware

The two ROM resources contain the slot page at $C700 (256 bytes) and the expansion ROM at $C800 (2,048 bytes). SmartPort.asm is the corresponding F1.0.8 assembly, including its Apple SSC and a2retronet attribution. The firmware project supplies the assembler and original sources. [Appletini ONE F1.0.8](https://github.com/hasseily/appletini-one/tree/c5044416fb1bf4543157f64cbb4114e4480094c0)

| Resource | SHA-256 |
| --- | --- |
| Appletini_C700.rom | d8df8553530dd984a0452d708d8971f450c323fe83a240876ec7ef9b03b707de |
| Appletini_C800.rom | 3410c0649b12d15f4d82e4d66e9fd063b179e9822c4f2a1358410097c45d9f54 |

The emulator ports the Appletini video and SmartPort implementations from GSSquared. The source files identify their upstream revisions. The [GPLv3 terms](../../assets/licenses/GPL-3.0.txt) cover the ported code, and the [Terminus font license](../../assets/licenses/Terminus-OFL.txt) covers the linear text glyphs.

## Test disks

Mount a working copy of either disk as SmartPort unit 1, then enter `PR#7` at the Applesoft prompt. Both images come from [Appletini Software 1.3.9](https://github.com/hasseily/appletini-software/releases/tag/1.3.9).

- [Appletini-Demos.po](../../test/Appletini/disks/Appletini-Demos.po) boots the demo launcher. Choose **New Image Modes** for graphics or **Speed Race** for the accelerator. The demo programs, libraries, and media retain their original license terms. [Demo sources and credits](https://github.com/hasseily/appletini-software/tree/1.3.9/demos/appletini_demos)
- [DOOM-GS.hdv](../../test/Appletini/disks/DOOM-GS.hdv) boots the 65C02 port on an enhanced Apple IIe. The port uses GPLv2 and the shareware game data retain id Software's terms. [DOOM port sources and credits](https://github.com/hasseily/appletini-software/tree/1.3.9/demos/doom_gs)

## Running DOOM GS

Use the enhanced Apple IIe, an AppleMouse II in slot 2, a Phasor in slot 4 and Appletini ONE in slot 7. Mount a working copy of DOOM-GS.hdv as unit 1. On the IIe, select **8 MB** (default) or **16 MB** under **RamWorks** in the slot 7 options. Apply the setting and restart the emulated machine. Appletini provides this RAM with an empty auxiliary slot or an extended 80-column card. The standard 1 KB 80-column card and a separate RamWorks III keep their configured memory.

```bat
AppleWin-x64.exe -model apple2ee -s2 mouse -s4 phasor -s7 appletini -s7h1 DOOM-GS.hdv
```

The display reads Super Hi-Res pixels, scanline controls and palettes from base auxiliary memory while the CPU selects other banks. SmartPort controller status/control selector $80 supplies the AMEM copy/fill API.

In **Slots**, open the slot 7 options and set **CPU speed** to **33.333 MHz** for the DOOM configuration. Keep AppleWin's main speed at its normal setting. The Appletini options also provide 2.8 MHz, 7 MHz, 14 MHz, TURBO and a host-calibrated Unlimited setting. TURBO approximates the [F1.3.11 accelerator](https://github.com/hasseily/appletini-one/blob/F1.3.11/docs/releases/F1.3.11.md) on the enhanced IIe. Its throughput depends on the instructions and how often the FPGA can fetch code from its cache. The virtual mouse and Phasor use the Apple II bus clock. Each Mockingboard or Phasor access restarts a 512-cycle interval at native speed, which lets software detect the sound card at any accelerator setting.

## Compatibility and checks

The slot 7 ROM and block commands follow F1.0.8. The memory API follows the GSSquared DOOM implementation and the F1.3.11 bank limits. In 16 MB mode the CPU can select auxiliary banks $00 through $FE at $C071 or $C073. Writing $FF keeps the active bank selected. The copy/fill API accepts the same range in this mode. Appletini also supplies SHR4, 3200-color and PAL256 display modes, A2Li page composition, and the linear text overlay. AppleWin accepts raw HDVs up to 32 MiB. Appletini supports eight SmartPort unit numbers and honors the 2MG write-protect flag.

The guest tests use an ACME assembler on PATH, Python 3 and a built Windows executable. The video tests use Pillow. These commands create their own disposable disk images. The DOOM check uses the included DOOM-GS.hdv. For the Ultim8 check, supply the released Ultim8 Ultimas 1.0.2 HDV. They boot disposable copies.

```bat
python test/Appletini/slot7_boot.py x64/Release/AppleWin-x64.exe
python test/Appletini/slot7_units.py x64/Release/AppleWin-x64.exe
python test/Appletini/memory_api.py x64/Release/AppleWin-x64.exe
python test/Appletini/slot7_video.py x64/Release/AppleWin-x64.exe
python test/Appletini/slot7_extended_video.py x64/Release/AppleWin-x64.exe
python test/Appletini/snapshot.py x64/Release/AppleWin-x64.exe
python test/Appletini/slot7_clock.py x64/Release/AppleWin-x64.exe
python test/Appletini/doom_smoke.py x64/Release/AppleWin-x64.exe test/Appletini/disks/DOOM-GS.hdv --clock-hz 33333333
python test/Appletini/ultim8_smoke.py x64/Release/AppleWin-x64.exe U8Ultima-1.0.2.hdv
```
