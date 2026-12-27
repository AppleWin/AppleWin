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

/* Description: Print job output: file naming, PDF/PRN/TXT writers, Windows printing and background spooler
 *
 * Author: Various
 *
 */

#include "StdAfx.h"

#include "PrintOutput.h"

#include "../StrFormat.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <regex>
#include <thread>

#include <shellapi.h>
#include <shlobj.h>
#include <winspool.h>
#include "zlib.h"

#pragma comment(lib, "winspool.lib")

namespace Printer
{

//===========================================================================
// Naming

// Replace characters that Windows does not allow in file names
static std::string SanitizeChars(const std::string& name)
{
	std::string out;
	for (char c : name)
	{
		const unsigned char uc = (unsigned char)c;
		if (uc < 32 || strchr("\\/:*?\"<>|", c))
			out.push_back('-');
		else
			out.push_back(c);
	}
	return out;
}

std::string SanitizeFileName(const std::string& name)
{
	std::string out = SanitizeChars(name);
	// Windows does not allow trailing dots/spaces
	while (!out.empty() && (out.back() == '.' || out.back() == ' '))
		out.pop_back();
	return out;
}

std::string FormatDate(const SYSTEMTIME& st)
{
	char date[64] = "", time[64] = "";
	GetDateFormatA(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &st, NULL, date, sizeof(date));
	GetTimeFormatA(LOCALE_USER_DEFAULT, TIME_FORCE24HOURFORMAT, &st, NULL, time, sizeof(time));
	std::string s = std::string(date) + " " + time;
	for (char& c : s)
		if (c == '/' || c == ':' || c == '\\' || c == '.')
			c = '-';
	return s;
}

namespace
{
	enum TokenType { TOK_TEXT, TOK_DATE, TOK_SEQ };
	struct Token
	{
		TokenType type;
		std::string text;
	};

	std::string BaseName(const PrintSettings& s, const std::string& programName, const std::string& typedName)
	{
		const std::string app = programName.empty() ? "AppleWin" : programName;
		const std::string typed = typedName.empty() ? "Printout" : typedName;
		switch (s.nameMode)
		{
		case NAME_TYPED: return typed;
		case NAME_APP_TYPED: return app + s.separator + typed;
		default: return app;
		}
	}

	std::vector<Token> BuildTokens(const PrintSettings& s, const std::string& programName, const std::string& typedName, const SYSTEMTIME& st)
	{
		std::vector<Token> affix;
		if (s.affixMode != AFFIX_NONE)
		{
			if (s.affixDate) affix.push_back({ TOK_DATE, FormatDate(st) });
			if (s.affixText && !s.affixTextValue.empty()) affix.push_back({ TOK_TEXT, s.affixTextValue });
			if (s.affixSeq) affix.push_back({ TOK_SEQ, "" });
		}

		std::vector<Token> tokens;
		const Token base = { TOK_TEXT, BaseName(s, programName, typedName) };
		const Token sep = { TOK_TEXT, s.separator };

		if (affix.empty())
		{
			tokens.push_back(base);
			return tokens;
		}

		std::vector<Token> affixJoined;
		for (size_t i = 0; i < affix.size(); i++)
		{
			if (i) affixJoined.push_back(sep);
			affixJoined.push_back(affix[i]);
		}

		if (s.affixMode == AFFIX_PREFIX)
		{
			tokens = affixJoined;
			tokens.push_back(sep);
			tokens.push_back(base);
		}
		else
		{
			tokens.push_back(base);
			tokens.push_back(sep);
			tokens.insert(tokens.end(), affixJoined.begin(), affixJoined.end());
		}
		return tokens;
	}

	std::string FormatSeq(long long seq, UINT digits)
	{
		return StrFormat("%0*lld", (int)digits, seq);
	}

	std::string RegexEscape(const std::string& s)
	{
		std::string out;
		for (char c : s)
		{
			if (strchr(".^$|()[]{}*+?\\", c))
				out.push_back('\\');
			out.push_back(c);
		}
		return out;
	}

	bool FileExists(const std::string& path)
	{
		return GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES;
	}

	bool EnsureFolder(const std::string& folder, std::string& error)
	{
		const DWORD attr = GetFileAttributesA(folder.c_str());
		if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY))
			return true;
		const int res = SHCreateDirectoryExA(NULL, folder.c_str(), NULL);
		if (res == ERROR_SUCCESS || res == ERROR_ALREADY_EXISTS || res == ERROR_FILE_EXISTS)
			return true;
		error = "Could not create the folder:\n" + folder;
		return false;
	}
}

