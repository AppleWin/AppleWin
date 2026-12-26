/*
AppleWin : An Apple //e emulator for Windows

Copyright (C) 1994-1996, Michael O'Brien
Copyright (C) 1999-2001, Oliver Schmidt
Copyright (C) 2002-2005, Tom Charlesworth
Copyright (C) 2006-2010, Tom Charlesworth, Michael Pohoreski

AppleWin is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

AppleWin is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with AppleWin; if not, write to the Free Software
Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*/

/* Description: 6502/65C02 emulation
 *
 * Author: Various
 */

// TO DO:
// . All these CPP macros need to be converted to inline funcs

// TeaRex's Note about illegal opcodes:
// ------------------------------------
// . I've followed the names and descriptions given in
// . "Extra Instructions Of The 65XX Series CPU"
// . by Adam Vardy, dated Sept 27, 1996.
// . The exception is, what he calls "SKB" and "SKW" I call "NOP",
// . for consistency's sake. Several other naming conventions exist.
// . Of course, only the 6502 has illegal opcodes, the 65C02 doesn't.
// . Thus they're not emulated in Enhanced //e mode. Games relying on them
// . don't run on a real Enhanced //e either. The old mixture of 65C02
// . emulation and skipping the right number of bytes for illegal 6502
// . opcodes, while working surprisingly well in practice, was IMHO
// . ill-founded in theory and has thus been removed.


// Note about bSlowerOnPagecross:
// -------------------
// . This is used to determine if a cycle needs to be added for a page-crossing.
//
// Modes that are affected:
// . ABS,X; ABS,Y; (IND),Y
//
// The following opcodes (when indexed) add a cycle if page is crossed:
// . ADC, AND, Bxx, CMP, EOR, LDA, LDX, LDY, ORA, SBC
// . NB. Those opcode that DO NOT write to memory.
// . 65C02: JMP (ABS-INDIRECT): 65C02 fixes JMP ($xxFF) bug but needs extra cycle in that case
// . 65C02: JMP (ABS-INDIRECT,X): Probably. Currently unimplemented.
//
// The following opcodes (when indexed)	 DO NOT add a cycle if page is crossed:
// . ASL, DEC, INC, LSR, ROL, ROR, STA, STX, STY
// . NB. Those opcode that DO write to memory.
//
// What about these:
// . 65C02: STZ?, TRB?, TSB?
// . Answer: TRB & TSB don't have affected addressing modes
// .         STZ probably doesn't add a cycle since otherwise it would be slower than STA which doesn't make sense.
//
// NB. 'Zero-page indexed' opcodes wrap back to zero-page.
// .   The same goes for all the zero-page indirect modes.
//
// NB2. bSlowerOnPagecross can't be used for r/w detection, as these
// .    opcodes don't init this flag:
// . $EC CPX ABS (since there's no addressing mode of CPY which has variable cycle number)
// . $CC CPY ABS (same)
//
// 65C02 info:
// .  Read-modify-write instructions abs indexed in same page take 6 cycles (cf. 7 cycles for 6502)
// .  ASL, DEC, INC, LSR, ROL, ROR
// .  This should work now (but makes bSlowerOnPagecross even less useful for r/w detection)
//
// . Thanks to Scott Hemphill for the verified CMOS ADC and SBC algorithm! You rock.
// . And thanks to the VICE team for the NMOS ADC and SBC algorithms as well as the
// . algorithms for those illops which involve ADC or SBC. You rock too.


#include "StdAfx.h"

#include "CPU.h"
#include <chrono>
#include "Core.h"
#include "CardManager.h"
#include "Memory.h"
#ifdef USE_SPEECH_API
#include "Speech.h"
#endif
#include "SynchronousEventManager.h"
#include "NTSC.h"
#include "Log.h"

#include "z80emu.h"
#include "Z80VICE/z80.h"
#include "Z80VICE/z80mem.h"

#include "YamlHelper.h"

#define LOG_IRQ_TAKEN_AND_RTI 0

#define	 SHORTOPCODES  22
#define	 BENCHOPCODES  33

// What is this 6502 code? Compressed 6502 code -- see: CpuSetupBenchmark()
static BYTE benchopcode[BENCHOPCODES] = {
	0x06,0x16,0x24,0x45,0x48,0x65,0x68,0x76,
	0x84,0x85,0x86,0x91,0x94,0xA4,0xA5,0xA6,
	0xB1,0xB4,0xC0,0xC4,0xC5,0xE6,
	0x19,0x6D,0x8D,0x99,0x9D,0xAD,0xB9,0xBD,
	0xDD,0xED,0xEE
};

regsrec regs;
unsigned __int64 g_nCumulativeCycles = 0;

static ULONG g_nCyclesExecuted;	// # of cycles executed up to last IO access
//static signed long g_uInternalExecutedCycles;

//

// Assume all interrupt sources assert until the device is told to stop:
// - eg by r/w to device's register or a machine reset

static bool g_bCritSectionValid = false;	// Deleting CritialSection when not valid causes crash on Win98
static CRITICAL_SECTION g_CriticalSection;	// To guard /g_bmIRQ/ & /g_bmNMI/
static volatile UINT32 g_bmIRQ = 0;
static volatile UINT32 g_bmNMI = 0;
static volatile bool g_bNmiFlank = false; // Positive going flank on NMI line

static bool g_irqDefer1Opcode = false;
static bool g_interruptInLastExecutionBatch = false;	// Last batch of executed cycles included an interrupt (IRQ/NMI)

// NB. No need to save to save-state, as IRQ() follows CheckSynchronousInterruptSources(), and IRQ() always sets it to false.
static bool g_irqOnLastOpcodeCycle = false;

//

static eCpuType g_MainCPU = CPU_65C02;
static eCpuType g_ActiveCPU = CPU_65C02;

eCpuType GetMainCpu()
{
	return g_MainCPU;
}

void SetMainCpu(eCpuType cpu)
{
	_ASSERT(cpu != CPU_Z80);
	if (cpu == CPU_Z80)
		return;

	g_MainCPU = cpu;
}

static bool IsCpu65C02(eApple2Type apple2Type)
{
	// NB. All Pravets clones are 6502 (GH#307)
	return (apple2Type == A2TYPE_APPLE2EENHANCED) || (apple2Type == A2TYPE_TK30002E) || (apple2Type & A2TYPE_APPLE2C); 
}

