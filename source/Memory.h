#pragma once

#include "Common.h"
#include "Card.h"
#include "MemoryDefs.h"

// Memory Flag
#define  MF_80STORE    0x00000001
#define  MF_ALTZP      0x00000002
#define  MF_AUXREAD    0x00000004	// RAMRD
#define  MF_AUXWRITE   0x00000008	// RAMWRT
#define  MF_BANK2      0x00000010   // Language Card Bank 2 $D000..$DFFF
#define  MF_HIGHRAM    0x00000020   // Language Card RAM is active $D000..$DFFF
#define  MF_HIRES      0x00000040
#define  MF_PAGE2      0x00000080
#define  MF_SLOTC3ROM  0x00000100
#define  MF_INTCXROM   0x00000200
#define  MF_WRITERAM   0x00000400   // Language Card RAM is Write Enabled
#define  MF_IOUDIS     0x00000800   // Disable IOU access for addresses $C058 to $C05F; enable access to DHIRES switch (0=on) (//c only)
#define  MF_ALTROM0    0x00001000   // Use alternate ROM for $D000 to $FFFF. Two bits for up to 4 pages
#define  MF_ALTROM1    0x00002000   // Use alternate ROM, second bit to have four pages
#define  MF_IMAGEMASK  0x000003F7
#define  MF_LANGCARD_MASK	(MF_WRITERAM|MF_HIGHRAM|MF_BANK2)


enum MemoryInitPattern_e
{
	  MIP_ZERO
	, MIP_RANDOM
	, MIP_FF_FF_00_00
	, MIP_FF_00_FULL_PAGE
	, MIP_00_FF_HALF_PAGE
	, MIP_FF_00_HALF_PAGE
	, MIP_PAGE_ADDRESS_LOW
	, MIP_PAGE_ADDRESS_HIGH
	, NUM_MIP
};

// For Cpu6502_altRead() & Cpu65C02_altRead()
enum { MEM_Normal = 0, MEM_IORead, MEM_FloatingBus, MEM_NoSlotClock };

typedef BYTE (__stdcall *iofunction)(WORD nPC, WORD nAddr, BYTE nWriteFlag, BYTE nWriteValue, ULONG nExecutedCycles);

extern iofunction IORead[256];
extern iofunction IOWrite[256];
extern LPBYTE     memshadow[0x100];
extern LPBYTE     memwrite[0x100];
extern BYTE       memreadPageType[0x100];
extern LPBYTE     mem;
extern LPBYTE     memdirty;
using AppletiniWriteObserver = void (*)(WORD address, BYTE value, LPBYTE writePage, ULONG cycles);
extern AppletiniWriteObserver g_appletiniWriteObserver;
LPBYTE MemGetVideoAuxPtr(WORD address);
extern LPBYTE     memVidHD;

#ifdef RAMWORKS
const UINT kMaxExMemoryBanks = 256;	// 256 * aux mem(64K) + main mem(64K) = 16MB + 64K
const UINT kDefaultExMemoryBanksRealRW3 = 16;	// Real RamWorks III would default to 1MB
#endif

void	RegisterIoHandler(UINT uSlot, iofunction IOReadC0, iofunction IOWriteC0, iofunction IOReadCx, iofunction IOWriteCx, LPVOID lpSlotParameter, BYTE* pExpansionRom, iofunction IOExpansion = NULL);
void	UnregisterIoHandler(UINT uSlot);

