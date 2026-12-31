#pragma once

#include "Common.h"
#include <climits>

struct regsrec
{
  BYTE a;   // accumulator
  BYTE x;   // index X
  BYTE y;   // index Y
  BYTE ps;  // processor status
  WORD pc;  // program counter
  WORD sp;  // stack pointer
  BYTE bJammed; // CPU has crashed (NMOS 6502 only)
};

// 6502 Processor Status flags
enum psflag : BYTE
{
	AF_SIGN         = 1 << 7,
	AF_OVERFLOW     = 1 << 6,
	AF_RESERVED     = 1 << 5,
	AF_BREAK        = 1 << 4,
	AF_DECIMAL      = 1 << 3,
	AF_INTERRUPT    = 1 << 2,
	AF_ZERO         = 1 << 1,
	AF_CARRY        = 1 << 0,
};

extern regsrec    regs;
extern unsigned __int64 g_nCumulativeCycles;

void    CpuDestroy();
void    CpuCalcCycles(ULONG nExecutedCycles);
uint32_t   CpuExecute(const uint32_t uCycles, const bool bVideoUpdate);
ULONG   CpuGetCyclesThisVideoFrame(ULONG nExecutedCycles);
void    CpuCreateCriticalSection();
void    CpuInitialize();
void    CpuSetupBenchmark();
void	CpuIrqReset();
void	CpuIrqAssert(eIRQSRC Device);
void	CpuIrqDeassert(eIRQSRC Device);
void	CpuNmiReset();
void	CpuNmiAssert(eIRQSRC Device);
void	CpuNmiDeassert(eIRQSRC Device);
void    CpuReset();
// Persisted Appletini speed choices. Zero selects native, UINT_MAX selects Unlimited.
constexpr UINT kAppletiniTurbo = UINT_MAX - 1;
void CpuSetAppletiniClock(UINT targetHz);
void CpuAccessAppletiniSoundSlot();
void CpuAccessAppletiniBus();
UINT CpuGetPeripheralCycleOffset(UINT cpuCycles, bool beforeLastCycle = false);
void    CpuSaveSnapshot(class YamlSaveHelper& yamlSaveHelper);
void    CpuLoadSnapshot(class YamlLoadHelper& yamlLoadHelper, UINT version);
void CpuAppletiniSaveSnapshot(YamlSaveHelper& yamlSaveHelper);
void CpuAppletiniLoadSnapshot(YamlLoadHelper& yamlLoadHelper);

BYTE	CpuRead(USHORT addr, ULONG uExecutedCycles);
void	CpuWrite(USHORT addr, BYTE value, ULONG uExecutedCycles);

enum eCpuType {CPU_UNKNOWN=0, CPU_6502=1, CPU_65C02, CPU_Z80};	// Don't change! Persisted to Registry

eCpuType GetMainCpu();
void     SetMainCpu(eCpuType cpu);
eCpuType ProbeMainCpuDefault(eApple2Type apple2Type);
void     SetMainCpuDefault(eApple2Type apple2Type);
eCpuType GetActiveCpu();
void     SetActiveCpu(eCpuType cpu);

bool IsIrqAsserted();
bool Is6502InterruptEnabled();
void ResetCyclesExecutedForDebugger();
bool IsInterruptInLastExecution();
void SetIrqOnLastOpcodeCycle();