eCpuType ProbeMainCpuDefault(eApple2Type apple2Type)
{
	return IsCpu65C02(apple2Type) ? CPU_65C02 : CPU_6502;
}

void SetMainCpuDefault(eApple2Type apple2Type)
{
	SetMainCpu( ProbeMainCpuDefault(apple2Type) );
}

eCpuType GetActiveCpu()
{
	return g_ActiveCPU;
}

void SetActiveCpu(eCpuType cpu)
{
	g_ActiveCPU = cpu;
}

bool IsIrqAsserted()
{
	return (g_bmIRQ != 0);
}

bool Is6502InterruptEnabled()
{
	return !(regs.ps & AF_INTERRUPT);
}

void ResetCyclesExecutedForDebugger()
{
	g_nCyclesExecuted = 0;
}

bool IsInterruptInLastExecution()
{
	return g_interruptInLastExecutionBatch;
}

void SetIrqOnLastOpcodeCycle()
{
	if (!(regs.ps & AF_INTERRUPT))
		g_irqOnLastOpcodeCycle = true;
}

//

#include "CPU/cpu_general.inl"
#include "CPU/cpu_instructions.inl"

/****************************************************************************
*
*  OPCODE TABLE
*
***/

#ifdef _DEBUG
static unsigned __int64 g_nCycleIrqStart;
static unsigned __int64 g_nCycleIrqEnd;
static UINT g_nCycleIrqTime;

static UINT g_nIdx = 0;
static const UINT BUFFER_SIZE = 4096;	// 80 secs
static UINT g_nBuffer[BUFFER_SIZE];
static UINT g_nMean = 0;
static UINT g_nMin = 0xFFFFFFFF;
static UINT g_nMax = 0;
#endif

static __forceinline void DoIrqProfiling(uint32_t uCycles)
{
#ifdef _DEBUG
	if(regs.ps & AF_INTERRUPT)
		return;		// Still in Apple's ROM

#if LOG_IRQ_TAKEN_AND_RTI
	LogOutput("ISR-end\n\n");
#endif

	g_nCycleIrqEnd = g_nCumulativeCycles + uCycles;
	g_nCycleIrqTime = (UINT) (g_nCycleIrqEnd - g_nCycleIrqStart);

	if(g_nCycleIrqTime > g_nMax) g_nMax = g_nCycleIrqTime;
	if(g_nCycleIrqTime < g_nMin) g_nMin = g_nCycleIrqTime;

	if(g_nIdx == BUFFER_SIZE)
		return;

	g_nBuffer[g_nIdx] = g_nCycleIrqTime;
	g_nIdx++;

	if(g_nIdx == BUFFER_SIZE)
	{
		UINT nTotal = 0;
		for(UINT i=0; i<BUFFER_SIZE; i++)
			nTotal += g_nBuffer[i];

		g_nMean = nTotal / BUFFER_SIZE;
	}
#endif
}

//===========================================================================

#ifdef USE_SPEECH_API

const USHORT COUT1 = 0xFDF0;			// GH#934 - ProDOS: COUT1 better than using COUT/$FDED
const USHORT BASICOUT = 0xC307;			// GH#934 - 80COL: use BASICOUT

const UINT OUTPUT_BUFFER_SIZE = 256;
char g_OutputBuffer[OUTPUT_BUFFER_SIZE+1+1];	// +1 for EOL, +1 for NULL
UINT OutputBufferIdx = 0;
bool bEscMode = false;

void CaptureCOUT()
{
	const char ch = regs.a & 0x7f;

	if (ch == 0x07)			// Bell
	{
		// Ignore
	}
	else if (ch == 0x08)	// Backspace
	{
		if (OutputBufferIdx)
			OutputBufferIdx--;
	}
	else if (ch == 0x0A)	// LF
	{
		// Ignore
	}
	else if (ch == 0x0D)	// CR
	{
		if (bEscMode)
		{
			bEscMode = false;
		}
		else if (OutputBufferIdx)
		{
			g_OutputBuffer[OutputBufferIdx] = 0;
			g_Speech.Speak(g_OutputBuffer);

#ifdef _DEBUG
			g_OutputBuffer[OutputBufferIdx] = '\n';
			g_OutputBuffer[OutputBufferIdx+1] = 0;
			OutputDebugString(g_OutputBuffer);
#endif

			OutputBufferIdx = 0;
		}
	}
	else if (ch == 0x1B)	// Escape
	{
		bEscMode = !bEscMode;		// Toggle mode
	}
	else if (ch >= ' ' && ch <= '~')
	{
		if (OutputBufferIdx < OUTPUT_BUFFER_SIZE && !bEscMode)
			g_OutputBuffer[OutputBufferIdx++] = ch;
	}
}

#endif

//===========================================================================

//#define DBG_HDD_ENTRYPOINT
#if defined(_DEBUG) && defined(DBG_HDD_ENTRYPOINT)
// Output a debug msg whenever the HDD f/w is called or jump to.
static void DebugHddEntrypoint(const USHORT PC)
{
	static bool bOldPCAtC7xx = false;
	static WORD OldPC = 0;
	static UINT Count = 0;

	if ((PC >> 8) == 0xC7)
	{
		if (!bOldPCAtC7xx /*&& PC != 0xc70a*/)
		{
			Count++;
			LogOutput("HDD Entrypoint: $%04X\n", PC);
		}

		bOldPCAtC7xx = true;
	}
	else
	{
		bOldPCAtC7xx = false;
	}
	OldPC = PC;
}
#endif

static __forceinline void Fetch(BYTE& iOpcode, ULONG uExecutedCycles)
{
	const USHORT PC = regs.pc;

#if defined(_DEBUG) && defined(DBG_HDD_ENTRYPOINT)
	DebugHddEntrypoint(PC);
#endif

	iOpcode = ((PC & 0xF000) == 0xC000)
	    ? IORead[(PC>>4) & 0xFF](PC,PC,0,0,uExecutedCycles)	// Fetch opcode from I/O memory, but params are still from mem[]
		: *(mem+PC);

#ifdef USE_SPEECH_API
	if ((PC == COUT1 || PC == BASICOUT) && g_Speech.IsEnabled() && !g_bFullSpeed)
		CaptureCOUT();
#endif

	regs.pc++;
}

