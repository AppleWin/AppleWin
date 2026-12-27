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

/* Description: Printer settings dialog, help window and pre-print window
 *
 * Author: Various
 *
 */

#include "StdAfx.h"

#include "PrinterDialogs.h"

#include "../StrFormat.h"

#include "../Common.h"
#include "../CardManager.h"
#include "../Disk.h"
#include "../Interface.h"
#include "../../resource/resource.h"

#include <algorithm>
#include <deque>
#include <shlobj.h>

namespace Printer
{

//===========================================================================
// Program name

std::string GetCurrentProgramName()
{
	// Prefer the Disk II card in slot 6, then any other Disk II card
	const UINT order[] = { SLOT6, SLOT5, SLOT4, SLOT3, SLOT2, SLOT7, SLOT1 };
	for (UINT slot : order)
	{
		if (GetCardMgr().QuerySlot(slot) != CT_Disk2)
			continue;
		Disk2InterfaceCard& card = dynamic_cast<Disk2InterfaceCard&>(GetCardMgr().GetRef(slot));
		const std::string& name = card.GetBaseName(DRIVE_1);
		if (!name.empty())
			return name;
	}
	return "AppleWin";
}

//===========================================================================
// Helpers

namespace
{
	// Tabs of the settings dialog (Paper, Font Style): child dialogs whose
	// controls are reached through Owner() like the controls of the dialog itself
	enum { TAB_PAPER, TAB_STYLE, TAB_NUM };
	HWND g_pages[TAB_NUM] = { NULL, NULL };

	// The window that holds control id: the dialog, or one of its tab pages
	HWND Owner(HWND hDlg, int id)
	{
		if (GetDlgItem(hDlg, id))
			return hDlg;
		for (HWND page : g_pages)
			if (page && GetParent(page) == hDlg && GetDlgItem(page, id))
				return page;
		return hDlg;
	}

	std::string GetText(HWND hDlg, int id)
	{
		char buf[1024] = "";
		GetDlgItemTextA(Owner(hDlg, id), id, buf, sizeof(buf));
		return buf;
	}

	void SetCheck(HWND hDlg, int id, bool on)
	{
		CheckDlgButton(Owner(hDlg, id), id, on ? BST_CHECKED : BST_UNCHECKED);
	}

	bool GetCheck(HWND hDlg, int id)
	{
		return IsDlgButtonChecked(Owner(hDlg, id), id) == BST_CHECKED;
	}

	void Enable(HWND hDlg, int id, bool on)
	{
		EnableWindow(GetDlgItem(Owner(hDlg, id), id), on ? TRUE : FALSE);
	}

	void SetText(HWND hDlg, int id, const std::string& text)
	{
		SetDlgItemTextA(Owner(hDlg, id), id, text.c_str());
	}

	// The open list as wide as its longest item
	void FitComboDropWidth(HWND combo)
	{
		HDC dc = GetDC(combo);
		HGDIOBJ old = SelectObject(dc, (HFONT)SendMessageA(combo, WM_GETFONT, 0, 0));
		int widest = 0;
		const int count = (int)SendMessageA(combo, CB_GETCOUNT, 0, 0);
		for (int i = 0; i < count; i++)
		{
			const int len = (int)SendMessageA(combo, CB_GETLBTEXTLEN, i, 0);
			if (len <= 0)
				continue;
			std::vector<char> text(len + 1);
			SendMessageA(combo, CB_GETLBTEXT, i, (LPARAM)text.data());
			SIZE size = {0};
			GetTextExtentPoint32A(dc, text.data(), (int)strlen(text.data()), &size);
			widest = (std::max)(widest, (int)size.cx);
		}
		SelectObject(dc, old);
		ReleaseDC(combo, dc);

		RECT rc;
		GetWindowRect(combo, &rc);
		const int width = widest + GetSystemMetrics(SM_CXVSCROLL) + 2 * GetSystemMetrics(SM_CXEDGE) + 6;
		if (width > rc.right - rc.left)
			SendMessageA(combo, CB_SETDROPPEDWIDTH, width, 0);
	}

	void FillCombo(HWND hDlg, int id, const char* const* texts, int count, int sel)
	{
		HWND owner = Owner(hDlg, id);
		SendDlgItemMessageA(owner, id, CB_RESETCONTENT, 0, 0);
		for (int i = 0; i < count; i++)
			SendDlgItemMessageA(owner, id, CB_ADDSTRING, 0, (LPARAM)texts[i]);
		SendDlgItemMessageA(owner, id, CB_SETCURSEL, sel, 0);
		FitComboDropWidth(GetDlgItem(owner, id));
	}

	// Papers in the order the lists show them; each item keeps its PaperType as item data
	const PaperType kPaperOrder[PAPER_NUM] = { PAPER_LETTER, PAPER_LEGAL, PAPER_A4, PAPER_A5, PAPER_A3, PAPER_A2, PAPER_A1, PAPER_A0, PAPER_FANFOLD };

	// Only the papers the printer model can take are listed
	void FillPaperCombo(HWND hDlg, int id, int model, int paper)
	{
		const char* const texts[PAPER_NUM] = { "Letter (8.5 x 11 in)", "A4 (210 x 297 mm)", "A5 (148 x 210 mm)",
			"A3 (297 x 420 mm)", "A2 (420 x 594 mm)", "A1 (594 x 841 mm)", "A0 (841 x 1189 mm)", "Legal (8.5 x 14 in)", "14 7/8 x 11 in (132 col.)" };	// In PaperType order
		HWND owner = Owner(hDlg, id);
		SendDlgItemMessageA(owner, id, CB_RESETCONTENT, 0, 0);
		LRESULT sel = 0;
		for (const PaperType p : kPaperOrder)
		{
			if (!IsPaperAvailable(model, p))
				continue;
			const LRESULT item = SendDlgItemMessageA(owner, id, CB_ADDSTRING, 0, (LPARAM)texts[p]);
			SendDlgItemMessageA(owner, id, CB_SETITEMDATA, item, (LPARAM)p);
			if (p == paper)
				sel = item;
		}
		SendDlgItemMessageA(owner, id, CB_SETCURSEL, sel, 0);
		FitComboDropWidth(GetDlgItem(owner, id));
	}

