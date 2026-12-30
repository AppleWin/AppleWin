/*
AppleWin : An Apple //e emulator for Windows

Advanced Logic Systems "The CP/M Card"

A 6 MHz Z80B with its own 64K of DRAM, the card CP/M Plus 3.01 for the
Apple II was sold with. Modelled from the card's schematic ("CP/M CARD" rev A,
05-04-83) and photos of a board; the MAME device, the photos, the schematic
and the disks are at https://github.com/mildstorm/TheCPMCard

. No firmware ROM: the 6502 loads the system from disk.
. Every write to $Cnxx toggles bus ownership (U22), from the 6502 or from the
  Z80 through DMA; the 6502 is held while the Z80 has the bus. AppleWin runs
  one CPU at a time (SetActiveCpu), as for the Z-80 SoftCard. On the card the
  Z80 only waits (/WAIT) when it reaches for Apple memory, so it could run on
  from its own RAM while the 6502 has the bus; CP/M Plus 3.01C never does
  (it gives the bus back from Apple memory, and the Z80 comes out of reset
  fetching Apple $9000), so not running it then changes nothing it can see.
. Bank latch (U27): D0 of every Z80 OUT, port not decoded. Bank 0 (reset):
  Z80 $0000-$EFFF is Apple memory through the U26 page PROM; bank 1: card
  DRAM. $F000-$FFFF is card DRAM in both. An IN returns D0 = Apple /IRQ, the
  rest pulled high.
. U26 (Raytheon R29623, 512 x 8, dumped): the PROM sees Z80 A15 inverted
  and its A8 (pin 19) is tied high, so only the upper half is used:
  Z80 $0000-$2FFF -> Apple $9000-$BFFF, $3000-$5FFF -> $D000-$FFFF,
  $6000-$6FFF -> $C000 (I/O), $7000-$EFFF -> $0000-$7FFF.
. Real-time clock: Apple PHI1 / 2^14 (U1, ~62.3 Hz) sets a tick; /INT is
  tick OR Apple /IRQ; the acknowledge clears the tick and puts $F7 on the
  bus (RST 30h in IM 0). The BIOS clock handler counts 60 ticks a second.
. Clock: 12 MHz / 2 = 6 MHz in bank 1, every opcode fetch half a T-state
  longer (U6); in bank 0 the divider only runs while PHI0 is high: 3 MHz.

The boot loader finds the card by writing $Cn00 for slots 7 down to 1, and so
does Microsoft's CP/M for the Z-80 SoftCard: the two cannot share a machine.
*/

#include "StdAfx.h"

#include "ALSCPMCard.h"
#include "CPU.h"
#include "Memory.h"
#include "YamlHelper.h"
#include "Z80VICE/z80.h"

ALSCPMCard* ALSCPMCard::s_card = NULL;

static const double kZ80ClockHz = 12000000.0 / 2.0;	// Y1 12 MHz, U22 divides by two
static const UINT kTickDivider = 1 << 14;			// U1 4020 Q14
static const BYTE kIntaVector = 0xF7;				// U13 pulls D3 low: RST 30h

// U26 R29623 dump, offsets $100-$1FF (CRC32 of the whole 512 bytes: 7B010A70).
// Indexed by (Z80 A15-A8) ^ $80; gives the Apple A15-A8.
static const BYTE kU26[0x100] =
{
	0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,
	0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F,
	0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F,
	0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F,
	0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F,
	0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F,
	0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x7B, 0x7C, 0x7D, 0x7E, 0x7F,
	0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F,
	0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F,
	0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF,
	0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF,
	0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
	0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xEB, 0xEC, 0xED, 0xEE, 0xEF,
	0xF0, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF,
	0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF,
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
};

ALSCPMCard::ALSCPMCard(UINT slot) :
	Card(CT_ALSCPM, slot),
	m_bank(0),
	m_tickAcked(0),
	m_now(0)
{
	memset(m_ram, 0, sizeof(m_ram));

	memcpy(m_prom, kU26, sizeof(m_prom));

	static Z80Board board;
	board.read = Z80Read;
	board.write = Z80Write;
	board.in = Z80In;
	board.out = Z80Out;
	board.intLine = Z80IntLine;
	board.intAck = Z80IntAck;
	board.halfSpeed = Z80HalfSpeed;
	board.m1Stretch = Z80M1Stretch;
	board.tStatesPer6502Cycle = kZ80ClockHz / CLK_6502_NTSC;

	s_card = this;
	Z80_SetBoard(&board);
}

ALSCPMCard::~ALSCPMCard()
{
	if (s_card == this)
	{
		s_card = NULL;
		Z80_SetBoard(NULL);	// back to the SoftCard's map for the shared Z80
	}
}

void ALSCPMCard::Reset(const bool powerCycle)
{
	// Apple /RESET resets the Z80 (CpuReset) and clears U22 and the bank
	// latch; the DRAM keeps its contents unless the power went.
	m_bank = 0;
	m_tickAcked = g_nCumulativeCycles / kTickDivider;
	if (powerCycle)
		memset(m_ram, 0, sizeof(m_ram));
}

void ALSCPMCard::InitializeIO(LPBYTE pCxRomPeripheral)
{
	// No ROM: $Cnxx reads float.
	memset(pCxRomPeripheral + (m_slot << 8), 0xFF, APPLE_SLOT_SIZE);
	RegisterIoHandler(m_slot, IO_Null, IO_Null, IO_Null, &ALSCPMCard::IOWrite, this, NULL);
}