static __forceinline void Fetch_alt(BYTE& iOpcode, ULONG uExecutedCycles)
{
	const USHORT PC = regs.pc;

#if defined(_DEBUG) && defined(DBG_HDD_ENTRYPOINT)
	DebugHddEntrypoint(PC);
#endif

	iOpcode = _READ_ALT(regs.pc);

#ifdef USE_SPEECH_API
	if ((PC == COUT1 || PC == BASICOUT) && g_Speech.IsEnabled() && !g_bFullSpeed)
		CaptureCOUT();
#endif

	regs.pc++;
}

//#define ENABLE_NMI_SUPPORT	// Not used - so don't enable
static __forceinline bool NMI(ULONG& uExecutedCycles, bool& flagc, bool& flagn, bool& flagv, bool& flagz)
{
#ifdef ENABLE_NMI_SUPPORT
	if (!g_bNmiFlank)
		return false;

	// NMI signals are only serviced once
	g_bNmiFlank = false;
#ifdef _DEBUG
	g_nCycleIrqStart = g_nCumulativeCycles + uExecutedCycles;
#endif
	if (GetIsMemCacheValid())
	{
		_PUSH(regs.pc >> 8)
		_PUSH(regs.pc & 0xFF)
		EF_TO_AF
		_PUSH(regs.ps & ~AF_BREAK)
		regs.ps |= AF_INTERRUPT;
		if (GetMainCpu() == CPU_65C02)	// GH#1099
			regs.ps &= ~AF_DECIMAL;
		regs.pc = *(WORD*)(mem + _6502_NMI_VECTOR);
	}
	else
	{
		_PUSH_ALT(regs.pc >> 8)
		_PUSH_ALT(regs.pc & 0xFF)
		EF_TO_AF
		_PUSH_ALT(regs.ps & ~AF_BREAK)
		regs.ps |= AF_INTERRUPT;
		if (GetMainCpu() == CPU_65C02)	// GH#1099
			regs.ps &= ~AF_DECIMAL;
		regs.pc = READ_WORD_ALT(_6502_NMI_VECTOR);
	}
	UINT uExtraCycles = 0;	// Needed for CYC(a) macro
	CYC(7);
	g_interruptInLastExecutionBatch = true;
	return true;
#else
	return false;
#endif
}

static __forceinline void CheckSynchronousInterruptSources(UINT cycles, ULONG uExecutedCycles)
{
	g_SynchronousEventMgr.Update(cycles, uExecutedCycles);
}

static __forceinline bool IRQ(ULONG& uExecutedCycles, bool& flagc, bool& flagn, bool& flagv, bool& flagz)
{
	bool irqTaken = false;

	if (g_bmIRQ && !(regs.ps & AF_INTERRUPT))
	{
		// if interrupt (eg. from 6522) occurs on opcode's last cycle, then defer IRQ by 1 opcode
		if (g_irqOnLastOpcodeCycle && !g_irqDefer1Opcode)
		{
			g_irqOnLastOpcodeCycle = false;
			g_irqDefer1Opcode = true;	// if INT occurs again on next opcode, then do NOT defer
			return false;
		}

		g_irqDefer1Opcode = false;

		// IRQ signals are deasserted when a specific r/w operation is done on device
#ifdef _DEBUG
		g_nCycleIrqStart = g_nCumulativeCycles + uExecutedCycles;
#endif
		if (GetIsMemCacheValid())
		{
			_PUSH(regs.pc >> 8)
			_PUSH(regs.pc & 0xFF)
			EF_TO_AF;
			_PUSH(regs.ps & ~AF_BREAK)
			regs.ps |= AF_INTERRUPT;
			if (GetMainCpu() == CPU_65C02)	// GH#1099
				regs.ps &= ~AF_DECIMAL;
			regs.pc = *(WORD*)(mem + _6502_INTERRUPT_VECTOR);
		}
		else
		{
			_PUSH_ALT(regs.pc >> 8)
			_PUSH_ALT(regs.pc & 0xFF)
			EF_TO_AF;
			_PUSH_ALT(regs.ps & ~AF_BREAK)
			regs.ps |= AF_INTERRUPT;
			if (GetMainCpu() == CPU_65C02)	// GH#1099
				regs.ps &= ~AF_DECIMAL;
			regs.pc = READ_WORD_ALT(_6502_INTERRUPT_VECTOR);
		}
		UINT uExtraCycles = 0;	// Needed for CYC(a) macro
		CYC(7);
#if defined(_DEBUG) && LOG_IRQ_TAKEN_AND_RTI
		std::string irq6522;
		GetCardMgr().GetMockingboardCardMgr().Get6522IrqDescription(irq6522);
		const char* pSrc =	(g_bmIRQ & 1) ? irq6522.c_str() :
							(g_bmIRQ & 2) ? "SPEECH" :
							(g_bmIRQ & 4) ? "SSC" :
							(g_bmIRQ & 8) ? "MOUSE" : "UNKNOWN";
		LogOutput("IRQ (%08X) (%s)\n", (UINT)g_nCycleIrqStart, pSrc);
#endif
		g_interruptInLastExecutionBatch = true;
		irqTaken = true;
	}

	g_irqOnLastOpcodeCycle = false;
	return irqTaken;
}

//===========================================================================

/*
The fundamental idea is to decouple CPU execution speed from the Apple II bus clock.
This is how the real Appletini accelerator works, as it doesn't control the bus.
The current Applewin acceleration accelerates the bus clock and makes everything faster.

The existing 6502 and 65C02 instruction implementations remain unchanged. What
changes is how much emulated time elapses when an instruction completes.

 * Fixed speeds - Each CPU cycle consumes a fraction of an Apple II bus cycle.
	At 33.3 MHz, for example, roughly 33 CPU cycles execute per bus cycle.
	A 32-bit fractional accumulator preserves the remainder between instructions.
 * TURBO - This models the actual FPGA accelerator's instruction-dependent performance. (see below)
 * Unlimited - This periodically measures how fast the host PC can execute the CPU
	emulation and adjusts the acceleration accordingly.

Video, timers, audio etc... run at bus speeds.
So a fast CPU can run many instructions in between video scanner updates.

AppletiniTurboFetch()'s ticks[] table is for TURBO mode. That mode does away with the
cycle exactness of each 6502 instruction and tries to run each instruction as quickly
as possible. I need to "emulate" what it does, so that users can get a feel for what
the real card's TURBO does to their programs. The ticks table estimates the number of
FPGA clock ticks required to execute each opcode under favorable cache conditions.

There is also a small simulation of the instruction fetch cache, with 64 four-byte
entries. A cache miss adds three ticks, as does fetching from a region where prefetch
is unavailable. Taken branches incur an additional tick.

This explains why TURBO cannot be accurately represented by a single MHz setting.
The effective speed depends on the instruction mix. The model is an approximation
calibrated against FPGA simulation results for two different CPU benchmarks.
*/