	void FillModelCombo(HWND hDlg, int id, int sel)
	{
		const char* const texts[PRINTER_NUM] = { "Epson FX-80 (80 col.)", "Epson FX-100 (136 col.)" };
		FillCombo(hDlg, id, texts, PRINTER_NUM, sel);
	}

	void FillStyleCombo(HWND hDlg, int id, int sel)
	{
		const char* const texts[STYLE_NUM] = { "FX-80", "Windows font", "Apple screen (40 columns)", "Apple screen (80 columns)" };	// In TextStyle order
		FillCombo(hDlg, id, texts, STYLE_NUM, sel);
	}

	// Windows printers in the list: index 0 = the Windows default printer ("")
	std::vector<std::string> g_printerNames;

	void FillPrinterCombo(HWND hDlg, const std::string& selected)
	{
		g_printerNames.clear();
		g_printerNames.push_back(std::string());
		for (const std::string& name : GetInstalledPrinters())
			g_printerNames.push_back(name);

		int sel = 0;
		if (!selected.empty())
		{
			for (size_t i = 1; i < g_printerNames.size(); i++)
				if (_stricmp(g_printerNames[i].c_str(), selected.c_str()) == 0)
					sel = (int)i;
			if (sel == 0)
			{
				// Not installed now: keep it, so the setting is not lost
				g_printerNames.push_back(selected);
				sel = (int)g_printerNames.size() - 1;
			}
		}

		HWND combo = GetDlgItem(hDlg, IDC_PRT_PRINTER);
		SendMessageW(combo, CB_RESETCONTENT, 0, 0);
		const std::string def = GetDefaultPrinterName();
		std::string first = "Windows default";
		if (!def.empty())
			first += " (" + def + ")";
		SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)first.c_str());
		for (size_t i = 1; i < g_printerNames.size(); i++)
			SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)g_printerNames[i].c_str());
		SendMessageW(combo, CB_SETCURSEL, sel, 0);
		FitComboDropWidth(combo);
	}

	std::string GetSelectedPrinter(HWND hDlg)
	{
		const LRESULT sel = SendDlgItemMessageW(hDlg, IDC_PRT_PRINTER, CB_GETCURSEL, 0, 0);
		if (sel <= 0 || sel >= (LRESULT)g_printerNames.size())
			return std::string();
		return g_printerNames[sel];
	}

	int MessageBoxText(HWND hDlg, const char* text, UINT type)
	{
		return MessageBoxA(hDlg, text, "Printer", type);
	}

	int GetComboSel(HWND hDlg, int id)
	{
		const LRESULT r = SendDlgItemMessageA(Owner(hDlg, id), id, CB_GETCURSEL, 0, 0);
		return r < 0 ? 0 : (int)r;
	}

	PaperType GetPaperSel(HWND hDlg, int id)
	{
		const LRESULT r = SendDlgItemMessageA(Owner(hDlg, id), id, CB_GETCURSEL, 0, 0);
		if (r < 0)
			return PAPER_LETTER;
		const LRESULT p = SendDlgItemMessageA(Owner(hDlg, id), id, CB_GETITEMDATA, r, 0);
		return (p >= 0 && p < PAPER_NUM) ? (PaperType)p : PAPER_LETTER;
	}

	UINT GetUInt(HWND hDlg, int id, UINT def)
	{
		BOOL ok = FALSE;	// BOOL: required by GetDlgItemInt
		const UINT v = GetDlgItemInt(Owner(hDlg, id), id, &ok, FALSE);
		return ok ? v : def;
	}
}

//===========================================================================
// Settings dialog

namespace
{
	struct SettingsDlgState
	{
		PrintSettings settings;
		bool updating = false;
		HFONT iconFont = NULL;		// Segoe MDL2 Assets: the copy button glyph
		HWND tooltip = NULL;
	};

	// The example path (ANSI code page) and its folder, for the copy and open buttons
	std::string g_examplePath;
	std::string g_exampleFolder;

	const UINT_PTR kCopiedTimer = 1;
	const wchar_t kGlyphCopy[] = L"\xE8C8";
	const wchar_t kGlyphDone[] = L"\xE73E";

	void CopyToClipboard(HWND hDlg, const std::string& text)
	{
		if (!OpenClipboard(hDlg))
			return;
		EmptyClipboard();
		const size_t bytes = text.size() + 1;
		HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
		if (mem)
		{
			memcpy(GlobalLock(mem), text.c_str(), bytes);
			GlobalUnlock(mem);
			if (!SetClipboardData(CF_TEXT, mem))
				GlobalFree(mem);
		}
		CloseClipboard();
	}

	void SetupExampleButtons(HWND hDlg, SettingsDlgState* state)
	{
		HWND copy = GetDlgItem(hDlg, IDC_PRT_EXAMPLE_COPY);
		LOGFONTW lf = {0};
		HDC dc = GetDC(hDlg);
		lf.lfHeight = -MulDiv(9, GetDeviceCaps(dc, LOGPIXELSY), 72);
		ReleaseDC(hDlg, dc);
		lf.lfCharSet = DEFAULT_CHARSET;
		wcscpy_s(lf.lfFaceName, L"Segoe MDL2 Assets");
		state->iconFont = CreateFontIndirectW(&lf);
		if (state->iconFont)
			SendMessageW(copy, WM_SETFONT, (WPARAM)state->iconFont, FALSE);
		SetWindowTextW(copy, kGlyphCopy);

		state->tooltip = CreateWindowExW(0, TOOLTIPS_CLASSW, NULL, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
			CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hDlg, NULL, NULL, NULL);
		if (state->tooltip)
		{
			TTTOOLINFOA ti = {0};
			ti.cbSize = sizeof(ti);
			ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
			ti.hwnd = hDlg;
			ti.uId = (UINT_PTR)copy;
			ti.lpszText = (LPSTR)"Copy the path";
			SendMessageA(state->tooltip, TTM_ADDTOOLA, 0, (LPARAM)&ti);
		}
	}