std::string BuildFileName(const PrintSettings& s, const std::string& programName, const std::string& typedName,
	const SYSTEMTIME& st, long long seq)
{
	std::string name;
	for (const Token& t : BuildTokens(s, programName, typedName, st))
	{
		if (t.type == TOK_SEQ)
			name += seq < 0 ? std::string(s.seqDigits, '#') : FormatSeq(seq, s.seqDigits);
		else
			name += t.text;
	}
	name = SanitizeFileName(name);
	if (name.empty())
		name = "AppleWin";
	return name;
}

std::vector<OutputTarget> GetOutputTargets(const PrintSettings& s, const std::string& programName)
{
	std::vector<OutputTarget> targets;
	std::string base = s.folder;
	while (!base.empty() && (base.back() == '\\' || base.back() == '/'))
		base.pop_back();
	if (s.subfolderPerProgram)
	{
		std::string prog = SanitizeFileName(programName.empty() ? "AppleWin" : programName);
		if (prog.empty()) prog = "AppleWin";
		base += "\\" + prog;
	}

	const int count = (s.formatPDF ? 1 : 0) + (s.formatPRN ? 1 : 0) + (s.formatTXT ? 1 : 0);
	const bool useSub = count > 1;
	if (s.formatPDF) targets.push_back({ "pdf", useSub ? base + "\\PDF" : base });
	if (s.formatPRN) targets.push_back({ "prn", useSub ? base + "\\PRN" : base });
	if (s.formatTXT) targets.push_back({ "txt", useSub ? base + "\\TXT" : base });
	return targets;
}