// CPU instructions consume fractional Apple II bus cycles under acceleration.
// All I/O handlers, the scanner, 6522 (VIA) timers and audio continue to use bus cycles.
static UINT g_appletiniTargetHz = 0;
static uint32_t g_appletiniBusStep = 0; // 32-bit fraction; zero means one whole cycle
static uint32_t g_appletiniBusFraction = 0;
// Appletini firmware enables this native-speed window for a Mockingboard or
// Phasor slot. Each completed slot access restarts the window.
static constexpr UINT kAppletiniSoundSlotCycles = 512;
static UINT g_appletiniSlotSlowCycles = 0;
static bool g_appletiniSoundSlotAccess = false;
static UINT g_appletiniBusAccesses = 0;
static double g_appletiniBaseHz = 0;
static double g_appletiniAdaptiveHz = 33333333.0;
static double g_appletiniSampleSeconds = 0;
static uint32_t g_appletiniSampleCycles = 0;
static uint32_t g_appletiniSampleNativeCycles = 0;

// Instruction timing tags for the FPGA's 64 four-byte cache words.
static WORD g_appletiniTurboTags[64] = {};
static UINT g_appletiniTurboTicks = 0;

// Approximate F1.3.11 TURBO execution in 133 1/3 MHz fabric clocks.
// A prefetched opcode takes one clock. Most immediate operands fuse with
// the fetch. ADC/SBC take a second clock. A cached data access takes two
// clocks, and an indirect address needs two additional pointer reads.
static void AppletiniTurboFetch(WORD pc, BYTE opcode)
{
	static constexpr BYTE ticks[256] = {
		13,  7,  1,  1,  5,  3,  5,  1,  3,  1,  1,  1,  7,  3,  7,  1, // 00-0F
		 1,  7,  7,  1,  5,  3,  5,  1,  1,  3,  1,  1,  7,  3,  5,  1, // 10-1F
		10,  7,  1,  1,  3,  3,  5,  1,  3,  1,  1,  1,  3,  3,  7,  1, // 20-2F
		 1,  7,  7,  1,  3,  3,  5,  1,  1,  3,  1,  1,  3,  3,  5,  1, // 30-3F
		 9,  7,  1,  1,  3,  3,  5,  1,  3,  1,  1,  1,  3,  3,  7,  1, // 40-4F
		 1,  7,  7,  1,  3,  3,  5,  1,  1,  3,  3,  1,  3,  3,  5,  1, // 50-5F
		 6,  7,  1,  1,  3,  3,  5,  1,  3,  2,  1,  1,  8,  3,  7,  1, // 60-6F
		 1,  7,  7,  1,  3,  3,  5,  1,  1,  3,  3,  1,  8,  3,  5,  1, // 70-7F
		 1,  7,  1,  1,  3,  3,  3,  1,  1,  1,  1,  1,  3,  3,  3,  1, // 80-8F
		 1,  7,  7,  1,  3,  3,  3,  1,  1,  3,  1,  1,  3,  3,  3,  1, // 90-9F
		 1,  7,  1,  1,  3,  3,  3,  1,  1,  1,  1,  1,  3,  3,  3,  1, // A0-AF
		 1,  7,  7,  1,  3,  3,  3,  1,  1,  3,  1,  1,  3,  3,  3,  1, // B0-BF
		 1,  7,  1,  1,  3,  3,  5,  1,  1,  1,  1,  1,  3,  3,  7,  1, // C0-CF
		 1,  7,  7,  1,  3,  3,  5,  1,  1,  3,  3,  1,  3,  3,  5,  1, // D0-DF
		 1,  7,  1,  1,  3,  3,  5,  1,  1,  2,  1,  1,  3,  3,  7,  1, // E0-EF
		 1,  7,  7,  1,  3,  3,  5,  1,  1,  3,  3,  1,  3,  3,  5,  1, // F0-FF
	};
	g_appletiniTurboTicks = ticks[opcode];
	// Code in zero page, the stack or the I/O region cannot use prefetch.
	if (pc < 0x200 || (pc & 0xf000) == 0xc000)
	{
		g_appletiniTurboTicks += 3;
		return;
	}
	const WORD tag = (pc >> 2) + 1; // zero marks an empty set
	const UINT set = ((pc >> 2) ^ (pc >> 8) ^ ((pc >> 14) << 1)) & 63;
	// A cold fetch takes four fabric clocks from capture to retirement.
	if (g_appletiniTurboTags[set] != tag)
	{
		g_appletiniTurboTags[set] = tag;
		g_appletiniTurboTicks += 3;
	}
}

static void UpdateAppletiniBusStep()
{
	double cpuHz = g_appletiniTargetHz;
	if (g_appletiniTargetHz == kAppletiniTurbo)
		cpuHz = 400e6 / 3;
	else if (g_appletiniTargetHz == UINT_MAX)
		cpuHz = g_appletiniAdaptiveHz;
	g_appletiniBusStep = cpuHz > g_appletiniBaseHz
		? static_cast<uint32_t>((4294967296.0 * g_appletiniBaseHz) / cpuHz) : 0;
}

void CpuSetAppletiniClock(UINT targetHz)
{
	if (g_appletiniTargetHz == kAppletiniTurbo && targetHz != kAppletiniTurbo)
		memset(g_appletiniTurboTags, 0, sizeof(g_appletiniTurboTags));
	g_appletiniTargetHz = targetHz;
	g_appletiniBaseHz = Get6502BaseClock();
	g_appletiniSampleSeconds = 0;
	g_appletiniSampleCycles = 0;
	g_appletiniSampleNativeCycles = 0;
	UpdateAppletiniBusStep();
}

void CpuAccessAppletiniSoundSlot()
{
	if (g_appletiniBusStep && GetActiveCpu() != CPU_Z80)
		g_appletiniSoundSlotAccess = true;
}

// The slot 7 device-select registers use the motherboard bus, even when
// SmartPort ROM and FIFO transfers are served locally by the accelerator.
void CpuAccessAppletiniBus()
{
	if (g_appletiniBusStep && GetActiveCpu() != CPU_Z80)
		++g_appletiniBusAccesses;
}