	void SettingsToDialog(HWND hDlg, const PrintSettings& s)
	{
		CheckRadioButton(hDlg, IDC_PRT_DEST_WIN, IDC_PRT_DEST_BOTH, IDC_PRT_DEST_WIN + s.destination);
		SetCheck(hDlg, IDC_PRT_ASK, s.askBeforePrint);
		SetCheck(hDlg, IDC_PRT_WINDLG, s.showWindowsPrintDialog);
		FillPrinterCombo(hDlg, s.printerName);

		CheckRadioButton(Owner(hDlg, IDC_PRT_PAPER_FIXED), IDC_PRT_PAPER_FIXED, IDC_PRT_PAPER_LAST, s.paperMode == CHOICE_LAST ? IDC_PRT_PAPER_LAST : IDC_PRT_PAPER_FIXED);
		FillModelCombo(hDlg, IDC_PRT_MODEL, s.printerModel);
		FillPaperCombo(hDlg, IDC_PRT_PAPER_DEFAULT, s.printerModel, s.paperDefault);
		CheckRadioButton(Owner(hDlg, IDC_PRT_STYLE_FIXED), IDC_PRT_STYLE_FIXED, IDC_PRT_STYLE_LAST, s.styleMode == CHOICE_LAST ? IDC_PRT_STYLE_LAST : IDC_PRT_STYLE_FIXED);
		FillStyleCombo(hDlg, IDC_PRT_STYLE_DEFAULT, s.styleDefault);
		SetDlgItemTextA(Owner(hDlg, IDC_PRT_STYLE_FONT), IDC_PRT_STYLE_FONT, s.windowsFont.c_str());

		SetCheck(hDlg, IDC_PRT_8BIT, s.eightBit);
		SendDlgItemMessageA(Owner(hDlg, IDC_PRT_IDLE_SPIN), IDC_PRT_IDLE_SPIN, UDM_SETRANGE, 0, MAKELONG(999, 1));
		SetDlgItemInt(Owner(hDlg, IDC_PRT_IDLE), IDC_PRT_IDLE, s.idleSeconds, FALSE);

		SetDlgItemTextA(hDlg, IDC_PRT_FOLDER, s.folder.c_str());
		SetCheck(hDlg, IDC_PRT_SUBFOLDER, s.subfolderPerProgram);
		SetCheck(hDlg, IDC_PRT_FMT_PDF, s.formatPDF);
		SetCheck(hDlg, IDC_PRT_FMT_PRN, s.formatPRN);
		SetCheck(hDlg, IDC_PRT_FMT_TXT, s.formatTXT);
		SetCheck(hDlg, IDC_PRT_PDF_PAGES, s.pdfPagePerFile);
		SetCheck(hDlg, IDC_PRT_OPEN_AFTER, s.openFolderAfter);

		SetCheck(hDlg, IDC_PRT_RAW, s.rawToPrinter);
		SetCheck(hDlg, IDC_PRT_APPEND, s.appendSingleFile);
		SetCheck(hDlg, IDC_PRT_FILTER, s.filterUnprintable);
		SetCheck(hDlg, IDC_PRT_PRAVETS, s.convertEncoding);

		CheckRadioButton(hDlg, IDC_PRT_NAME_APP, IDC_PRT_NAME_BOTH, IDC_PRT_NAME_APP + s.nameMode);
		SetDlgItemTextA(hDlg, IDC_PRT_TYPEDNAME, s.typedName.c_str());

		CheckRadioButton(hDlg, IDC_PRT_AFFIX_NONE, IDC_PRT_AFFIX_SUFFIX, IDC_PRT_AFFIX_NONE + s.affixMode);
		SetCheck(hDlg, IDC_PRT_AFFIX_DATE, s.affixDate);
		SetCheck(hDlg, IDC_PRT_AFFIX_TEXT, s.affixText);
		SetDlgItemTextA(hDlg, IDC_PRT_AFFIX_TEXTVAL, s.affixTextValue.c_str());
		SetCheck(hDlg, IDC_PRT_AFFIX_SEQ, s.affixSeq);
		SetDlgItemInt(hDlg, IDC_PRT_SEQ_START, s.seqStart, FALSE);
		SendDlgItemMessageA(hDlg, IDC_PRT_SEQ_DIGITS_SPIN, UDM_SETRANGE, 0, MAKELONG(9, 1));
		SetDlgItemInt(hDlg, IDC_PRT_SEQ_DIGITS, s.seqDigits, FALSE);
		SetDlgItemTextA(hDlg, IDC_PRT_SEPARATOR, s.separator.c_str());
	}