BYTE __stdcall ALSCPMCard::IOWrite(WORD pc, WORD addr, BYTE bWrite, BYTE value, ULONG nExecutedCycles)
{
	const UINT slot = (addr >> 8) & 0x7;

	// Any write to $Cnxx: U22 toggles, the 6502 or the Z80 gets the bus.
	if ((addr & 0xFF00) == (0xC000 + (slot << 8)))
		SetActiveCpu(GetActiveCpu() == CPU_Z80 ? GetMainCpu() : CPU_Z80);

	return IO_Null(pc, addr, bWrite, value, nExecutedCycles);
}

//===========================================================================

BYTE ALSCPMCard::Z80Read(WORD addr, ULONG cycles)
{
	ALSCPMCard& card = *s_card;
	if (card.IsLocal(addr))
		return card.m_ram[addr];

	const WORD apple = card.ToApple(addr);
	if ((apple & 0xF000) == 0xC000)
		return IORead[(apple >> 4) & 0xFF](regs.pc, apple, 0, 0, cycles);
	return CpuRead(apple, cycles);
}

void ALSCPMCard::Z80Write(WORD addr, BYTE value, ULONG cycles)
{
	ALSCPMCard& card = *s_card;
	if (card.IsLocal(addr))
	{
		card.m_ram[addr] = value;
		return;
	}

	// A write to this card's own $Cnxx is decoded by the Apple as /IOSEL and
	// comes back as IOWrite, which hands the bus back.
	CpuWrite(card.ToApple(addr), value, cycles);
}

BYTE ALSCPMCard::Z80In(WORD port)
{
	// Any port: U13 puts Apple /IRQ on D0, RP3 pulls the rest high.
	return IsIrqAsserted() ? 0xFE : 0xFF;
}

void ALSCPMCard::Z80Out(WORD port, BYTE value)
{
	// Any port: U27 latches D0.
	s_card->m_bank = value & 0x01;
}

bool ALSCPMCard::Z80IntLine(ULONG cycles)
{
	ALSCPMCard& card = *s_card;
	card.m_now = g_nCumulativeCycles + cycles;
	// U27 is set on each rising edge of U1's Q14 and cleared by the acknowledge.
	const bool tick = card.m_now / kTickDivider > card.m_tickAcked;
	return tick || IsIrqAsserted();
}

BYTE ALSCPMCard::Z80IntAck()
{
	ALSCPMCard& card = *s_card;
	card.m_tickAcked = card.m_now / kTickDivider;
	return kIntaVector;
}

bool ALSCPMCard::Z80HalfSpeed()
{
	return s_card->m_bank == 0;
}

bool ALSCPMCard::Z80M1Stretch()
{
	return s_card->m_bank != 0;
}

//===========================================================================

#define SS_YAML_KEY_ACTIVE "Active"
#define SS_YAML_KEY_BANK "Bank"
#define SS_YAML_KEY_TICK_ACKED "Tick Acknowledged"
#define SS_YAML_KEY_REGISTERS "Z80"
#define SS_YAML_KEY_MEMORY "Memory"

const std::string& ALSCPMCard::GetSnapshotCardName()
{
	static const std::string name("ALS CP/M Card");
	return name;
}

void ALSCPMCard::SaveSnapshot(YamlSaveHelper& yamlSaveHelper)
{
	YamlSaveHelper::Slot slot(yamlSaveHelper, GetSnapshotCardName(), m_slot, 1);
	YamlSaveHelper::Label state(yamlSaveHelper, "%s:\n", SS_YAML_KEY_STATE);

	yamlSaveHelper.Save("%s: %d\n", SS_YAML_KEY_ACTIVE, GetActiveCpu() == CPU_Z80 ? 1 : 0);
	yamlSaveHelper.SaveHexUint8(SS_YAML_KEY_BANK, m_bank);
	yamlSaveHelper.SaveHexUint64(SS_YAML_KEY_TICK_ACKED, m_tickAcked);
	{
		YamlSaveHelper::Label regs(yamlSaveHelper, "%s:\n", SS_YAML_KEY_REGISTERS);
		Z80_SaveRegisters(yamlSaveHelper);
	}
	{
		YamlSaveHelper::Label mem(yamlSaveHelper, "%s:\n", SS_YAML_KEY_MEMORY);
		yamlSaveHelper.SaveMemory(m_ram, sizeof(m_ram));
	}
}

bool ALSCPMCard::LoadSnapshot(YamlLoadHelper& yamlLoadHelper, UINT version)
{
	if (version != 1)
		Card::ThrowErrorInvalidVersion(CT_ALSCPM, version);

	m_bank = yamlLoadHelper.LoadUint(SS_YAML_KEY_BANK) & 0x01;
	m_tickAcked = yamlLoadHelper.LoadUint64(SS_YAML_KEY_TICK_ACKED);

	if (!yamlLoadHelper.GetSubMap(SS_YAML_KEY_REGISTERS))
		throw std::runtime_error("Card: Expected key: " SS_YAML_KEY_REGISTERS);
	Z80_LoadRegisters(yamlLoadHelper);
	yamlLoadHelper.PopMap();

	if (!yamlLoadHelper.GetSubMap(SS_YAML_KEY_MEMORY))
		throw std::runtime_error("Card: Expected key: " SS_YAML_KEY_MEMORY);
	yamlLoadHelper.LoadMemory(m_ram, sizeof(m_ram));
	yamlLoadHelper.PopMap();

	if (yamlLoadHelper.LoadUint(SS_YAML_KEY_ACTIVE))
		SetActiveCpu(CPU_Z80);

	return true;
}
