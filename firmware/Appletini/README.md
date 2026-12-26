# Appletini ONE slot 7 firmware

The two ROM resources contain the slot page at $C700 (256 bytes) and the expansion ROM at $C800 (2,048 bytes). SmartPort.asm is the corresponding F1.0.8 assembly, including its Apple SSC and a2retronet attribution. The firmware project supplies the assembler and original sources. [Appletini ONE F1.0.8](https://github.com/hasseily/appletini-one/tree/c5044416fb1bf4543157f64cbb4114e4480094c0)

| Resource | SHA-256 |
| --- | --- |
| Appletini_C700.rom | d8df8553530dd984a0452d708d8971f450c323fe83a240876ec7ef9b03b707de |
| Appletini_C800.rom | 3410c0649b12d15f4d82e4d66e9fd063b179e9822c4f2a1358410097c45d9f54 |

The emulator ports the Appletini video and SmartPort implementations from GSSquared. The source files identify their upstream revisions. The [GPLv3 terms](../../assets/licenses/GPL-3.0.txt) cover the ported code, and the [Terminus font license](../../assets/licenses/Terminus-OFL.txt) covers the linear text glyphs.