	void DialogToSettings(HWND hDlg, PrintSettings& s)
	{
		s.destination = GetCheck(hDlg, IDC_PRT_DEST_WIN) ? DEST_WINDOWS : (GetCheck(hDlg, IDC_PRT_DEST_BOTH) ? DEST_BOTH : DEST_FILES);
		s.askBeforePrint = GetCheck(hDlg, IDC_PRT_ASK);
		s.showWindowsPrintDialog = GetCheck(hDlg, IDC_PRT_WINDLG);
		s.printerName = GetSelectedPrinter(hDlg);

		s.paperMode = GetCheck(hDlg, IDC_PRT_PAPER_LAST) ? CHOICE_LAST : CHOICE_FIXED;
		s.printerModel = GetComboSel(hDlg, IDC_PRT_MODEL);
		s.paperDefault = GetPaperSel(hDlg, IDC_PRT_PAPER_DEFAULT);
		s.paperLast = GetAvailablePaper(s.printerModel, s.paperLast);
		s.styleMode = GetCheck(hDlg, IDC_PRT_STYLE_LAST) ? CHOICE_LAST : CHOICE_FIXED;
		s.styleDefault = GetComboSel(hDlg, IDC_PRT_STYLE_DEFAULT);
		s.windowsFont = GetText(hDlg, IDC_PRT_STYLE_FONT);

		s.eightBit = GetCheck(hDlg, IDC_PRT_8BIT);
		UINT idle = GetUInt(hDlg, IDC_PRT_IDLE, s.idleSeconds);
		s.idleSeconds = idle < 1 ? 1 : (idle > 999 ? 999 : idle);

		s.folder = GetText(hDlg, IDC_PRT_FOLDER);
		s.subfolderPerProgram = GetCheck(hDlg, IDC_PRT_SUBFOLDER);
		s.formatPDF = GetCheck(hDlg, IDC_PRT_FMT_PDF);
		s.formatPRN = GetCheck(hDlg, IDC_PRT_FMT_PRN);
		s.formatTXT = GetCheck(hDlg, IDC_PRT_FMT_TXT);
		s.pdfPagePerFile = GetCheck(hDlg, IDC_PRT_PDF_PAGES);
		s.openFolderAfter = GetCheck(hDlg, IDC_PRT_OPEN_AFTER);

		s.rawToPrinter = GetCheck(hDlg, IDC_PRT_RAW);
		s.appendSingleFile = GetCheck(hDlg, IDC_PRT_APPEND);
		s.filterUnprintable = GetCheck(hDlg, IDC_PRT_FILTER);
		s.convertEncoding = GetCheck(hDlg, IDC_PRT_PRAVETS);

		s.nameMode = GetCheck(hDlg, IDC_PRT_NAME_TYPED) ? NAME_TYPED : (GetCheck(hDlg, IDC_PRT_NAME_BOTH) ? NAME_APP_TYPED : NAME_APP);
		s.typedName = GetText(hDlg, IDC_PRT_TYPEDNAME);

		s.affixMode = GetCheck(hDlg, IDC_PRT_AFFIX_PREFIX) ? AFFIX_PREFIX : (GetCheck(hDlg, IDC_PRT_AFFIX_SUFFIX) ? AFFIX_SUFFIX : AFFIX_NONE);
		s.affixDate = GetCheck(hDlg, IDC_PRT_AFFIX_DATE);
		s.affixText = GetCheck(hDlg, IDC_PRT_AFFIX_TEXT);
		s.affixTextValue = GetText(hDlg, IDC_PRT_AFFIX_TEXTVAL);
		s.affixSeq = GetCheck(hDlg, IDC_PRT_AFFIX_SEQ);
		s.seqStart = GetUInt(hDlg, IDC_PRT_SEQ_START, s.seqStart);
		UINT digits = GetUInt(hDlg, IDC_PRT_SEQ_DIGITS, s.seqDigits);
		s.seqDigits = digits < 1 ? 1 : (digits > 9 ? 9 : digits);
		s.separator = GetText(hDlg, IDC_PRT_SEPARATOR);
	}

	void UpdateDialogState(HWND hDlg)
	{
		PrintSettings s;
		DialogToSettings(hDlg, s);

		const bool files = s.destination != DEST_WINDOWS;
		const int fileCtrls[] = { IDC_PRT_FOLDER, IDC_PRT_FOLDER_BROWSE, IDC_PRT_SUBFOLDER, IDC_PRT_FMT_PDF, IDC_PRT_FMT_PRN, IDC_PRT_FMT_TXT };
		for (int id : fileCtrls)
			Enable(hDlg, id, files);
		Enable(hDlg, IDC_PRT_PDF_PAGES, files && s.formatPDF);
		Enable(hDlg, IDC_PRT_WINDLG, s.destination != DEST_FILES);
		Enable(hDlg, IDC_PRT_PRINTER, s.destination != DEST_FILES);
		Enable(hDlg, IDC_PRT_RAW, s.destination != DEST_FILES);
		Enable(hDlg, IDC_PRT_APPEND, files && (s.formatPRN || s.formatTXT));
		Enable(hDlg, IDC_PRT_FILTER, files && s.formatTXT);

		Enable(hDlg, IDC_PRT_PAPER_DEFAULT, s.paperMode == CHOICE_FIXED);
		Enable(hDlg, IDC_PRT_STYLE_DEFAULT, s.styleMode == CHOICE_FIXED);
		// The font is only chosen for the Windows font style
		const int showFont = s.styleDefault == STYLE_WINFONT ? SW_SHOW : SW_HIDE;
		ShowWindow(GetDlgItem(Owner(hDlg, IDC_PRT_STYLE_FONT), IDC_PRT_STYLE_FONT), showFont);
		ShowWindow(GetDlgItem(Owner(hDlg, IDC_PRT_STYLE_CHOOSE), IDC_PRT_STYLE_CHOOSE), showFont);
		Enable(hDlg, IDC_PRT_TYPEDNAME, s.nameMode != NAME_APP);

		const bool affix = s.affixMode != AFFIX_NONE;
		Enable(hDlg, IDC_PRT_AFFIX_DATE, affix);
		Enable(hDlg, IDC_PRT_AFFIX_TEXT, affix);
		Enable(hDlg, IDC_PRT_AFFIX_SEQ, affix);
		Enable(hDlg, IDC_PRT_AFFIX_TEXTVAL, affix && s.affixText);
		Enable(hDlg, IDC_PRT_SEQ_START, affix && s.affixSeq);
		Enable(hDlg, IDC_PRT_SEQ_DIGITS, affix && s.affixSeq);
		Enable(hDlg, IDC_PRT_SEQ_DIGITS_SPIN, affix && s.affixSeq);

		// Example of the resulting file, on one line
		std::string exampleText;
		g_examplePath.clear();
		g_exampleFolder.clear();
		if (!files)
		{
			exampleText = "Windows printer only: no file is saved.";
		}
		else
		{
			SYSTEMTIME st;
			GetLocalTime(&st);
			const std::string prog = "Disk A";	// a generic name: the example does not depend on the disk in the drive
			const std::vector<OutputTarget> targets = GetOutputTargets(s, prog);
			if (targets.empty())
			{
				exampleText = "Check at least one format.";
			}
			else
			{
				const long long seq = (s.affixSeq && affix) ? (long long)s.seqStart : -1;
				g_exampleFolder = targets[0].folder;
				g_examplePath = targets[0].folder + "\\" + BuildFileName(s, prog, s.typedName, st, seq) + "." + targets[0].ext;
				exampleText = g_examplePath;	// paths are in the ANSI code page
			}
		}
		SetText(hDlg, IDC_PRT_EXAMPLE, exampleText);
		const bool havePath = !g_examplePath.empty();
		Enable(hDlg, IDC_PRT_EXAMPLE_COPY, havePath);
		Enable(hDlg, IDC_PRT_EXAMPLE_OPEN, havePath);
		Enable(hDlg, IDC_PRT_OPEN_AFTER, havePath);
	}

