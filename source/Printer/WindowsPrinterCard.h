#pragma once

#include "../Card.h"
#include "PrintSpooler.h"

// Parallel Interface Card with an Epson FX-80 printer, which prints to PDF files
class WindowsPrinterCard : public Card
{
public:
	WindowsPrinterCard(UINT slot) :
		Card(CT_WindowsPrinter, slot)
	{
		if (m_slot == SLOT0)
			ThrowErrorInvalidSlot();

		m_idleCycles = 0;
	}
	virtual ~WindowsPrinterCard() {}

	virtual void Destroy();
	virtual void Reset(const bool powerCycle);
	virtual void Update(const ULONG nExecutedCycles);
	virtual void InitializeIO(LPBYTE pCxRomPeripheral);

	static BYTE __stdcall IORead(WORD pc, WORD addr, BYTE bWrite, BYTE value, ULONG nExecutedCycles);
	static BYTE __stdcall IOWrite(WORD pc, WORD addr, BYTE bWrite, BYTE value, ULONG nExecutedCycles);

	static const std::string& GetSnapshotCardName();
	virtual void SaveSnapshot(YamlSaveHelper& yamlSaveHelper);
	virtual bool LoadSnapshot(YamlLoadHelper& yamlLoadHelper, UINT version);

private:
	void EndJob();

	std::vector<BYTE> m_data;	// job being received
	uint32_t m_idleCycles;		// since the last access by the program
	Printer::PrintSpooler m_spooler;
};
