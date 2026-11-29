# Appletini ONE slot 7 firmware

The two ROM resources contain the slot page at $C700 (256 bytes) and the expansion ROM at $C800 (2,048 bytes). SmartPort.asm is the corresponding F1.0.8 assembly, including its Apple SSC and a2retronet attribution. The firmware project supplies the assembler and original sources. [Appletini ONE F1.0.8](https://github.com/hasseily/appletini-one/tree/c5044416fb1bf4543157f64cbb4114e4480094c0)

| Resource | SHA-256 |
| --- | --- |
| Appletini_C700.rom | d8df8553530dd984a0452d708d8971f450c323fe83a240876ec7ef9b03b707de |
| Appletini_C800.rom | 3410c0649b12d15f4d82e4d66e9fd063b179e9822c4f2a1358410097c45d9f54 |

## Running DOOM GS

Use the enhanced Apple IIe, an AppleMouse II in slot 2, a Phasor in slot 4 and Appletini ONE in slot 7. Supply the native 65C02 DOOM.hdv. The default IIe extended 80-column configuration gains 8 MB of banked auxiliary RAM from Appletini. An explicitly selected auxiliary RamWorks card supplies its configured size.

```bat
AppleWin-x64.exe -model apple2ee -s2 mouse -s4 phasor -s7 appletini -s7h1 DOOM.hdv
```

The display reads Super Hi-Res pixels, scanline controls and palettes from base auxiliary memory while the CPU selects other banks. SmartPort controller status/control selector $80 supplies the AMEM copy/fill API.