	// Another printer model: the FX-100 starts with its wide paper; the FX-80 cannot take it.
	// The paper of "use the last one chosen" follows the same rule.
	void OnModelChanged(HWND hDlg, PrintSettings& s)
	{
		const int model = GetComboSel(hDlg, IDC_PRT_MODEL);
		if (model == s.printerModel)
			return;
		s.printerModel = model;
		const PaperType paper = (model == PRINTER_FX100) ? PAPER_FANFOLD : GetAvailablePaper(model, GetPaperSel(hDlg, IDC_PRT_PAPER_DEFAULT));
		s.paperLast = (model == PRINTER_FX100) ? PAPER_FANFOLD : GetAvailablePaper(model, s.paperLast);
		FillPaperCombo(hDlg, IDC_PRT_PAPER_DEFAULT, model, paper);
	}

	//-----------------------------------------------------------------------
	// Help texts (one per group; the Help button shows all of them)

	struct HelpTopic
	{
		int buttonId;
		const char* text;
	};

	const HelpTopic g_helpTopics[] =
	{
		{ IDC_PRT_HELP,	// only in the Help button (all topics)
			"SETTING UP THE APPLE II PROGRAMS\r\n"
			"The Windows Printer card is an Apple Parallel Interface connected to an Epson FX-80 / FX-100. In the printer setup of the Apple II program choose:\r\n"
			"- Printer: Epson FX (or Epson MX/RX/FX-80).\r\n"
			"- Interface: Apple Parallel (sometimes \"Parallel\" or \"Other\"). Grappler, Grappler+ and other interface cards are not emulated: the program may hang or print garbage.\r\n"
			"- Slot: the slot of this card (normally 1).\r\n"
			"Tested: The Newsroom - printer Epson FX, interface Apple Parallel, slot 1: works perfectly." },
		{ IDC_PRT_HELP_DEST,
			"DESTINATION\r\n"
			"- Windows printer: prints on the printer chosen in the Printer list.\r\n"
			"- Files: saves PDF, PRN and/or TXT in the chosen folder.\r\n"
			"- Windows printer + Files: does both.\r\n"
			"- Printer: \"Windows default\" follows the default printer of Windows; choosing another one fixes that printer for AppleWin, whatever the Windows default is.\r\n"
			"- Show the Print dialog box: before printing, opens the Windows window to change the printer, the number of copies and the properties; it starts on the chosen printer. Unchecked, it goes straight to the chosen printer. Cancelling that window does not stop the files from being saved.\r\n"
			"Everything happens in the background, without pausing the emulator." },
		{ IDC_PRT_HELP_PAPER,
			"PAPER\r\n"
			"- Default: uses the paper chosen in the list (Letter, Legal, A4, A5, A3, A2, A1 or A0).\r\n"
			"- A5, A3, A2, A1 and A0: the printout is scaled to the paper size.\r\n"
			"- Use the last one chosen: repeats the paper used in the last confirmed print job.\r\n"
			"- Emulated printer: the Epson FX-80 prints 80 columns; the FX-100 prints 136. Choosing the FX-100 changes the paper to 14 7/8 x 11 in, which only it can use.\r\n"
			"- FX-100 with any other paper: the lines still break at 80 columns." },
		{ IDC_PRT_HELP_STYLE,
			"FONT STYLE\r\n"
			"- Default: uses the style chosen in the list.\r\n"
			"- FX-80: the pin dots of the Epson printer.\r\n"
			"- Windows font: any installed font (Choose...). Fixed-width fonts, such as Courier New and Consolas, look best. The size and the bold/italic come from the printer.\r\n"
			"- Apple screen (40 columns): the letters of the Apple //e screen.\r\n"
			"- Apple screen (80 columns): the same letters, taller and narrower.\r\n"
			"Every style prints the same number of characters per line.\r\n"
			"- Use the last one chosen: repeats the style of the last confirmed print job.\r\n"
			"Graphics (Print Shop, etc.) look the same in every style.\r\n"
			"FX-80 letters: from the FX Matrix fonts, Copyright (c) 2013, Robin Eckert, SIL Open Font License 1.1 (scripts.sil.org/OFL)." },
		{ IDC_PRT_HELP_ADV,
			"ADVANCED\r\n"
			"- 8-pin graphics: turn on only for graphics programs that use all 8 pins. Turned on without need, BASIC text prints with an extra row of dots. Leave it off for Print Shop and for BASIC.\r\n"
			"- Finish after N seconds without data: the print job is finished when the program spends that long without sending anything to the printer. Default: 7 seconds. If a page comes out split in two, increase the time (e.g. 30 or 60). If the program stops in the middle of a line (e.g. Print Shop computing a graphic), it waits at least 5 minutes." },
		{ IDC_PRT_HELP_COMPAT,
			"COMPATIBILITY (GENERIC PRINTER)\r\n"
			"Options of the Generic Printer card.\r\n"
			"- Original bytes (RAW) to the printer: instead of drawing the page, sends to the Windows printer exactly the bytes the Apple sent. Meant for a real dot-matrix printer (Epson or compatible) connected to the PC. PDF printers and most modern printers do not accept it.\r\n"
			"- PRN and TXT: append all to one file: each print job is added to the end of the same file, instead of creating a new file. The name is the file name without the items of \"Add to the name\". E.g.: PrintShop.prn. The PDF is still one per print job.\r\n"
			"- TXT: filter unprintable characters: checked, the TXT has only the printed text. Unchecked, the TXT receives all bytes sent by the Apple, with the control codes, as the Generic Printer saves it.\r\n"
			"- Character conversion for clones (Pravets): converts the characters to the printer encoding. Only has an effect when the emulated model is a Pravets." },
		{ IDC_PRT_HELP_COMPAT,	// "Confirm each print job" is in that group
			"CONFIRM EACH PRINT JOB (OPENS A WINDOW)\r\n"
			"- Confirm each print job: when the program finishes printing, a window opens where you can change the typed name, the paper and the font style of that job, or discard it." },
		{ IDC_PRT_HELP_FILES,
			"FILES\r\n"
			"- Folder: where the printouts are saved.\r\n"
			"- One folder per program: creates a subfolder named after the disk.\r\n"
			"   E.g.: D:\\Printouts\\PrintShop\\\r\n"
			"- Formats: PDF (to view and print), PRN (raw bytes sent by the Apple) and TXT (text only). With more than one format checked, each goes to its own subfolder: ...\\PDF\\, ...\\PRN\\, ...\\TXT\\. With only one, it saves straight into the folder.\r\n"
			"- One PDF per page: jobs with several pages create one file per page.\r\n"
			"   E.g.: PrintShop 01.pdf, PrintShop 01_2.pdf, PrintShop 01_3.pdf\r\n"
			"- Example (at the bottom of the window): shows where the file will be saved; the button beside it copies the path. The Open location button (next to Restore defaults) opens the folder in Explorer. With \"Open after printing\", the folder opens with the files selected at the end of each print job." },
		{ IDC_PRT_HELP_NAME,
			"FILE NAME\r\n"
			"- Disk Name (Program): name of the disk image in drive 1, without the extension. E.g.: PrintShop\r\n"
			"- Typed name: the text of the Typed field. E.g.: Poster\r\n"
			"- Disk (Program) + Typed: both together. E.g.: PrintShop Poster" },
		{ IDC_PRT_HELP_AFFIX,
			"ADD TO THE NAME\r\n"
			"- Nothing / At the start / At the end: where the checked items go in the name.\r\n"
			"- Items, always in this order: date and time, text, number.\r\n"
			"- Date and time: in the Windows format, with / and : replaced by -.\r\n"
			"- Number: starts at the given value, with leading zeros (2 digits: 01, 02...). It continues the count of the files that already exist and never overwrites a file.\r\n"
			"- Separator: one character between the parts; it can be a space.\r\n"
			"   E.g. (at the end, space separator): PrintShop 20-12-2026 10-05 cover 01.pdf" },
	};

