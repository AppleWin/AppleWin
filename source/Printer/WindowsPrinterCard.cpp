/*
AppleWin : An Apple //e emulator for Windows

Copyright (C) 1994-1996, Michael O'Brien
Copyright (C) 1999-2001, Oliver Schmidt
Copyright (C) 2002-2005, Tom Charlesworth
Copyright (C) 2006-2007, Tom Charlesworth, Michael Pohoreski, Nick Westgate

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

/* Description: Windows Printer - parallel printer card with Epson FX-80 emulation
 *
 * Based on the Generic Printer card (ParallelPrinter.cpp) by Nick Westgate, Stannev
 */

#include "StdAfx.h"

#include "WindowsPrinterCard.h"
#include "../Core.h"
#include "../Interface.h"
#include "../Memory.h"
#include "../Pravets.h"
#include "../YamlHelper.h"
#include "PrintSettings.h"
#include "PrinterDialogs.h"

#include "../../resource/resource.h"

//===========================================================================

void WindowsPrinterCard::InitializeIO(LPBYTE pCxRomPeripheral)
{
	const uint32_t PRINTDRVR_SIZE = APPLE_SLOT_SIZE;
	BYTE* pData = GetFrame().GetResource(IDR_PRINTDRVR_FW, "FIRMWARE", PRINTDRVR_SIZE);
	if(pData == NULL)
		return;

	memcpy(pCxRomPeripheral + m_slot*APPLE_SLOT_SIZE, pData, PRINTDRVR_SIZE);

	RegisterIoHandler(m_slot, IORead, IOWrite, NULL, NULL, this, NULL);
}

//===========================================================================
// Print jobs
//
// Every byte the Apple II sends is collected in m_jobData. When the program stops
// sending data for the configured idle time, the job is handed to the Epson
// emulation, which renders it and produces the PDF/PRN/TXT files and/or sends it
// to the Windows printer in a background thread (source/Printer/*).

void WindowsPrinterCard::StartJob()
{
	m_inactivity = 0;
	if (!m_jobActive)
	{
		m_jobActive = true;
		m_jobData.clear();
		m_jobData.reserve(64 * 1024);
	}
}

void WindowsPrinterCard::EndJob()
{
	m_inactivity = 0;
	if (!m_jobActive)
		return;
	m_jobActive = false;

	if (m_jobData.empty())
		return;

	const Printer::PrintSettings& settings = Printer::GetPrintSettings();
	Printer::PrintJob* job = new Printer::PrintJob;
	job->data.swap(m_jobData);
	job->programName = Printer::GetCurrentProgramName();
	GetLocalTime(&job->time);
	job->settings = settings;
	job->paper = settings.EffectivePaper();
	job->style = settings.EffectiveStyle();
	job->typedName = settings.typedName;
	job->ownerWindow = GetFrame().g_hFrameWindow;
	m_jobData.clear();

	Printer::OnJobFinished(job);
}

UINT WindowsPrinterCard::GetIdleLimit()
{
	return Printer::GetPrintSettings().idleSeconds;
}

//===========================================================================
void WindowsPrinterCard::Destroy()
{
	EndJob();
	Printer::SpoolerShutdown();	// wait for jobs being written/printed
}

//===========================================================================
void WindowsPrinterCard::Update(const ULONG nExecutedCycles)
{
	if (!m_jobActive)
		return;

	// The idle time is counted in emulated seconds. While the last line is still open
	// (no CR, LF or FF after the last data, e.g. Print Shop computing the next part of a
	// graphics page), the program is in the middle of the page: wait at least 5 minutes,
	// so the page is not split into two jobs.
	const UINT kOpenLineSeconds = 300;
	UINT seconds = GetIdleLimit();
	if (IsLineOpen() && seconds < kOpenLineSeconds)
		seconds = kOpenLineSeconds;
	double limit = seconds * g_fCurrentCLK6502;
	if (limit > 4.0e9)
		limit = 4.0e9;	// m_inactivity is 32-bit

	if (m_inactivity < limit)
		m_inactivity += nExecutedCycles;

	if (m_inactivity >= limit)
	{
		// inactive: the job is complete
		EndJob();
	}
}

//===========================================================================
// True when more than a short command came after the last CR, LF or FF: a program
// that ends a job with a short command (ESC @, ESC A n...) is not in the middle of a line
bool WindowsPrinterCard::IsLineOpen() const
{
	const size_t kShortCommand = 8;
	const size_t size = m_jobData.size();
	if (size <= kShortCommand)
		return false;
	for (size_t i = size - kShortCommand - 1; i < size; i++)
	{
		const BYTE c = m_jobData[i] & 0x7F;
		if (c == 0x0D || c == 0x0A || c == 0x0C)
			return false;
	}
	return true;
}

//===========================================================================
void WindowsPrinterCard::Reset(const bool powerCycle)
{
	EndJob();
}

//===========================================================================
BYTE __stdcall WindowsPrinterCard::IORead(WORD, WORD address, BYTE, BYTE, ULONG)
{
	UINT slot = ((address & 0xff) >> 4) - 8;
	WindowsPrinterCard* card = (WindowsPrinterCard*)MemGetSlotParameters(slot);

	// Status poll: keeps an active job alive, but does not start one
	if (card->m_jobActive)
		card->m_inactivity = 0;
	return 0xFF; // status - TODO?
}

//===========================================================================
BYTE __stdcall WindowsPrinterCard::IOWrite(WORD, WORD address, BYTE, BYTE value, ULONG)
{
	UINT slot = ((address & 0xff) >> 4) - 8;
	WindowsPrinterCard* card = (WindowsPrinterCard*)MemGetSlotParameters(slot);

	// only allow writes to the load output port (i.e., $C090)
	if ((address & 0xF) != 0)
		return 0;

	card->StartJob();

	// The raw byte is kept (bit 7 included): the Epson emulation decides how to use it
	BYTE c = value;

	if (IsPravets(GetApple2Type()))
	{
		if (Printer::GetPrintSettings().convertEncoding)
			c = GetPravets().ConvertToPrinterChar(value);
	}

	card->m_jobData.push_back(c);
	return 0;
}

//===========================================================================

#define SS_YAML_KEY_INACTIVITY "Inactivity"

const std::string& WindowsPrinterCard::GetSnapshotCardName()
{
	static const std::string name("Windows Printer");
	return name;
}

void WindowsPrinterCard::SaveSnapshot(class YamlSaveHelper& yamlSaveHelper)
{
	YamlSaveHelper::Slot slot(yamlSaveHelper, WindowsPrinterCard::GetSnapshotCardName(), m_slot, 1);

	YamlSaveHelper::Label state(yamlSaveHelper, "%s:\n", SS_YAML_KEY_STATE);
	yamlSaveHelper.SaveUint(SS_YAML_KEY_INACTIVITY, m_inactivity);	// a job in progress is not saved
}

bool WindowsPrinterCard::LoadSnapshot(class YamlLoadHelper& yamlLoadHelper, UINT version)
{
	if (version != 1)
		Card::ThrowErrorInvalidVersion(CT_WindowsPrinter, version);

	m_inactivity = yamlLoadHelper.LoadUint(SS_YAML_KEY_INACTIVITY);
	m_jobActive = false;
	m_jobData.clear();
	return true;
}
