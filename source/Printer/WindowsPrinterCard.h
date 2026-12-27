#pragma once

#include "../Card.h"

// Windows Printer: parallel printer card that emulates an Epson FX-80 and prints to
// Windows and/or to PDF, PRN and TXT files. Its settings are in the printer settings
// (see PrintSettings.h); the Generic Printer card (ParallelPrinter.h) is unchanged.
class WindowsPrinterCard : public Card
{
public:
	WindowsPrinterCard(UINT slot) :
		Card(CT_WindowsPrinter, slot)
	{
		if (m_slot == SLOT0)
			ThrowErrorInvalidSlot();

		m_inactivity = 0;
		m_jobActive = false;
	}
	virtual ~WindowsPrinterCard() {}

	virtual void Destroy();
	virtual void Reset(const bool powerCycle);
	virtual void Update(const ULONG nExecutedCycles);
	virtual void InitializeIO(LPBYTE pCxRomPeripheral);

	// Ends the job being received, if any (the spooler prints it in the background)
	void FinishJob() { EndJob(); }

	static BYTE __stdcall IORead(WORD pc, WORD addr, BYTE bWrite, BYTE value, ULONG nExecutedCycles);
	static BYTE __stdcall IOWrite(WORD pc, WORD addr, BYTE bWrite, BYTE value, ULONG nExecutedCycles);

	static const std::string& GetSnapshotCardName();
	virtual void SaveSnapshot(YamlSaveHelper& yamlSaveHelper);
	virtual bool LoadSnapshot(YamlLoadHelper& yamlLoadHelper, UINT version);

private:
	void StartJob();
	void EndJob();
	bool IsLineOpen() const;
	static UINT GetIdleLimit();

	uint32_t m_inactivity;
	bool m_jobActive;				// receiving a print job
	std::vector<BYTE> m_jobData;	// raw bytes of the current job
};