void    MemDestroy ();
bool	MemCheckSLOTC3ROM();
bool	MemCheckINTCXROM();
LPBYTE  MemGetAuxPtrWithLC(const WORD offset);
LPBYTE  MemGetAuxPtr(const WORD offset);
// Main or physical auxiliary bank below $C000. The pointer is valid to the end of this page.
LPBYTE MemGetPhysicalRamPtr(bool aux, UINT bank, WORD address, bool write = false);
LPBYTE  MemGetMainPtrWithLC(const WORD offset);
LPBYTE  MemGetMainPtr(const WORD offset);
LPBYTE  MemGetBankPtr(const UINT nBank, const bool isSaveSnapshotOrDebugging = true);
LPBYTE  MemGetCxRomPeripheral();
uint32_t   GetMemMode();
void    SetMemMode(uint32_t memmode);
bool    MemIsWriteAux(uint32_t memMode);
bool    IsIIeWithoutAuxMem();
bool	MemOptimizeForModeChanging(WORD programcounter, WORD address);
bool    MemIsAddrCodeMemory(const USHORT addr);
void    MemInitialize ();
void    MemInitializeROM();
void    MemInitializeCustomROM();
void    MemInitializeCustomF8ROM();
void    MemInitializeIO();
void    MemInitializeFromSnapshot();
BYTE    MemReadFloatingBus(const ULONG uExecutedCycles);
BYTE    MemReadFloatingBus(const bool highbit, const ULONG uExecutedCycles);
BYTE    MemReadFloatingBusFromNTSC();
void    MemReset ();
void    MemResetPaging ();
enum UPDATEPAGING { PagingUpdateOnly = 0, PagingFullInitialize };
void    MemUpdatePaging(const UPDATEPAGING updateType);
LPVOID	MemGetSlotParameters (UINT uSlot);
void	MemAnnunciatorReset();
bool    MemGetAnnunciator(UINT annunciator);
bool    MemHasNoSlotClock();
void    MemInsertNoSlotClock();
void    MemRemoveNoSlotClock();
const std::string& MemGetSnapshotCardName80Col();
const std::string& MemGetSnapshotCardNameExtended80Col();
const std::string& MemGetSnapshotCardNameRamWorksIII();
const std::string& MemGetSnapshotUnitAuxSlotName();
void    MemSaveSnapshot(class YamlSaveHelper& yamlSaveHelper);
bool    MemLoadSnapshot(class YamlLoadHelper& yamlLoadHelper, UINT unitVersion);
void    MemSaveSnapshotAux(class YamlSaveHelper& yamlSaveHelper);
bool    MemLoadSnapshotAux(class YamlLoadHelper& yamlLoadHelper, UINT unitVersion);
void    NoSlotClockSaveSnapshot(YamlSaveHelper& yamlSaveHelper);
void    NoSlotClockLoadSnapshot(YamlLoadHelper& yamlLoadHelper);

BYTE __stdcall IO_Null(WORD programcounter, WORD address, BYTE write, BYTE value, ULONG nCycles);

BYTE __stdcall MemSetPaging(WORD pc, WORD addr, BYTE bWrite, BYTE d, ULONG nExecutedCycles);

BYTE __stdcall IO_F8xx(WORD programcounter, WORD address, BYTE write, BYTE value, ULONG nCycles);

void	SetExpansionMemType(const SS_CARDTYPE type, bool updateRegistry=true);
SS_CARDTYPE MemGetEffectiveAuxType();
SS_CARDTYPE GetCurrentExpansionMemType();

UINT	GetRamWorksMemorySize();
void	SetRamWorksMemorySize(UINT banks, bool updateRegistry=true);
UINT	GetRamWorksActiveBank();
void	SetMemMainLanguageCard(LPBYTE ptr, UINT slot, bool bMemMain=false);
void	SetRegistryAuxNumberOfBanks();

LPBYTE GetCxRomPeripheral();
bool GetIsMemCacheValid();
uint8_t ReadByteFromMemory(uint16_t addr);
uint16_t ReadWordFromMemory(uint16_t addr);
void WriteByteToMemory(uint16_t addr, uint8_t data);
void CopyBytesFromMemoryPage(uint8_t* pDst, uint16_t srcAddr, size_t size);
bool IsZeroPageFloatingBus();
void ForceAltCpuEmulation();
uint8_t ReadByteFromROM(uint16_t addr);