// 6522 (VIA) accesses can sample partway through an instruction. Split the TURBO
// fabric time proportionally across the CPU cycles that run at full speed.
static uint64_t AppletiniElapsedPhase(UINT cpuCycles, UINT elapsedCycles, UINT nativeCycles, UINT ticks, uint32_t step)
{
	const UINT fastCycles = elapsedCycles - nativeCycles;
	uint64_t fastPhase = uint64_t(fastCycles) * step;
	if (fastCycles && ticks != cpuCycles)
	{
		fastPhase = uint64_t(ticks) * step;
		if (fastCycles != cpuCycles)
			fastPhase = fastPhase * fastCycles / cpuCycles;
	}
	return g_appletiniBusFraction + (uint64_t(nativeCycles) << 32) + fastPhase;
}

// Time of a 6522 (VIA) register access within the current instruction. This is a
// peek at the phase; the instruction loop advances it once on completion.
UINT CpuGetPeripheralCycleOffset(UINT cpuCycles, bool beforeLastCycle)
{
	const UINT elapsed = beforeLastCycle && cpuCycles ? cpuCycles - 1 : cpuCycles;
	if (!g_appletiniBusStep || GetActiveCpu() == CPU_Z80)
		return elapsed;
	const UINT nativeCycles = (std::min)(elapsed, g_appletiniSlotSlowCycles);
	const UINT ticks = g_appletiniTargetHz == kAppletiniTurbo ? g_appletiniTurboTicks : cpuCycles;
	return static_cast<UINT>(AppletiniElapsedPhase(cpuCycles, elapsed, nativeCycles, ticks, g_appletiniBusStep) >> 32);
}

static __forceinline ULONG AppletiniBusCycles(ULONG cpuCycles, uint32_t step, bool turbo, BYTE opcode)
{
	const UINT slowCycles = (std::min)(UINT(cpuCycles), g_appletiniSlotSlowCycles);
	const UINT nativeCycles = (std::min)(UINT(cpuCycles), slowCycles + g_appletiniBusAccesses);
	g_appletiniBusAccesses = 0;
	g_appletiniSlotSlowCycles = g_appletiniSoundSlotAccess
		? kAppletiniSoundSlotCycles : g_appletiniSlotSlowCycles - slowCycles;
	g_appletiniSoundSlotAccess = false;
	if (nativeCycles && g_appletiniTargetHz == UINT_MAX)
		g_appletiniSampleNativeCycles += nativeCycles;
	if (!step)
		return cpuCycles;
	const bool takenBranch = ((opcode & 0x1f) == 0x10 || opcode == 0x80) && cpuCycles >= 3;
	const UINT ticks = turbo ? g_appletiniTurboTicks + takenBranch : cpuCycles;
	const uint64_t elapsed = AppletiniElapsedPhase(cpuCycles, cpuCycles, nativeCycles, ticks, step);
	g_appletiniBusFraction = static_cast<uint32_t>(elapsed);
	return static_cast<ULONG>(elapsed >> 32);
}

// Sample batches, outside the instruction loop. Leave time for presentation
// and sound while keeping one second of bus time per second of host time.
static void CalibrateAppletiniClock(uint32_t busCycles, double seconds)
{
	g_appletiniSampleSeconds += seconds;
	g_appletiniSampleCycles += busCycles;
	if (g_appletiniSampleCycles < g_appletiniBaseHz / 10 || g_appletiniSampleSeconds <= 0)
		return;
	// Time spent running at the sound-slot rate represents one CPU cycle
	// per bus cycle. Treating it as accelerated work inflates the target
	// clock during playback and stalls the host when playback stops.
	const UINT nativeCycles = (std::min)(g_appletiniSampleCycles, g_appletiniSampleNativeCycles);
	const double fastBusCycles = g_appletiniSampleCycles - nativeCycles;
	const double cpuCycles = nativeCycles + fastBusCycles * (g_appletiniAdaptiveHz / g_appletiniBaseHz);
	const double cpuHz = cpuCycles / g_appletiniSampleSeconds;
	const double ratio = (std::max)(0.5, (std::min)(2.0, 0.80 * cpuHz / g_appletiniAdaptiveHz));
	g_appletiniAdaptiveHz = (std::max)(g_appletiniBaseHz, (std::min)(double(UINT_MAX - 1),
		g_appletiniAdaptiveHz * ratio));
	g_appletiniSampleCycles = 0;
	g_appletiniSampleNativeCycles = 0;
	g_appletiniSampleSeconds = 0;
	UpdateAppletiniBusStep();
}

//===========================================================================

#define HEATMAP_X(address)

// 6502 & no debugger
#define READ(addr) _READ_WITH_IO_F8xx(addr)
#define WRITE(value) _WRITE_WITH_IO_F8xx(value)

#include "CPU/cpu6502.h"  // MOS 6502

//-------

// 6502 & no debugger & alt read/write support
#define CPU_ALT
#define READ(addr) _READ_ALT(addr)
#define WRITE(value) _WRITE_ALT(value)

#define Cpu6502 Cpu6502_altRW
#define Fetch Fetch_alt
#include "CPU/cpu6502.h"  // MOS 6502
#undef Cpu6502
#undef Fetch

//-------

// 65C02 & no debugger
#define READ(addr) _READ(addr)
#define WRITE(value) _WRITE(value)

#include "CPU/cpu65C02.h" // WDC 65C02

//-------

// 65C02 & no debugger & alt read/write support
#define CPU_ALT
#define READ(addr) _READ_ALT(addr)
#define WRITE(value) _WRITE_ALT(value)

#define Cpu65C02 Cpu65C02_altRW
#define Fetch Fetch_alt
#include "CPU/cpu65C02.h" // WDC 65C02
#undef Cpu65C02
#undef Fetch

#undef HEATMAP_X

//-----------------

#define HEATMAP_X(address) Heatmap_X(address)
#include "CPU/cpu_heatmap.inl"

// 6502 & debugger
#define READ(addr) Heatmap_ReadByte_With_IO_F8xx(addr, uExecutedCycles)
#define WRITE(value) Heatmap_WriteByte_With_IO_F8xx(addr, value, uExecutedCycles);

#define Cpu6502 Cpu6502_debug
#include "CPU/cpu6502.h"  // MOS 6502
#undef Cpu6502

//-------

// 6502 & debugger & alt read/write support
#define CPU_ALT
#define READ(addr) _READ_ALT(addr)
#define WRITE(value) _WRITE_ALT(value)