	INT_PTR CALLBACK HelpDlgProc(HWND hDlg, UINT message, WPARAM wparam, LPARAM lparam)
	{
		switch (message)
		{
		case WM_INITDIALOG:
			SetDlgItemTextA(hDlg, IDC_PRT_HELP_TEXT, (const char*)lparam);
			SetFocus(GetDlgItem(hDlg, IDOK));
			return FALSE;
		case WM_COMMAND:
			if (LOWORD(wparam) == IDOK || LOWORD(wparam) == IDCANCEL)
			{
				EndDialog(hDlg, IDOK);
				return TRUE;
			}
			return FALSE;
		case WM_CLOSE:
			EndDialog(hDlg, IDOK);
			return TRUE;
		}
		return FALSE;
	}

	// Shows the help of one group (buttonId), or of all groups (IDC_PRT_HELP)
	bool ShowHelp(HWND hDlg, int buttonId)
	{
		std::string text;
		for (const HelpTopic& t : g_helpTopics)
		{
			if (buttonId == IDC_PRT_HELP)
			{
				if (!text.empty()) text += "\r\n\r\n";
				text += t.text;
			}
			else if (buttonId == t.buttonId)
			{
				if (!text.empty()) text += "\r\n\r\n";
				text += t.text;
			}
		}
		if (text.empty())
			return false;
		DialogBoxParamW(GetFrame().g_hInstance, MAKEINTRESOURCEW(IDD_PRINTER_HELP), hDlg, HelpDlgProc, (LPARAM)text.c_str());
		return true;
	}

	int CALLBACK BrowseCallback(HWND hwnd, UINT msg, LPARAM, LPARAM lpData)
	{
		if (msg == BFFM_INITIALIZED && lpData)
			SendMessageA(hwnd, BFFM_SETSELECTIONA, TRUE, lpData);
		return 0;
	}

	void BrowseFolder(HWND hDlg)
	{
		const std::string current = GetText(hDlg, IDC_PRT_FOLDER);
		BROWSEINFOA bi = {0};
		bi.hwndOwner = hDlg;
		bi.lpszTitle = "Choose the folder where printouts will be saved";
		bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
		bi.lpfn = BrowseCallback;
		bi.lParam = (LPARAM)current.c_str();
		LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
		if (pidl)
		{
			char path[MAX_PATH];
			if (SHGetPathFromIDListA(pidl, path))
				SetDlgItemTextA(hDlg, IDC_PRT_FOLDER, path);
			CoTaskMemFree(pidl);
		}
	}

	// Windows font list. Only the typeface matters: the printer sets the size and the style
	void ChooseWindowsFont(HWND hDlg)
	{
		LOGFONTA lf = {0};
		lf.lfHeight = -16;	// for the sample shown by the dialog
		lf.lfWeight = FW_NORMAL;
		lf.lfCharSet = ANSI_CHARSET;
		strncpy_s(lf.lfFaceName, GetText(hDlg, IDC_PRT_STYLE_FONT).c_str(), _TRUNCATE);
		CHOOSEFONTA cf = {0};
		cf.lStructSize = sizeof(cf);
		cf.hwndOwner = hDlg;
		cf.lpLogFont = &lf;
		cf.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_SCALABLEONLY | CF_SCRIPTSONLY | CF_NOVERTFONTS
			| CF_FORCEFONTEXIST | CF_NOSCRIPTSEL;
		if (ChooseFontA(&cf) && lf.lfFaceName[0])
			SetDlgItemTextA(Owner(hDlg, IDC_PRT_STYLE_FONT), IDC_PRT_STYLE_FONT, lf.lfFaceName);
	}