long long FindNextSequence(const PrintSettings& s, const std::string& programName, const std::string& typedName,
	const std::vector<OutputTarget>& targets)
{
	long long next = s.seqStart;
	if (!s.affixSeq || s.affixMode == AFFIX_NONE)
		return next;

	SYSTEMTIME st = {0};
	std::string pattern = "^";
	for (const Token& t : BuildTokens(s, programName, typedName, st))
	{
		if (t.type == TOK_SEQ) pattern += "(\\d+)";
		else if (t.type == TOK_DATE) pattern += ".+?";
		else pattern += RegexEscape(SanitizeChars(t.text));	// no trimming: the separator may be a space
	}
	// optional " (n)" (name clash) and "_n" (page number of a multi-page PDF)
	pattern += "(?: \\(\\d+\\))?(?:_\\d+)?\\.(pdf|prn|txt)$";

	std::regex re;
	try { re = std::regex(pattern, std::regex::icase); }
	catch (...) { return next; }

	for (const OutputTarget& t : targets)
	{
		WIN32_FIND_DATAA fd;
		HANDLE h = FindFirstFileA((t.folder + "\\*.*").c_str(), &fd);
		if (h == INVALID_HANDLE_VALUE)
			continue;
		do
		{
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				continue;
			std::smatch m;
			const std::string fn = fd.cFileName;
			if (std::regex_match(fn, m, re) && m.size() > 1)
			{
				const long long v = _atoi64(m[1].str().c_str());
				if (v + 1 > next) next = v + 1;
			}
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}
	return next;
}

//===========================================================================
// Writers

bool WriteBinary(const std::string& path, const void* data, size_t size, std::string& error, bool append)
{
	FILE* f = NULL;
	if (fopen_s(&f, path.c_str(), append ? "ab" : "wb") != 0 || !f)
	{
		error = "Could not save the file:\n" + path;
		return false;
	}
	const size_t written = size ? fwrite(data, 1, size, f) : 0;
	fclose(f);
	if (written != size)
	{
		error = "Error writing the file:\n" + path;
		return false;
	}
	return true;
}

namespace
{
	std::string PdfEscape(const std::string& s)
	{
		std::string out;
		for (char c : s)
		{
			if (c == '(' || c == ')' || c == '\\') out.push_back('\\');
			out.push_back(c);
		}
		return out;
	}
}

bool WritePdf(const RenderResult& r, const std::string& path, const std::string& title, std::string& error, int firstPage, int pageCount)
{
	if (pageCount < 0 || firstPage + pageCount > (int)r.pages.size())
		pageCount = (int)r.pages.size() - firstPage;
	if (firstPage < 0 || pageCount <= 0)
		return true;

	std::string pdf;
	std::vector<size_t> offsets;	// offsets[i] = position of object i+1

	auto beginObj = [&](int num)
	{
		if ((int)offsets.size() < num) offsets.resize(num, 0);
		offsets[num - 1] = pdf.size();
		pdf += StrFormat("%d 0 obj\n", num);
	};

	pdf += "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";

	const int nPages = pageCount;
	// Objects: 1 catalog, 2 pages, 3 info, then per page: page, contents, image
	auto pageObj = [](int i) { return 4 + i * 3; };

	beginObj(1);
	pdf += "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";

	beginObj(2);
	pdf += "<< /Type /Pages /Kids [";
	for (int i = 0; i < nPages; i++)
	{
		pdf += StrFormat(" %d 0 R", pageObj(i));
	}
	pdf += StrFormat(" ] /Count %d >>\nendobj\n", nPages);

	SYSTEMTIME st;
	GetLocalTime(&st);
	beginObj(3);
	pdf += StrFormat("<< /Producer (AppleWin - Epson %s) /Creator (AppleWin) /CreationDate (D:%04d%02d%02d%02d%02d%02d) /Title (",
		r.model == PRINTER_FX100 ? "FX-100" : "FX-80",
		st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
	pdf += PdfEscape(title);
	pdf += ") >>\nendobj\n";

	const PaperSize ps = GetPaperSize(r.paper);
	const double wPt = ps.widthIn * 72.0;
	const double hPt = ps.heightIn * 72.0;

	for (int i = 0; i < nPages; i++)
	{
		const Page& page = *r.pages[firstPage + i];
		const int w = page.Width(), h = page.Height();
		const int rowBytes = (w + 7) / 8;

		// Pack rows (PDF rows are byte aligned, DIB rows are DWORD aligned)
		std::vector<BYTE> raw((size_t)rowBytes * h);
		for (int y = 0; y < h; y++)
			memcpy(&raw[(size_t)y * rowBytes], page.Bits() + (size_t)y * page.Stride(), rowBytes);

		uLongf compLen = compressBound((uLong)raw.size());
		std::vector<BYTE> comp(compLen);
		if (compress2(comp.data(), &compLen, raw.data(), (uLong)raw.size(), 9) != Z_OK)
		{
			error = "Error compressing the PDF page";
			return false;
		}

		beginObj(pageObj(i));
		pdf += StrFormat("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %.2f %.2f] /Resources << /XObject << /Im0 %d 0 R >> >> /Contents %d 0 R >>\nendobj\n",
			wPt, hPt, pageObj(i) + 2, pageObj(i) + 1);

		const std::string content = StrFormat("q 0 g %.2f 0 0 %.2f 0 0 cm /Im0 Do Q\n", wPt, hPt);
		beginObj(pageObj(i) + 1);
		pdf += StrFormat("<< /Length %d >>\nstream\n", (int)content.size());
		pdf += content;
		pdf += "endstream\nendobj\n";

		beginObj(pageObj(i) + 2);
		pdf += StrFormat("<< /Type /XObject /Subtype /Image /Width %d /Height %d /ImageMask true /Decode [1 0] /BitsPerComponent 1 /Filter /FlateDecode /Length %lu >>\nstream\n",
			w, h, (unsigned long)compLen);
		pdf.append((const char*)comp.data(), compLen);
		pdf += "\nendstream\nendobj\n";
	}

	const size_t xref = pdf.size();
	pdf += StrFormat("xref\n0 %d\n0000000000 65535 f \n", (int)offsets.size() + 1);
	for (size_t off : offsets)
	{
		pdf += StrFormat("%010zu 00000 n \n", off);
	}
	pdf += StrFormat("trailer\n<< /Size %d /Root 1 0 R /Info 3 0 R >>\nstartxref\n%zu\n%%%%EOF\n", (int)offsets.size() + 1, xref);

	return WriteBinary(path, pdf.data(), pdf.size(), error);
}

std::string GetDefaultPrinterName()
{
	char buf[512];
	DWORD size = sizeof(buf);
	return GetDefaultPrinterA(buf, &size) ? std::string(buf) : std::string();
}

std::vector<std::string> GetInstalledPrinters()
{
	std::vector<std::string> names;
	const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
	DWORD needed = 0, count = 0;
	EnumPrintersA(flags, NULL, 4, NULL, 0, &needed, &count);
	if (!needed)
		return names;
	std::vector<BYTE> buf(needed);
	if (!EnumPrintersA(flags, NULL, 4, buf.data(), needed, &needed, &count))
		return names;
	const PRINTER_INFO_4A* info = (const PRINTER_INFO_4A*)buf.data();
	for (DWORD i = 0; i < count; i++)
		if (info[i].pPrinterName)
			names.push_back(info[i].pPrinterName);
	return names;
}

namespace
{
	// The printer chosen in the settings, or the Windows default printer
	bool ResolvePrinter(const std::string& chosen, std::string& name, std::string& error)
	{
		if (chosen.empty())
		{
			name = GetDefaultPrinterName();
			if (name.empty())
			{
				error = "No default Windows printer is set.";
				return false;
			}
			return true;
		}

		HANDLE hPrinter = NULL;
		if (!OpenPrinterA((LPSTR)chosen.c_str(), &hPrinter, NULL))
		{
			error = "The printer chosen in the printer settings was not found:\n" + chosen;
			return false;
		}
		ClosePrinter(hPrinter);
		name = chosen;
		return true;
	}

	// Paper of the job in the printer settings: A1 and A0 have no Windows paper number
	bool PrinterHasPaper(const char* printerName, short number)
	{
		const int count = (int)DeviceCapabilitiesA(printerName, NULL, DC_PAPERS, NULL, NULL);
		if (count <= 0)
			return false;
		std::vector<WORD> papers(count);
		if (DeviceCapabilitiesA(printerName, NULL, DC_PAPERS, (LPSTR)papers.data(), NULL) <= 0)
			return false;
		return std::find(papers.begin(), papers.end(), (WORD)number) != papers.end();
	}

	void SetDevModePaper(DEVMODEA* dm, PaperType paper, const char* printerName)
	{
		if (paper == PAPER_FANFOLD && !PrinterHasPaper(printerName, DMPAPER_FANFOLD_US))
		{
			// Most printers can't take 14 7/8" paper: use their own paper on its side (the page is shrunk to fit)
			dm->dmFields |= DM_ORIENTATION;
			dm->dmOrientation = DMORIENT_LANDSCAPE;
			return;
		}

		short number = 0;
		switch (paper)
		{
		case PAPER_LETTER:	number = DMPAPER_LETTER; break;
		case PAPER_LEGAL:	number = DMPAPER_LEGAL; break;
		case PAPER_FANFOLD:	number = DMPAPER_FANFOLD_US; break;
		case PAPER_A4:		number = DMPAPER_A4; break;
		case PAPER_A5:		number = DMPAPER_A5; break;
		case PAPER_A3:		number = DMPAPER_A3; break;
		case PAPER_A2:		number = DMPAPER_A2; break;
		default:			break;
		}
		if (number)
		{
			dm->dmFields |= DM_PAPERSIZE;
			dm->dmFields &= ~(DM_PAPERWIDTH | DM_PAPERLENGTH);
			dm->dmPaperSize = number;
		}
		else
		{
			const PaperSize ps = GetPaperSize(paper);
			dm->dmFields |= DM_PAPERSIZE | DM_PAPERWIDTH | DM_PAPERLENGTH;
			dm->dmPaperSize = DMPAPER_USER;
			dm->dmPaperWidth = (short)std::lround(ps.widthIn * 254.0);	// tenths of a millimetre
			dm->dmPaperLength = (short)std::lround(ps.heightIn * 254.0);
		}
	}

	// DEVNAMES for the Print dialog, so that it starts on the given printer
	HGLOBAL MakeDevNames(const std::string& printer)
	{
		const size_t size = sizeof(DEVNAMES) + 1 + printer.size() + 1;
		HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size);
		if (!mem)
			return NULL;
		DEVNAMES* dn = (DEVNAMES*)GlobalLock(mem);
		dn->wDriverOffset = sizeof(DEVNAMES);			// empty string
		dn->wDeviceOffset = sizeof(DEVNAMES) + 1;
		dn->wOutputOffset = sizeof(DEVNAMES);			// empty string
		memcpy((char*)dn + dn->wDeviceOffset, printer.c_str(), printer.size() + 1);
		GlobalUnlock(mem);
		return mem;
	}
}

bool PrintToWindows(const RenderResult& r, const std::string& docName, const std::string& printer, bool showDialog, HWND owner,
	bool& cancelled, std::string& error)
{
	cancelled = false;
	if (r.pages.empty())
		return true;

	std::string resolved;
	if (!ResolvePrinter(printer, resolved, error))
		return false;
	char printerName[512];
	strncpy_s(printerName, resolved.c_str(), _TRUNCATE);

	// Request the paper size of the job
	std::vector<BYTE> devModeBuf;
	DEVMODEA* pDevMode = NULL;
	HANDLE hPrinter = NULL;
	if (OpenPrinterA(printerName, &hPrinter, NULL))
	{
		const LONG dmSize = DocumentPropertiesA(NULL, hPrinter, printerName, NULL, NULL, 0);
		if (dmSize > 0)
		{
			devModeBuf.resize(dmSize);
			pDevMode = (DEVMODEA*)devModeBuf.data();
			if (DocumentPropertiesA(NULL, hPrinter, printerName, pDevMode, NULL, DM_OUT_BUFFER) == IDOK)
			{
				SetDevModePaper(pDevMode, r.paper, printerName);
				DocumentPropertiesA(NULL, hPrinter, printerName, pDevMode, pDevMode, DM_IN_BUFFER | DM_OUT_BUFFER);
			}
			else
			{
				pDevMode = NULL;
			}
		}
		ClosePrinter(hPrinter);
	}

	HDC hdc = NULL;
	if (showDialog)
	{
		// Windows print dialog: choose printer, copies, properties. Starts with the
		// printer of the settings and the paper size of the job.
		PRINTDLGA pd = {0};
		pd.lStructSize = sizeof(pd);
		pd.hwndOwner = owner;
		pd.Flags = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE;
		pd.nCopies = 1;
		pd.hDevNames = MakeDevNames(printerName);
		if (pDevMode)
		{
			pd.hDevMode = GlobalAlloc(GMEM_MOVEABLE, devModeBuf.size());
			if (pd.hDevMode)
			{
				memcpy(GlobalLock(pd.hDevMode), devModeBuf.data(), devModeBuf.size());
				GlobalUnlock(pd.hDevMode);
			}
		}
		const bool ok = (PrintDlgA(&pd) != FALSE);
		if (pd.hDevMode) GlobalFree(pd.hDevMode);
		if (pd.hDevNames) GlobalFree(pd.hDevNames);
		if (!ok)
		{
			if (CommDlgExtendedError() == 0)
			{
				cancelled = true;	// user pressed Cancel
				return true;
			}
			error = "Error opening the Print dialog box.";
			return false;
		}
		hdc = pd.hDC;
	}
	else
	{
		hdc = CreateDCA("WINSPOOL", printerName, NULL, pDevMode);
	}
	if (!hdc)
	{
		error = std::string("Could not open the printer:\n") + printerName;
		return false;
	}

	DOCINFOA di = {0};
	di.cbSize = sizeof(di);
	di.lpszDocName = docName.c_str();
	if (StartDocA(hdc, &di) <= 0)
	{
		DeleteDC(hdc);
		error = std::string("The printer refused the job:\n") + printerName;
		return false;
	}

	const int dpiX = GetDeviceCaps(hdc, LOGPIXELSX);
	const int dpiY = GetDeviceCaps(hdc, LOGPIXELSY);
	const int printableW = GetDeviceCaps(hdc, HORZRES);
	const int printableH = GetDeviceCaps(hdc, VERTRES);

	struct
	{
		BITMAPINFOHEADER bmiHeader;
		RGBQUAD bmiColors[2];
	} bmi = {0};
	bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bmi.bmiHeader.biPlanes = 1;
	bmi.bmiHeader.biBitCount = 1;
	bmi.bmiHeader.biCompression = BI_RGB;
	bmi.bmiColors[0] = { 0xFF, 0xFF, 0xFF, 0 };
	bmi.bmiColors[1] = { 0x00, 0x00, 0x00, 0 };

	bool ok = true;
	for (const auto& pPage : r.pages)
	{
		const Page& page = *pPage;
		if (StartPage(hdc) <= 0) { ok = false; break; }

		bmi.bmiHeader.biWidth = page.Width();
		bmi.bmiHeader.biHeight = -page.Height();
		// Full page size in device pixels, then shrink (keeping proportions) to fit the
		// printable area so that nothing near the paper edges is lost
		// (A5, A3...A0: the page was laid out as A4 and is scaled to the paper)
		const double paperScale = GetPaperScale(r.paper);
		double destW = (double)page.Width() * dpiX / r.dpi * paperScale;
		double destH = (double)page.Height() * dpiY / r.dpi * paperScale;
		const double scale = (std::min)(1.0, (std::min)(printableW / destW, printableH / destH));
		destW *= scale;
		destH *= scale;
		const int destX = (int)((printableW - destW) / 2);
		const int destY = (int)((printableH - destH) / 2);

		SetStretchBltMode(hdc, HALFTONE);
		SetBrushOrgEx(hdc, 0, 0, NULL);
		StretchDIBits(hdc, destX, destY, (int)destW, (int)destH, 0, 0, page.Width(), page.Height(),
			page.Bits(), (BITMAPINFO*)&bmi, DIB_RGB_COLORS, SRCCOPY);

		if (EndPage(hdc) <= 0) { ok = false; break; }
	}

	if (ok)
		EndDoc(hdc);
	else
		AbortDoc(hdc);
	DeleteDC(hdc);

	if (!ok)
		error = std::string("Error printing to:\n") + printerName;
	return ok;
}

//===========================================================================
// Job processing

// TXT as the original AppleWin wrote it: the bytes received, with bit 7 removed
// (kept for the Pravets clones), control codes included.
static std::string LegacyText(const std::vector<BYTE>& data, bool keepBit7)
{
	std::string out;
	out.reserve(data.size());
	for (BYTE b : data)
		out.push_back((char)(keepBit7 ? b : (b & 0x7F)));
	return out;
}

// Sends the bytes received, unchanged (RAW), to a Windows printer: for a real
// dot-matrix printer that understands the Epson commands.
bool PrintRawToWindows(const std::vector<BYTE>& data, const std::string& docName, const std::string& printer, bool showDialog, HWND owner,
	bool& cancelled, std::string& error)
{
	cancelled = false;
	if (data.empty())
		return true;

	std::string printerName;
	if (!ResolvePrinter(printer, printerName, error))
		return false;
	if (showDialog)
	{
		PRINTDLGA pd = {0};
		pd.lStructSize = sizeof(pd);
		pd.hwndOwner = owner;
		pd.Flags = PD_NOPAGENUMS | PD_NOSELECTION | PD_HIDEPRINTTOFILE;
		pd.nCopies = 1;
		pd.hDevNames = MakeDevNames(printerName);
		printerName.clear();
		if (!PrintDlgA(&pd))
		{
			if (pd.hDevMode) GlobalFree(pd.hDevMode);
			if (pd.hDevNames) GlobalFree(pd.hDevNames);
			if (CommDlgExtendedError() == 0)
			{
				cancelled = true;
				return true;
			}
			error = "Error opening the Print dialog box.";
			return false;
		}
		if (pd.hDevNames)
		{
			const DEVNAMES* dn = (const DEVNAMES*)GlobalLock(pd.hDevNames);
			printerName = (const char*)dn + dn->wDeviceOffset;
			GlobalUnlock(pd.hDevNames);
			GlobalFree(pd.hDevNames);
		}
		if (pd.hDevMode) GlobalFree(pd.hDevMode);
	}
	if (printerName.empty())
	{
		error = "No default Windows printer is set.";
		return false;
	}

	HANDLE hPrinter = NULL;
	if (!OpenPrinterA((LPSTR)printerName.c_str(), &hPrinter, NULL))
	{
		error = std::string("Could not open the printer:\n") + printerName;
		return false;
	}

	DOC_INFO_1A di = {0};
	di.pDocName = (LPSTR)docName.c_str();
	di.pDatatype = (LPSTR)"RAW";
	bool ok = false;
	if (StartDocPrinterA(hPrinter, 1, (LPBYTE)&di))
	{
		if (StartPagePrinter(hPrinter))
		{
			DWORD written = 0;
			ok = WritePrinter(hPrinter, (LPVOID)data.data(), (DWORD)data.size(), &written) && written == data.size();
			EndPagePrinter(hPrinter);
		}
		EndDocPrinter(hPrinter);
	}
	ClosePrinter(hPrinter);

	if (!ok)
		error = std::string("The printer refused the original bytes (RAW):\n") + printerName + "\n\n"
			"This option is meant for real dot-matrix printers. PDF printers and printers with modern (XPS) drivers usually do not accept it.";
	return ok;
}

// Bytes of jobs that printed nothing (e.g. only setup commands sent before a long
// pause): they are kept and put in front of the next job, so that the printer state
// they set (line spacing, etc.) is not lost and no empty files are created.
// Only used by the spooler thread.
static std::vector<BYTE> g_carryOver;

bool ProcessJob(const PrintJob& job, std::string& error, std::vector<std::string>* writtenFiles)
{
	const PrintSettings& s = job.settings;

	std::vector<BYTE> data;
	data.swap(g_carryOver);
	data.insert(data.end(), job.data.begin(), job.data.end());

	RenderOptions opts;
	opts.paper = job.paper;
	opts.style = job.style;
	opts.fontName = s.windowsFont;
	opts.model = (PrinterModel)s.printerModel;
	opts.eightBit = s.eightBit;

	RenderResult result;
	Render(data, opts, result);

	if (result.pages.empty() && result.text.empty())
	{
		if (data.size() <= 64 * 1024)
			g_carryOver.swap(data);
		return true;	// nothing visible: nothing to save or print
	}

	const std::string title = BuildFileName(s, job.programName, job.typedName, job.time, -1);
	bool ok = true;

	const bool toFiles = (s.destination == DEST_FILES || s.destination == DEST_BOTH);
	const bool toWindows = (s.destination == DEST_WINDOWS || s.destination == DEST_BOTH);

	if (toFiles)
	{
		const std::vector<OutputTarget> targets = GetOutputTargets(s, job.programName);
		if (targets.empty())
		{
			error = "No file format is checked in the printer settings.";
			ok = false;
		}

		for (const OutputTarget& t : targets)
			if (!EnsureFolder(t.folder, error))
				return false;

		const long long seq = (s.affixSeq && s.affixMode != AFFIX_NONE) ? FindNextSequence(s, job.programName, job.typedName, targets) : -1;
		const std::string name = BuildFileName(s, job.programName, job.typedName, job.time, seq);
		const int nPages = (int)result.pages.size();
		const bool pdfSplit = s.pdfPagePerFile && nPages > 1;

		// "Append all to one file": PRN and TXT always go to the same file, named without additions
		auto isAppend = [&](const OutputTarget& t) { return s.appendSingleFile && t.ext != "pdf"; };
		PrintSettings plain = s;
		plain.affixMode = AFFIX_NONE;
		const std::string appendName = BuildFileName(plain, job.programName, job.typedName, job.time, -1);

		// File names of one target: name.ext, and name_2.pdf, name_3.pdf... for split PDFs
		auto filesOf = [&](const OutputTarget& t, const std::string& base)
		{
			std::vector<std::string> files;
			files.push_back(t.folder + "\\" + base + "." + t.ext);
			if (t.ext == "pdf" && pdfSplit)
				for (int p = 2; p <= nPages; p++)
					files.push_back(t.folder + "\\" + base + "_" + std::to_string(p) + "." + t.ext);
			return files;
		};

		// Never overwrite: if any file exists, add " (n)" to all
		std::string finalName = name;
		for (int n = 2; n < 10000; n++)
		{
			bool clash = false;
			for (const OutputTarget& t : targets)
				if (!isAppend(t))
				for (const std::string& f : filesOf(t, finalName))
					if (FileExists(f)) { clash = true; break; }
			if (!clash) break;
			finalName = name + " (" + std::to_string(n) + ")";
		}

		for (const OutputTarget& t : targets)
		{
			const bool append = isAppend(t);
			const std::vector<std::string> files = filesOf(t, append ? appendName : finalName);
			if (t.ext == "pdf")
			{
				if (pdfSplit)
				{
					for (int p = 0; p < nPages; p++)
					{
						if (!WritePdf(result, files[p], title, error, p, 1)) { ok = false; break; }
						if (writtenFiles) writtenFiles->push_back(files[p]);
					}
				}
				else if (nPages)
				{
					if (!WritePdf(result, files[0], title, error)) ok = false;
					else if (writtenFiles) writtenFiles->push_back(files[0]);
				}
			}
			else if (t.ext == "prn")
			{
				if (!WriteBinary(files[0], data.data(), data.size(), error, append)) ok = false;
				else if (writtenFiles) writtenFiles->push_back(files[0]);
			}
			else
			{
				const std::string text = s.filterUnprintable ? result.text : LegacyText(data, s.convertEncoding);
				if (text.empty()) continue;
				if (!WriteBinary(files[0], text.data(), text.size(), error, append)) ok = false;
				else if (writtenFiles) writtenFiles->push_back(files[0]);
			}
		}
	}

	if (toWindows)
	{
		std::string err;
		bool cancelled = false;
		const bool printed = s.rawToPrinter
			? PrintRawToWindows(data, title, s.printerName, s.showWindowsPrintDialog, job.ownerWindow, cancelled, err)
			: PrintToWindows(result, title, s.printerName, s.showWindowsPrintDialog, job.ownerWindow, cancelled, err);
		if (!printed)
		{
			if (!error.empty()) error += "\n\n";
			error += err;
			ok = false;
		}
	}

	return ok;
}

//===========================================================================
// Explorer

namespace
{
	// COM for the shell calls; works whether the thread already has COM or not
	class ComScope
	{
	public:
		ComScope() : m_hr(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
		~ComScope() { if (SUCCEEDED(m_hr)) CoUninitialize(); }
	private:
		HRESULT m_hr;
	};

	std::string ParentFolder(const std::string& path)
	{
		const size_t pos = path.find_last_of("\\/");
		return pos == std::string::npos ? std::string() : path.substr(0, pos);
	}

	bool FolderExists(const std::string& path)
	{
		const DWORD attr = GetFileAttributesA(path.c_str());
		return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
	}
}

void ShowFilesInExplorer(const std::vector<std::string>& files)
{
	if (files.empty())
		return;

	ComScope com;
	const std::string folder = ParentFolder(files[0]);
	PIDLIST_ABSOLUTE folderPidl = ILCreateFromPathA(folder.c_str());
	if (!folderPidl)
		return;

	std::vector<PIDLIST_ABSOLUTE> items;
	std::vector<PCUITEMID_CHILD> children;
	for (const std::string& f : files)
	{
		if (_stricmp(ParentFolder(f).c_str(), folder.c_str()) != 0)
			continue;	// the other formats are in other folders
		PIDLIST_ABSOLUTE item = ILCreateFromPathA(f.c_str());
		if (!item)
			continue;
		items.push_back(item);
		children.push_back(ILFindLastID(item));
	}

	SHOpenFolderAndSelectItems(folderPidl, (UINT)children.size(), children.empty() ? NULL : children.data(), 0);

	for (PIDLIST_ABSOLUTE item : items)
		ILFree(item);
	ILFree(folderPidl);
}

void OpenFolderInExplorer(const std::string& folder)
{
	std::string path = folder;
	while (!path.empty() && (path.back() == '\\' || path.back() == '/'))
		path.pop_back();
	while (!path.empty() && !FolderExists(path))
		path = ParentFolder(path);
	if (path.empty())
		return;
	if (path.size() == 2 && path[1] == ':')
		path += "\\";	// drive root

	ComScope com;
	ShellExecuteA(NULL, "open", path.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

//===========================================================================
// Spooler

namespace
{
	class Spooler
	{
	public:
		static Spooler& Get()
		{
			static Spooler s;
			return s;
		}

		~Spooler()
		{
			Shutdown();	// a card swapped out without a restart may have left jobs
		}

		void Submit(PrintJob* job)
		{
			std::unique_lock<std::mutex> lock(m_mutex);
			m_queue.push_back(std::unique_ptr<PrintJob>(job));
			if (!m_thread.joinable())
			{
				m_stop = false;
				m_thread = std::thread(&Spooler::Worker, this);
			}
			m_cv.notify_one();
		}

		void Shutdown()
		{
			{
				std::unique_lock<std::mutex> lock(m_mutex);
				if (!m_thread.joinable())
					return;
				m_stop = true;
				m_cv.notify_one();
			}
			m_thread.join();
		}

	private:
		void Worker()
		{
			for (;;)
			{
				std::unique_ptr<PrintJob> job;
				{
					std::unique_lock<std::mutex> lock(m_mutex);
					m_cv.wait(lock, [this] { return m_stop || !m_queue.empty(); });
					if (m_queue.empty())
						return;	// stop requested and nothing left
					job = std::move(m_queue.front());
					m_queue.pop_front();
				}

				std::string error;
				bool ok = false;
				std::vector<std::string> written;
				try
				{
					ok = ProcessJob(*job, error, &written);
				}
				catch (const std::exception& e)
				{
					error = e.what();
				}
				if (job->settings.openFolderAfter && !written.empty())
					ShowFilesInExplorer(written);
				if (!ok && !error.empty())
					MessageBoxA(NULL, error.c_str(), "AppleWin - Printer", MB_ICONWARNING | MB_OK | MB_TOPMOST | MB_SETFOREGROUND);
			}
		}

		std::mutex m_mutex;
		std::condition_variable m_cv;
		std::deque<std::unique_ptr<PrintJob>> m_queue;
		std::thread m_thread;
		bool m_stop = false;
	};
}

void SpoolerSubmit(PrintJob* job)
{
	Spooler::Get().Submit(job);
}

void SpoolerShutdown()
{
	Spooler::Get().Shutdown();
}

}	// namespace Printer