#define Cpu6502 Cpu6502_debug_altRW
#define Fetch Fetch_alt
#include "CPU/cpu6502.h"  // MOS 6502
#undef Cpu6502
#undef Fetch

//-------

// 65C02 & debugger
#define READ(addr) Heatmap_ReadByte(addr, uExecutedCycles)
#define WRITE(value) Heatmap_WriteByte(addr, value, uExecutedCycles);

#define Cpu65C02 Cpu65C02_debug
#include "CPU/cpu65C02.h" // WDC 65C02
#undef Cpu65C02

//-------

// 65C02 & debugger & alt read/write support
#define CPU_ALT
#define READ(addr) _READ_ALT(addr)
#define WRITE(value) _WRITE_ALT(value)

#define Cpu65C02 Cpu65C02_debug_altRW
#define Fetch Fetch_alt
#include "CPU/cpu65C02.h" // WDC 65C02
#undef Cpu65C02
#undef Fetch

#undef HEATMAP_X

//===========================================================================

static uint32_t InternalCpuExecute(const uint32_t uTotalCycles, const bool bVideoUpdate)
{
	if (g_nAppMode == MODE_RUNNING || g_nAppMode == MODE_BENCHMARK)
	{
		if (!GetIsMemCacheValid())
		{
			_ASSERT(memshadow[0]);
			if (GetMainCpu() == CPU_6502)
				return Cpu6502_altRW(uTotalCycles, bVideoUpdate);		// Apple //e
			else
				return Cpu65C02_altRW(uTotalCycles, bVideoUpdate);		// Enhanced Apple //e
		}

		if (GetMainCpu() == CPU_6502)
			return Cpu6502(uTotalCycles, bVideoUpdate);		// Apple ][, ][+, //e, Clones
		else
			return Cpu65C02(uTotalCycles, bVideoUpdate);	// Enhanced Apple //e
	}
	else
	{
		_ASSERT(g_nAppMode == MODE_STEPPING || g_nAppMode == MODE_DEBUG);

		if (!GetIsMemCacheValid())
		{
			_ASSERT(memshadow[0]);
			if (GetMainCpu() == CPU_6502)
				return Cpu6502_debug_altRW(uTotalCycles, bVideoUpdate);		// Apple //e
			else
				return Cpu65C02_debug_altRW(uTotalCycles, bVideoUpdate);	// Enhanced Apple //e
		}

		if (GetMainCpu() == CPU_6502)
			return Cpu6502_debug(uTotalCycles, bVideoUpdate);	// Apple ][, ][+, //e, Clones
		else
			return Cpu65C02_debug(uTotalCycles, bVideoUpdate);	// Enhanced Apple //e
	}
}

//
// ----- ALL GLOBALLY ACCESSIBLE FUNCTIONS ARE BELOW THIS LINE -----
//

//===========================================================================

// Called by z80_RDMEM()
BYTE CpuRead(USHORT addr, ULONG uExecutedCycles)
{
	if (g_nAppMode == MODE_RUNNING)
	{
		return _READ_WITH_IO_F8xx(addr);	// Superset of _READ
	}

	return Heatmap_ReadByte_With_IO_F8xx(addr, uExecutedCycles);
}

// Called by z80_WRMEM()
void CpuWrite(USHORT addr, BYTE value, ULONG uExecutedCycles)
{
	if (g_nAppMode == MODE_RUNNING)
	{
		_WRITE_WITH_IO_F8xx(value);	// Superset of _WRITE
		return;
	}

	Heatmap_WriteByte_With_IO_F8xx(addr, value, uExecutedCycles);
}

//===========================================================================

// Description:
//	Call this when an IO-reg is accessed & accurate cycle info is needed
//  NB. Safe to call multiple times from the same IO function handler (as 'nExecutedCycles - g_nCyclesExecuted' will be zero the 2nd time)
// Pre:
//  nExecutedCycles = # of cycles executed by Cpu6502() or Cpu65C02() for this iteration of ContinueExecution()
// Post:
//	g_nCyclesExecuted
//	g_nCumulativeCycles
//
void CpuCalcCycles(const ULONG nExecutedCycles)
{
	// Calc # of cycles executed since this func was last called
	const ULONG nCycles = nExecutedCycles - g_nCyclesExecuted;
	_ASSERT( (LONG)nCycles >= 0 );
	g_nCumulativeCycles += nCycles;

	g_nCyclesExecuted = nExecutedCycles;
}

//===========================================================================

// Old method with g_uInternalExecutedCycles runs faster!
//        Old     vs    New
// - 68.0,69.0MHz vs  66.7, 67.2MHz  (with check for VBL IRQ every opcode)
// - 89.6,88.9MHz vs  87.2, 87.9MHz  (without check for VBL IRQ)
// -                  75.9, 78.5MHz  (with check for VBL IRQ every 128 cycles)
// -                 137.9,135.6MHz  (with check for VBL IRQ & MB_Update every 128 cycles)

#if 0	// TODO: Measure perf increase by using this new method
ULONG CpuGetCyclesThisVideoFrame(ULONG)	// Old func using g_uInternalExecutedCycles
{
	CpuCalcCycles(g_uInternalExecutedCycles);
	return g_dwCyclesThisFrame + g_nCyclesExecuted;
}
#else
ULONG CpuGetCyclesThisVideoFrame(const ULONG nExecutedCycles)
{
	CpuCalcCycles(nExecutedCycles);
	return g_dwCyclesThisFrame + g_nCyclesExecuted;
}
#endif

//===========================================================================