	//-----------------------------------------------------------------------
	// Tabs

	INT_PTR CALLBACK PageDlgProc(HWND hPage, UINT message, WPARAM wparam, LPARAM lparam)
	{
		switch (message)
		{
		case WM_INITDIALOG:
			return FALSE;
		case WM_COMMAND:
			// The settings dialog handles the controls of its pages
			SendMessageW(GetParent(hPage), WM_COMMAND, wparam, lparam);
			return TRUE;
		}
		return FALSE;
	}

	void ShowTab(int tab)
	{
		for (int i = 0; i < TAB_NUM; i++)
			if (g_pages[i])
				ShowWindow(g_pages[i], i == tab ? SW_SHOW : SW_HIDE);
	}

	void CreateTabs(HWND hDlg)
	{
		HWND tabs = GetDlgItem(hDlg, IDC_PRT_TABS);
		const char* const names[TAB_NUM] = { "Paper", "Font Style" };
		const int pageIds[TAB_NUM] = { IDD_PRINTER_PAGE_PAPER, IDD_PRINTER_PAGE_STYLE };

		for (int i = 0; i < TAB_NUM; i++)
		{
			TCITEMA item = {0};
			item.mask = TCIF_TEXT;
			item.pszText = (LPSTR)names[i];
			SendMessageA(tabs, TCM_INSERTITEMA, i, (LPARAM)&item);
		}

		RECT rc;
		GetWindowRect(tabs, &rc);
		MapWindowPoints(NULL, hDlg, (POINT*)&rc, 2);
		SendMessageW(tabs, TCM_ADJUSTRECT, FALSE, (LPARAM)&rc);

		// Page background like the tab (visual styles)
		typedef HRESULT (WINAPI *EnableThemeDialogTextureFn)(HWND, DWORD);
		const DWORD ETDT_ENABLETAB_ = 6;
		HMODULE uxtheme = GetModuleHandleA("uxtheme.dll");
		EnableThemeDialogTextureFn enableTexture = uxtheme ? (EnableThemeDialogTextureFn)GetProcAddress(uxtheme, "EnableThemeDialogTexture") : NULL;

		// The pages go right before the tab control: tab order and drawing (the tab control clips them)
		HWND after = GetDlgItem(hDlg, IDC_PRT_WINDLG);
		for (int i = 0; i < TAB_NUM; i++)
		{
			g_pages[i] = CreateDialogParamW(GetFrame().g_hInstance, MAKEINTRESOURCEW(pageIds[i]), hDlg, PageDlgProc, 0);
			if (!g_pages[i])
				continue;
			if (enableTexture)
				enableTexture(g_pages[i], ETDT_ENABLETAB_);
			SetWindowPos(g_pages[i], after, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, SWP_NOACTIVATE);
			after = g_pages[i];
		}
		SendMessageW(tabs, TCM_SETCURSEL, 0, 0);
		ShowTab(0);
	}

	INT_PTR CALLBACK SettingsDlgProc(HWND hDlg, UINT message, WPARAM wparam, LPARAM lparam)
	{
		SettingsDlgState* state = (SettingsDlgState*)GetWindowLongPtr(hDlg, DWLP_USER);

		switch (message)
		{
		case WM_INITDIALOG:
			state = (SettingsDlgState*)lparam;
			SetWindowLongPtr(hDlg, DWLP_USER, (LONG_PTR)state);
			state->updating = true;
			SendDlgItemMessageA(hDlg, IDC_PRT_SEPARATOR, EM_LIMITTEXT, 1, 0);
			SendDlgItemMessageA(hDlg, IDC_PRT_SEQ_DIGITS, EM_LIMITTEXT, 1, 0);
			SendDlgItemMessageA(hDlg, IDC_PRT_SEQ_START, EM_LIMITTEXT, 9, 0);
			CreateTabs(hDlg);
			SettingsToDialog(hDlg, state->settings);
			SetupExampleButtons(hDlg, state);
			state->updating = false;
			UpdateDialogState(hDlg);
			return TRUE;

		case WM_TIMER:
			if (wparam == kCopiedTimer)
			{
				KillTimer(hDlg, kCopiedTimer);
				SetDlgItemTextW(hDlg, IDC_PRT_EXAMPLE_COPY, kGlyphCopy);
				return TRUE;
			}
			break;

		case WM_NOTIFY:
			if (((NMHDR*)lparam)->idFrom == IDC_PRT_TABS && ((NMHDR*)lparam)->code == TCN_SELCHANGE)
			{
				ShowTab((int)SendDlgItemMessageW(hDlg, IDC_PRT_TABS, TCM_GETCURSEL, 0, 0));
				return TRUE;
			}
			break;

		case WM_DESTROY:
			for (HWND& page : g_pages)
				page = NULL;	// destroyed with the dialog
			if (state)
			{
				KillTimer(hDlg, kCopiedTimer);
				if (state->tooltip)
					DestroyWindow(state->tooltip);
				state->tooltip = NULL;
				if (state->iconFont)
					DeleteObject(state->iconFont);
				state->iconFont = NULL;
			}
			break;

		case WM_COMMAND:
			switch (LOWORD(wparam))
			{
			case IDOK:
				{
					PrintSettings s = state->settings;
					DialogToSettings(hDlg, s);
					if (s.destination != DEST_WINDOWS)
					{
						if (!s.formatPDF && !s.formatPRN && !s.formatTXT)
						{
							MessageBoxText(hDlg, "Check at least one file format (.PDF, .PRN or .TXT).", MB_ICONWARNING | MB_OK);
							return TRUE;
						}
						if (s.folder.empty())
						{
							MessageBoxText(hDlg, "Enter the folder where the files will be saved.", MB_ICONWARNING | MB_OK);
							return TRUE;
						}
					}
					GetPrintSettings() = s;
					s.Save();
					EndDialog(hDlg, IDOK);
				}
				return TRUE;

			case IDCANCEL:
				EndDialog(hDlg, IDCANCEL);
				return TRUE;

			case IDC_PRT_DEFAULTS:
				if (MessageBoxText(hDlg, "Restore all printer options to their default values?", MB_ICONQUESTION | MB_YESNO) == IDYES)
				{
					PrintSettings def;
					state->updating = true;
					SettingsToDialog(hDlg, def);
					state->settings.printerModel = def.printerModel;
					state->updating = false;
					UpdateDialogState(hDlg);
				}
				return TRUE;

			case IDC_PRT_MODEL:
				if (HIWORD(wparam) == CBN_SELCHANGE)
				{
					OnModelChanged(hDlg, state->settings);
					UpdateDialogState(hDlg);
				}
				return TRUE;

			case IDC_PRT_STYLE_CHOOSE:
				ChooseWindowsFont(hDlg);
				return TRUE;

			case IDC_PRT_FOLDER_BROWSE:
				BrowseFolder(hDlg);
				UpdateDialogState(hDlg);
				return TRUE;

			case IDC_PRT_EXAMPLE_COPY:
				if (!g_examplePath.empty())
				{
					CopyToClipboard(hDlg, g_examplePath);
					SetDlgItemTextW(hDlg, IDC_PRT_EXAMPLE_COPY, kGlyphDone);	// shows a check mark for a moment
					SetTimer(hDlg, kCopiedTimer, 1500, NULL);
				}
				return TRUE;

			case IDC_PRT_EXAMPLE_OPEN:
				if (!g_exampleFolder.empty())
					OpenFolderInExplorer(g_exampleFolder);
				return TRUE;

			default:
				if (HIWORD(wparam) == BN_CLICKED && ShowHelp(hDlg, LOWORD(wparam)))
					return TRUE;
				if (state && !state->updating &&
					(HIWORD(wparam) == BN_CLICKED || HIWORD(wparam) == EN_CHANGE || HIWORD(wparam) == CBN_SELCHANGE))
				{
					UpdateDialogState(hDlg);
				}
				return FALSE;
			}

		case WM_CLOSE:
			EndDialog(hDlg, IDCANCEL);
			return TRUE;

		}
		return FALSE;
	}
}

