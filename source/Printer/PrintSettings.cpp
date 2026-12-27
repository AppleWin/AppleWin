/*
AppleWin : An Apple //e emulator for Windows

Copyright (C) 1994-1996, Michael O'Brien
Copyright (C) 1999-2001, Oliver Schmidt
Copyright (C) 2002-2005, Tom Charlesworth
Copyright (C) 2006-2019, Tom Charlesworth, Michael Pohoreski, Nick Westgate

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

/* Description: Windows Printer settings, kept with AppleWin's own settings
 * (Registry, or the .ini given with -conf)
 *
 * Author: Various
 *
 */

#include "StdAfx.h"

#include "PrintSettings.h"

#include "../Registry.h"

extern std::string g_sProgramDir;	// Core.h

namespace Printer
{

// Registry section: Software\\AppleWin\\CurrentVersion\\Windows Printer
static const char* const REG_SECTION = "Windows Printer";

PrintSettings& GetPrintSettings()
{
	static PrintSettings settings;
	static bool loaded = false;
	if (!loaded)
	{
		loaded = true;
		settings.Load();
	}
	return settings;
}

std::string PrintSettings::GetDefaultFolder()
{
	return g_sProgramDir + "Printouts";
}

void PrintSettings::SetDefaults()
{
	printerModel = PRINTER_FX80;
	eightBit = false;
	idleSeconds = 7;

	destination = DEST_BOTH;
	askBeforePrint = false;
	showWindowsPrintDialog = true;

	paperMode = CHOICE_FIXED;
	paperDefault = PAPER_LETTER;
	paperLast = PAPER_LETTER;

	styleMode = CHOICE_FIXED;
	styleDefault = STYLE_APPLE40;
	styleLast = STYLE_APPLE40;
	windowsFont = "Courier New";

	folder = GetDefaultFolder();
	subfolderPerProgram = true;
	formatPDF = true;
	formatPRN = false;
	formatTXT = false;
	pdfPagePerFile = true;
	printerName.clear();
	openFolderAfter = false;

	convertEncoding = false;
	rawToPrinter = false;
	appendSingleFile = false;
	filterUnprintable = true;
	convertEncodingSaved = false;

	nameMode = NAME_APP;
	typedName.clear();
	affixMode = AFFIX_NONE;
	affixDate = true;
	affixText = false;
	affixSeq = false;
	affixTextValue = "";
	seqStart = 1;
	seqDigits = 3;
	separator = "_";
}

//===========================================================================

static int ReadInt(const char* key, int def)
{
	uint32_t value = 0;
	if (!RegLoadValue(REG_SECTION, key, true, &value))
		return def;
	return (int)value;
}

static std::string ReadStr(const char* key, const std::string& def)
{
	char buf[1024] = {0};
	if (!RegLoadString(REG_SECTION, key, true, buf, sizeof(buf)))
		return def;

	// Values are saved between quotes so that leading/trailing spaces survive in an .ini
	// (an .ini removes the quotes when read, the Registry keeps them)
	std::string value = buf;
	if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
		value = value.substr(1, value.size() - 2);
	return value;
}

static void WriteInt(const char* key, int value)
{
	RegSaveValue(REG_SECTION, key, true, (uint32_t)value);
}

static void WriteStr(const char* key, const std::string& value)
{
	RegSaveString(REG_SECTION, key, true, "\"" + value + "\"");
}

static int Clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

void PrintSettings::Load()
{
	SetDefaults();

	printerModel = Clamp(ReadInt("Printer model", printerModel), PRINTER_FX80, PRINTER_NUM - 1);
	eightBit = ReadInt("8-bit data", eightBit) != 0;
	idleSeconds = (UINT)Clamp(ReadInt("Idle seconds", idleSeconds), 1, 999);

	destination = Clamp(ReadInt("Destination", destination), DEST_WINDOWS, DEST_BOTH);
	askBeforePrint = ReadInt("Confirm each print", askBeforePrint) != 0;
	showWindowsPrintDialog = ReadInt("Show Windows print dialog", showWindowsPrintDialog) != 0;

	paperMode = Clamp(ReadInt("Paper mode", paperMode), CHOICE_FIXED, CHOICE_LAST);
	paperDefault = Clamp(ReadInt("Paper default", paperDefault), (int)PAPER_LETTER, (int)PAPER_NUM - 1);
	paperLast = Clamp(ReadInt("Paper last", paperLast), (int)PAPER_LETTER, (int)PAPER_NUM - 1);
	paperDefault = GetAvailablePaper(printerModel, paperDefault);
	paperLast = GetAvailablePaper(printerModel, paperLast);

	styleMode = Clamp(ReadInt("Style mode", styleMode), CHOICE_FIXED, CHOICE_LAST);
	styleDefault = Clamp(ReadInt("Style default", styleDefault), STYLE_FX80, STYLE_NUM - 1);
	styleLast = Clamp(ReadInt("Style last", styleLast), STYLE_FX80, STYLE_NUM - 1);
	windowsFont = ReadStr("Windows font", windowsFont);
	if (windowsFont.empty()) windowsFont = "Courier New";

	folder = ReadStr("Folder", folder);
	if (folder.empty()) folder = GetDefaultFolder();
	subfolderPerProgram = ReadInt("Subfolder per program", subfolderPerProgram) != 0;
	formatPDF = ReadInt("Format PDF", formatPDF) != 0;
	formatPRN = ReadInt("Format PRN", formatPRN) != 0;
	formatTXT = ReadInt("Format TXT", formatTXT) != 0;
	pdfPagePerFile = ReadInt("PDF file per page", pdfPagePerFile) != 0;
	openFolderAfter = ReadInt("Open folder after printing", openFolderAfter) != 0;
	printerName = ReadStr("Windows printer name", printerName);
	convertEncodingSaved = ReadInt("Convert encoding for clones", -1) != -1;
	convertEncoding = ReadInt("Convert encoding for clones", convertEncoding) != 0;
	rawToPrinter = ReadInt("Raw to printer", rawToPrinter) != 0;
	appendSingleFile = ReadInt("Append to one file", appendSingleFile) != 0;
	filterUnprintable = ReadInt("Filter unprintable characters", filterUnprintable) != 0;

	nameMode = Clamp(ReadInt("Name mode", nameMode), NAME_APP, NAME_APP_TYPED);
	typedName = ReadStr("Typed name", typedName);
	affixMode = Clamp(ReadInt("Affix mode", affixMode), AFFIX_NONE, AFFIX_SUFFIX);
	affixDate = ReadInt("Affix date", affixDate) != 0;
	affixText = ReadInt("Affix text", affixText) != 0;
	affixSeq = ReadInt("Affix sequence", affixSeq) != 0;
	affixTextValue = ReadStr("Affix text value", affixTextValue);
	seqStart = (UINT)Clamp(ReadInt("Sequence start", seqStart), 0, 999999999);
	seqDigits = (UINT)Clamp(ReadInt("Sequence digits", seqDigits), 1, 9);
	separator = ReadStr("Separator", separator);
}

void PrintSettings::Save() const
{
	WriteInt("Printer model", printerModel);
	WriteInt("8-bit data", eightBit);
	WriteInt("Idle seconds", idleSeconds);

	WriteInt("Destination", destination);
	WriteInt("Confirm each print", askBeforePrint);
	WriteInt("Show Windows print dialog", showWindowsPrintDialog);

	WriteInt("Paper mode", paperMode);
	WriteInt("Paper default", paperDefault);
	WriteInt("Paper last", paperLast);

	WriteInt("Style mode", styleMode);
	WriteInt("Style default", styleDefault);
	WriteInt("Style last", styleLast);
	WriteStr("Windows font", windowsFont);

	WriteStr("Folder", folder);
	WriteInt("Subfolder per program", subfolderPerProgram);
	WriteInt("Format PDF", formatPDF);
	WriteInt("Format PRN", formatPRN);
	WriteInt("Format TXT", formatTXT);
	WriteInt("PDF file per page", pdfPagePerFile);
	WriteInt("Open folder after printing", openFolderAfter);
	WriteStr("Windows printer name", printerName);
	WriteInt("Convert encoding for clones", convertEncoding);
	WriteInt("Raw to printer", rawToPrinter);
	WriteInt("Append to one file", appendSingleFile);
	WriteInt("Filter unprintable characters", filterUnprintable);

	WriteInt("Name mode", nameMode);
	WriteStr("Typed name", typedName);
	WriteInt("Affix mode", affixMode);
	WriteInt("Affix date", affixDate);
	WriteInt("Affix text", affixText);
	WriteInt("Affix sequence", affixSeq);
	WriteStr("Affix text value", affixTextValue);
	WriteInt("Sequence start", seqStart);
	WriteInt("Sequence digits", seqDigits);
	WriteStr("Separator", separator);
}

}	// namespace Printer