// uCycles:
//  =0  : Do single step
//  >0  : Do multi-opcode emulation
uint32_t CpuExecute(const uint32_t uCycles, const bool bVideoUpdate)
{
#ifdef LOG_PERF_TIMINGS
	extern UINT64 g_timeCpu;
	PerfMarker perfMarker(g_timeCpu);
#endif

	g_nCyclesExecuted =	0;
	g_interruptInLastExecutionBatch = false;

#ifdef _DEBUG
	GetCardMgr().GetMockingboardCardMgr().CheckCumulativeCycles();
#endif

	if (g_appletiniTargetHz && g_appletiniBaseHz != Get6502BaseClock())
		CpuSetAppletiniClock(g_appletiniTargetHz);
	const bool calibrate = g_appletiniTargetHz == UINT_MAX && uCycles && g_nAppMode == MODE_RUNNING;
	using Clock = std::chrono::steady_clock;
	const auto start = calibrate ? Clock::now() : Clock::time_point{};
	g_appletiniBusAccesses = 0;	// Discard accesses made by the debugger between CPU slices.

	const uint32_t uExecutedCycles = InternalCpuExecute(uCycles, bVideoUpdate);

	if (calibrate && g_appletiniTargetHz == UINT_MAX)
		CalibrateAppletiniClock(uExecutedCycles, std::chrono::duration<double>(Clock::now() - start).count());

	// Update 6522s (NB. Do this before updating g_nCumulativeCycles below)
	// . Ensures that 6522 regs are up-to-date for any potential save-state
	// . SyncEvent will trigger the 6522 TIMER1/2 underflow on the correct cycle
	GetCardMgr().GetMockingboardCardMgr().UpdateCycles(uExecutedCycles);

	const UINT nRemainingCycles = uExecutedCycles - g_nCyclesExecuted;
	g_nCumulativeCycles	+= nRemainingCycles;

	return uExecutedCycles;
}

//===========================================================================

// Called by:
// . CpuInitialize()
// . SY6522.Reset()
void CpuCreateCriticalSection()
{
	if (!g_bCritSectionValid)
	{
		InitializeCriticalSection(&g_CriticalSection);
		g_bCritSectionValid = true;
	}
}

//===========================================================================

// Called from RepeatInitialization():
// . MemInitialize() -> MemReset()
void CpuInitialize()
{
	regs.a = regs.x = regs.y = 0xFF;
	regs.sp = 0x01FF;

	CpuReset();

	CpuCreateCriticalSection();

	CpuIrqReset();
	CpuNmiReset();

	z80mem_initialize();
	z80_reset();
}

//===========================================================================

void CpuDestroy()
{
	if (g_bCritSectionValid)
	{
		DeleteCriticalSection(&g_CriticalSection);
		g_bCritSectionValid = false;
	}
}

//===========================================================================

void CpuReset()
{
	memset(g_appletiniTurboTags, 0, sizeof(g_appletiniTurboTags));
	g_appletiniSlotSlowCycles = 0;
	g_appletiniSoundSlotAccess = false;
	_ASSERT(mem != NULL);

	// 7 cycles
	regs.ps |= AF_INTERRUPT;
	if (GetMainCpu() == CPU_65C02)	// GH#1099
		regs.ps &= ~AF_DECIMAL;

	_ASSERT(memshadow[_6502_RESET_VECTOR >> 8] != NULL);
	regs.pc = ReadWordFromMemory(_6502_RESET_VECTOR);

	regs.sp = 0x0100 | ((regs.sp - 3) & 0xFF);

	regs.bJammed = 0;

	g_irqDefer1Opcode = false;

	SetActiveCpu(GetMainCpu());
	z80_reset();
}

//===========================================================================

void CpuSetupBenchmark()
{
	regs.a  = 0;
	regs.x  = 0;
	regs.y  = 0;
	regs.pc = 0x300;
	regs.sp = 0x1FF;

	// CREATE CODE SEGMENTS CONSISTING OF GROUPS OF COMMONLY-USED OPCODES
	{
		int addr   = 0x300;
		int opcode = 0;
		do
		{
			WriteByteToMemory(addr++, benchopcode[opcode]);
			WriteByteToMemory(addr++, benchopcode[opcode]);

			if (opcode >= SHORTOPCODES)
				WriteByteToMemory(addr++, 0);

			if ((++opcode >= BENCHOPCODES) || ((addr & 0x0F) >= 0x0B))
			{
				WriteByteToMemory(addr++, 0x4C);
				// split into 2 lines to avoid -Wunsequenced and undefined behaviour
				const BYTE value = (opcode >= BENCHOPCODES) ? 0x00 : ((addr >> 4)+1) << 4;
				WriteByteToMemory(addr++, value);
				WriteByteToMemory(addr++, 0x03);
				while (addr & 0x0F)
					++addr;
			}
		} while (opcode < BENCHOPCODES);
	}
}

//===========================================================================

void CpuIrqReset()
{
	_ASSERT(g_bCritSectionValid);
	if (g_bCritSectionValid) EnterCriticalSection(&g_CriticalSection);
	g_bmIRQ = 0;
	if (g_bCritSectionValid) LeaveCriticalSection(&g_CriticalSection);
}

void CpuIrqAssert(eIRQSRC Device)
{
	_ASSERT(g_bCritSectionValid);
	if (g_bCritSectionValid) EnterCriticalSection(&g_CriticalSection);
	g_bmIRQ |= 1<<Device;
	if (g_bCritSectionValid) LeaveCriticalSection(&g_CriticalSection);
}

void CpuIrqDeassert(eIRQSRC Device)
{
	_ASSERT(g_bCritSectionValid);
	if (g_bCritSectionValid) EnterCriticalSection(&g_CriticalSection);
	g_bmIRQ &= ~(1<<Device);
	if (g_bCritSectionValid) LeaveCriticalSection(&g_CriticalSection);
}

//===========================================================================

void CpuNmiReset()
{
	_ASSERT(g_bCritSectionValid);
	if (g_bCritSectionValid) EnterCriticalSection(&g_CriticalSection);
	g_bmNMI = 0;
	g_bNmiFlank = false;
	if (g_bCritSectionValid) LeaveCriticalSection(&g_CriticalSection);
}

void CpuNmiAssert(eIRQSRC Device)
{
	_ASSERT(g_bCritSectionValid);
	if (g_bCritSectionValid) EnterCriticalSection(&g_CriticalSection);
	if (g_bmNMI == 0) // NMI line is just becoming active
	    g_bNmiFlank = true;
	g_bmNMI |= 1<<Device;
	if (g_bCritSectionValid) LeaveCriticalSection(&g_CriticalSection);
}

void CpuNmiDeassert(eIRQSRC Device)
{
	_ASSERT(g_bCritSectionValid);
	if (g_bCritSectionValid) EnterCriticalSection(&g_CriticalSection);
	g_bmNMI &= ~(1<<Device);
	if (g_bCritSectionValid) LeaveCriticalSection(&g_CriticalSection);
}

//===========================================================================

#define SS_YAML_KEY_CPU_TYPE "Type"
#define SS_YAML_KEY_REGA "A"
#define SS_YAML_KEY_REGX "X"
#define SS_YAML_KEY_REGY "Y"
#define SS_YAML_KEY_REGP "P"
#define SS_YAML_KEY_REGS "S"
#define SS_YAML_KEY_REGPC "PC"
#define SS_YAML_KEY_CUMULATIVE_CYCLES "Cumulative Cycles"
#define SS_YAML_KEY_IRQ_DEFER_1_OPCODE "Defer IRQ By 1 Opcode"