void ShowPrinterSettingsDialog(HWND parent)
{
	SettingsDlgState state;
	state.settings = GetPrintSettings();
	DialogBoxParamW(GetFrame().g_hInstance, MAKEINTRESOURCEW(IDD_WINPRINTER), parent, SettingsDlgProc, (LPARAM)&state);
}

//===========================================================================
// Pre-print window

namespace
{
	std::deque<PrintJob*> g_pendingJobs;
	bool g_processingPending = false;

	INT_PTR CALLBACK JobDlgProc(HWND hDlg, UINT message, WPARAM wparam, LPARAM lparam)
	{
		PrintJob* job = (PrintJob*)GetWindowLongPtr(hDlg, DWLP_USER);

		switch (message)
		{
		case WM_INITDIALOG:
			{
				job = (PrintJob*)lparam;
				SetWindowLongPtr(hDlg, DWLP_USER, (LONG_PTR)job);
				const std::string info = StrFormat("\"%s\" finished printing (%u bytes).\nCheck the details and confirm the print job.",
					job->programName.c_str(), (unsigned)job->data.size());
				SetText(hDlg, IDC_PRT_JOB_INFO, info);
				SetDlgItemTextA(hDlg, IDC_PRT_JOB_NAME, job->typedName.c_str());
				Enable(hDlg, IDC_PRT_JOB_NAME, job->settings.nameMode != NAME_APP);
				FillPaperCombo(hDlg, IDC_PRT_JOB_PAPER, job->settings.printerModel, job->paper);
				FillStyleCombo(hDlg, IDC_PRT_JOB_STYLE, job->style);
				SetForegroundWindow(hDlg);
			}
			return TRUE;

		case WM_COMMAND:
			switch (LOWORD(wparam))
			{
			case IDOK:
				job->typedName = GetText(hDlg, IDC_PRT_JOB_NAME);
				job->paper = GetPaperSel(hDlg, IDC_PRT_JOB_PAPER);
				job->style = (TextStyle)GetComboSel(hDlg, IDC_PRT_JOB_STYLE);
				EndDialog(hDlg, IDOK);
				return TRUE;
			case IDCANCEL:
				EndDialog(hDlg, IDCANCEL);
				return TRUE;
			}
			return FALSE;

		case WM_CLOSE:
			EndDialog(hDlg, IDCANCEL);
			return TRUE;
		}
		return FALSE;
	}

	// The last paper/style chosen is remembered (used when the mode is "last used")
	void RememberChoices(const PrintJob& job)
	{
		PrintSettings& s = GetPrintSettings();
		if (s.paperLast != job.paper || s.styleLast != job.style)
		{
			s.paperLast = job.paper;
			s.styleLast = job.style;
			s.Save();
		}
	}
}

void OnJobFinished(PrintJob* job)
{
	if (!job->settings.askBeforePrint)
	{
		RememberChoices(*job);
		SpoolerSubmit(job);
		return;
	}

	g_pendingJobs.push_back(job);
	PostMessage(GetFrame().g_hFrameWindow, WM_USER_PRINTJOB, 0, 0);
}

void ProcessPendingJobs(HWND hFrame)
{
	if (g_processingPending)
		return;	// re-entrancy guard (a message posted while the window is open)
	g_processingPending = true;

	while (!g_pendingJobs.empty())
	{
		PrintJob* job = g_pendingJobs.front();
		g_pendingJobs.pop_front();

		const INT_PTR res = DialogBoxParamW(GetFrame().g_hInstance, MAKEINTRESOURCEW(IDD_PRINTER_JOB), hFrame, JobDlgProc, (LPARAM)job);
		if (res == IDOK)
		{
			RememberChoices(*job);
			SpoolerSubmit(job);
		}
		else
		{
			delete job;
		}
	}

	g_processingPending = false;
}

}	// namespace Printer
