/*
AppleWin : An Apple //e emulator for Windows

Copyright (C) 1994-1996, Michael O'Brien
Copyright (C) 1999-2001, Oliver Schmidt
Copyright (C) 2002-2005, Tom Charlesworth
Copyright (C) 2006-2026, Tom Charlesworth, Michael Pohoreski, Nick Westgate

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

/* Description: Windows Printer card
 *
 * It has the same firmware and I/O as the Generic Printer card (see ParallelPrinter.cpp), but it collects the bytes
 * and, when the program stops printing, the spooler draws them as an Epson FX-80 would and saves them as a PDF file.
 *
 * Author: Various
 */

#include "StdAfx.h"

#include "WindowsPrinterCard.h"

#include "../CardManager.h"
#include "../Core.h"
#include "../Disk.h"
#include "../Interface.h"
#include "../Memory.h"
#include "../YamlHelper.h"

#include "../../resource/resource.h"

static const int kUNIT_VERSION = 1;

static const UINT kIDLE_SECONDS = 7;	// end of the job (in emulated time)

//===========================================================================

void WindowsPrinterCard::InitializeIO(LPBYTE pCxRomPeripheral)
{
	BYTE* pData = GetFrame().GetResource(IDR_PRINTDRVR_FW, "FIRMWARE", APPLE_SLOT_SIZE);
	if (pData == NULL)
		return;

	memcpy(pCxRomPeripheral + m_slot*APPLE_SLOT_SIZE, pData, APPLE_SLOT_SIZE);

	RegisterIoHandler(m_slot, IORead, IOWrite, NULL, NULL, this, NULL);
}

//===========================================================================

void WindowsPrinterCard::Destroy()
{
	EndJob();
	m_spooler.Shutdown();
}

void WindowsPrinterCard::Reset(const bool powerCycle)
{
	EndJob();
}

void WindowsPrinterCard::Update(const ULONG nExecutedCycles)
{
	if (m_data.empty())
		return;

	m_idleCycles += nExecutedCycles;
	if (m_idleCycles >= kIDLE_SECONDS * g_fCurrentCLK6502)
		EndJob();
}

//===========================================================================

void WindowsPrinterCard::EndJob()
{
	if (m_data.empty())
		return;

	Printer::PrintJob job;
	job.data.swap(m_data);

	if (GetCardMgr().QuerySlot(SLOT6) == CT_Disk2)
		job.name = dynamic_cast<Disk2InterfaceCard&>(GetCardMgr().GetRef(SLOT6)).GetBaseName(DRIVE_1);
	if (job.name.empty())
		job.name = "AppleWin";

	m_spooler.Submit(job);
}

//===========================================================================

BYTE __stdcall WindowsPrinterCard::IORead(WORD, WORD address, BYTE, BYTE, ULONG)
{
	const UINT slot = ((address & 0xff) >> 4) - 8;
	WindowsPrinterCard* pCard = (WindowsPrinterCard*)MemGetSlotParameters(slot);

	pCard->m_idleCycles = 0;
	return 0xFF;	// ready (same as the Generic Printer card)
}

BYTE __stdcall WindowsPrinterCard::IOWrite(WORD, WORD address, BYTE, BYTE value, ULONG)
{
	const UINT slot = ((address & 0xff) >> 4) - 8;
	WindowsPrinterCard* pCard = (WindowsPrinterCard*)MemGetSlotParameters(slot);

	// Only allow writes to the load output port (i.e., $C090)
	if ((address & 0xF) != 0)
		return 0;

	pCard->m_idleCycles = 0;
	pCard->m_data.push_back(value);
	return 0;
}

//===========================================================================

const std::string& WindowsPrinterCard::GetSnapshotCardName()
{
	static const std::string name("Windows Printer");
	return name;
}

void WindowsPrinterCard::SaveSnapshot(YamlSaveHelper& yamlSaveHelper)
{
	YamlSaveHelper::Slot slot(yamlSaveHelper, GetSnapshotCardName(), m_slot, kUNIT_VERSION);

	YamlSaveHelper::Label unit(yamlSaveHelper, "%s: null\n", SS_YAML_KEY_STATE);
	// NB. The job being received isn't saved
}

bool WindowsPrinterCard::LoadSnapshot(YamlLoadHelper& yamlLoadHelper, UINT version)
{
	if (version < 1 || version > kUNIT_VERSION)
		ThrowErrorInvalidVersion(version);

	return true;
}