#define SS_YAML_VALUE_6502 "6502"
#define SS_YAML_VALUE_65C02 "65C02"

static const std::string& CpuGetSnapshotStructName()
{
	static const std::string name("CPU");
	return name;
}

void CpuSaveSnapshot(YamlSaveHelper& yamlSaveHelper)
{
	regs.ps |= (AF_RESERVED | AF_BREAK);

	YamlSaveHelper::Label state(yamlSaveHelper, "%s:\n", CpuGetSnapshotStructName().c_str());	
	yamlSaveHelper.SaveString(SS_YAML_KEY_CPU_TYPE, GetMainCpu() == CPU_6502 ? SS_YAML_VALUE_6502 : SS_YAML_VALUE_65C02);
	yamlSaveHelper.SaveHexUint8(SS_YAML_KEY_REGA, regs.a);
	yamlSaveHelper.SaveHexUint8(SS_YAML_KEY_REGX, regs.x);
	yamlSaveHelper.SaveHexUint8(SS_YAML_KEY_REGY, regs.y);
	yamlSaveHelper.SaveHexUint8(SS_YAML_KEY_REGP, regs.ps);
	yamlSaveHelper.SaveHexUint8(SS_YAML_KEY_REGS, (BYTE) regs.sp);
	yamlSaveHelper.SaveHexUint16(SS_YAML_KEY_REGPC, regs.pc);
	yamlSaveHelper.SaveHexUint64(SS_YAML_KEY_CUMULATIVE_CYCLES, g_nCumulativeCycles);
	yamlSaveHelper.SaveBool(SS_YAML_KEY_IRQ_DEFER_1_OPCODE, g_irqDefer1Opcode);
}

void CpuLoadSnapshot(YamlLoadHelper& yamlLoadHelper, UINT version)
{
	if (!yamlLoadHelper.GetSubMap(CpuGetSnapshotStructName()))
		return;

	std::string cpuType = yamlLoadHelper.LoadString(SS_YAML_KEY_CPU_TYPE);
	eCpuType cpu;
	if (cpuType == SS_YAML_VALUE_6502) cpu = CPU_6502;
	else if (cpuType == SS_YAML_VALUE_65C02) cpu = CPU_65C02;
	else throw std::runtime_error("Load: Unknown main CPU type");
	SetMainCpu(cpu);

	regs.a  = (BYTE)     yamlLoadHelper.LoadUint(SS_YAML_KEY_REGA);
	regs.x  = (BYTE)     yamlLoadHelper.LoadUint(SS_YAML_KEY_REGX);
	regs.y  = (BYTE)     yamlLoadHelper.LoadUint(SS_YAML_KEY_REGY);
	regs.ps = (BYTE)     yamlLoadHelper.LoadUint(SS_YAML_KEY_REGP) | (AF_RESERVED | AF_BREAK);
	regs.sp = (USHORT) ((yamlLoadHelper.LoadUint(SS_YAML_KEY_REGS) & 0xff) | 0x100);
	regs.pc = (USHORT)   yamlLoadHelper.LoadUint(SS_YAML_KEY_REGPC);

	CpuIrqReset();
	CpuNmiReset();
	g_nCumulativeCycles = yamlLoadHelper.LoadUint64(SS_YAML_KEY_CUMULATIVE_CYCLES);

	if (version >= 5)
		g_irqDefer1Opcode = yamlLoadHelper.LoadBool(SS_YAML_KEY_IRQ_DEFER_1_OPCODE);

	memset(g_appletiniTurboTags, 0, sizeof(g_appletiniTurboTags));
	g_appletiniBusFraction = 0;
	g_appletiniSlotSlowCycles = 0;
	g_appletiniSoundSlotAccess = false;
	g_appletiniAdaptiveHz = 33333333.0;

	yamlLoadHelper.PopMap();
}

constexpr const char kAppletiniClockKey[] = "Appletini Clock";
constexpr const char kTurboFetchTagsKey[] = "TURBO Fetch Tags";
constexpr const char kBusPhaseKey[] = "Bus Phase";
constexpr const char kAdaptiveHzKey[] = "Adaptive Hz";
constexpr const char kSlowCyclesRemainingKey[] = "Slow Cycles Remaining";

void CpuAppletiniSaveSnapshot(YamlSaveHelper& yamlSaveHelper)
{
	YamlSaveHelper::Label clock(yamlSaveHelper, "%s:\n", kAppletiniClockKey);
	if (g_appletiniTargetHz == kAppletiniTurbo)
	{
		YamlSaveHelper::Label cache(yamlSaveHelper, "%s:\n", kTurboFetchTagsKey);
		yamlSaveHelper.SaveMemory(reinterpret_cast<BYTE*>(g_appletiniTurboTags), sizeof(g_appletiniTurboTags));
	}
	yamlSaveHelper.SaveUint(kBusPhaseKey, g_appletiniBusFraction);
	yamlSaveHelper.SaveUint(kAdaptiveHzKey, static_cast<UINT>(g_appletiniAdaptiveHz));
	yamlSaveHelper.SaveUint(kSlowCyclesRemainingKey, g_appletiniSlotSlowCycles);
}

void CpuAppletiniLoadSnapshot(YamlLoadHelper& yamlLoadHelper)
{
	if (yamlLoadHelper.GetSubMap(kAppletiniClockKey))
	{
		if (yamlLoadHelper.GetSubMap(kTurboFetchTagsKey))
		{
			yamlLoadHelper.LoadMemory(reinterpret_cast<BYTE*>(g_appletiniTurboTags), sizeof(g_appletiniTurboTags));
			yamlLoadHelper.PopMap();
		}
		g_appletiniBusFraction = yamlLoadHelper.LoadUint(kBusPhaseKey);
		g_appletiniAdaptiveHz = (std::max)(Get6502BaseClock(), double(yamlLoadHelper.LoadUint(kAdaptiveHzKey)));
		g_appletiniSlotSlowCycles = (std::min)(kAppletiniSoundSlotCycles, yamlLoadHelper.LoadUint(kSlowCyclesRemainingKey));
	}
	UpdateAppletiniBusStep();

	yamlLoadHelper.PopMap();
}
