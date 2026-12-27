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

/* Description: Epson ESC/P (FX-80 class) printer emulation, rendering to page bitmaps
 *
 * Author: Various
 *
 */

#include "StdAfx.h"

#include "EpsonPrinter.h"
#include "FX80Font.h"

#include "../NTSC_CharSet.h"

#include <cmath>
#include <algorithm>
#include <map>

namespace Printer
{

//===========================================================================
// Paper

PaperSize GetPaperSize(PaperType paper)
{
	switch (paper)
	{
	case PAPER_A4:	return PaperSize{ 210.0 / 25.4, 297.0 / 25.4 };
	case PAPER_A5:	return PaperSize{ 148.0 / 25.4, 210.0 / 25.4 };
	case PAPER_A3:	return PaperSize{ 297.0 / 25.4, 420.0 / 25.4 };
	case PAPER_A2:	return PaperSize{ 420.0 / 25.4, 594.0 / 25.4 };
	case PAPER_A1:	return PaperSize{ 594.0 / 25.4, 841.0 / 25.4 };
	case PAPER_A0:	return PaperSize{ 841.0 / 25.4, 1189.0 / 25.4 };
	case PAPER_LEGAL:	return PaperSize{ 8.5, 14.0 };
	case PAPER_FANFOLD:	return PaperSize{ 14.875, 11.0 };
	default:		return PaperSize{ 8.5, 11.0 };
	}
}

const char* GetPaperName(PaperType paper)
{
	const char* const names[PAPER_NUM] = { "Carta", "A4", "A5", "A3", "A2", "A1", "A0", "Legal", "14 7/8 x 11" };
	return (paper >= 0 && paper < PAPER_NUM) ? names[paper] : names[0];
}

PaperType GetLayoutPaper(PaperType paper)
{
	// Letter, Legal (longer page) and 14 7/8" (wide page) are laid out as they are; the others as A4, then scaled
	return (paper == PAPER_LETTER || paper == PAPER_LEGAL || paper == PAPER_FANFOLD) ? paper : PAPER_A4;
}

bool IsPaperAvailable(int model, int paper)
{
	return paper != PAPER_FANFOLD || model == PRINTER_FX100;
}

PaperType GetAvailablePaper(int model, int paper)
{
	return IsPaperAvailable(model, paper) ? (PaperType)paper : PAPER_LETTER;
}

double GetPaperScale(PaperType paper)
{
	return GetPaperSize(paper).widthIn / GetPaperSize(GetLayoutPaper(paper)).widthIn;
}

//===========================================================================
// Page

Page::Page(int width, int height)
	: m_width(width), m_height(height), m_bits(NULL), m_hBitmap(NULL), m_hDC(NULL), m_hOldBitmap(NULL), m_hasInk(false)
{
	m_stride = ((width + 31) / 32) * 4;

	struct
	{
		BITMAPINFOHEADER bmiHeader;
		RGBQUAD bmiColors[2];
	} bmi = {0};
	bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bmi.bmiHeader.biWidth = width;
	bmi.bmiHeader.biHeight = -height;	// top-down
	bmi.bmiHeader.biPlanes = 1;
	bmi.bmiHeader.biBitCount = 1;
	bmi.bmiHeader.biCompression = BI_RGB;
	bmi.bmiColors[0] = { 0xFF, 0xFF, 0xFF, 0 };	// 0 = paper (white)
	bmi.bmiColors[1] = { 0x00, 0x00, 0x00, 0 };	// 1 = ink (black)

	void* bits = NULL;
	m_hBitmap = CreateDIBSection(NULL, (BITMAPINFO*)&bmi, DIB_RGB_COLORS, &bits, NULL, 0);
	if (!m_hBitmap || !bits)
		throw std::runtime_error("Printer: not enough memory for the page");
	m_bits = (BYTE*)bits;
	memset(m_bits, 0, (size_t)m_stride * height);
}

Page::~Page()
{
	if (m_hDC)
	{
		SelectObject(m_hDC, m_hOldBitmap);
		DeleteDC(m_hDC);
	}
	if (m_hBitmap)
		DeleteObject(m_hBitmap);
}

HDC Page::GetDC()
{
	if (!m_hDC)
	{
		m_hDC = CreateCompatibleDC(NULL);
		m_hOldBitmap = SelectObject(m_hDC, m_hBitmap);
		SetBkMode(m_hDC, TRANSPARENT);
		SetTextColor(m_hDC, RGB(0, 0, 0));
		SetTextAlign(m_hDC, TA_LEFT | TA_BASELINE | TA_NOUPDATECP);
	}
	return m_hDC;
}

//===========================================================================
// Interpreter

namespace
{
	class EpsonInterpreter
	{
	public:
		EpsonInterpreter(const RenderOptions& opts, RenderResult& result)
			: m_opts(opts), m_result(result)
		{
			const PaperType paper = GetAvailablePaper(opts.model, opts.paper);
			const PaperSize ps = GetPaperSize(GetLayoutPaper(paper));
			m_paperW = ps.widthIn;
			m_paperH = ps.heightIn;
			m_pagePxW = (int)std::lround(m_paperW * RASTER_DPI);
			m_pagePxH = (int)std::lround(m_paperH * RASTER_DPI);
			// FX-100 with narrow paper: the line ends at 80 columns, so that no text is lost at the paper edge
			m_wide = opts.model == PRINTER_FX100 && m_paperW >= CARRIAGE_WIDTH_FX100;
			m_carriageW = m_wide ? CARRIAGE_WIDTH_FX100 : CARRIAGE_WIDTH;
			m_leftOffset = (m_paperW - m_carriageW) / 2.0;
			if (m_leftOffset < 0) m_leftOffset = 0;
			m_result.dpi = RASTER_DPI;
			m_result.paper = paper;
			m_result.model = opts.model;
		}

		void Run(const std::vector<BYTE>& data)
		{
			m_data = &data;

			// Auto line feed: if the job never sends LF, treat each CR as CR+LF. The first pass draws
			// nothing: it only finds the real LFs (0x0A may also be a command parameter or graphics data)
			m_drawing = false;
			m_autoLF = false;
			Interpret();

			m_drawing = true;
			m_autoLF = !m_foundLF;
			Interpret();
			Finish();
		}

	private:
		void Interpret()
		{
			ResetPrinter();
			m_formTop = 0;
			m_vpos = 0;
			m_textLine.clear();
			m_textCR = false;
			m_result.text.clear();

			m_pos = 0;
			while (HasData())
			{
				const BYTE b = Next(false);
				Process(b);
			}
			FlushTextLine(false);
		}

		static constexpr double CARRIAGE_WIDTH = 8.0;			// 80 columns at 10 cpi
		static constexpr double CARRIAGE_WIDTH_FX100 = 13.6;	// 136 columns at 10 cpi
		static constexpr double APPLE40_HEIGHT = 1.0 / 8.0;		// same proportions as the 40 column screen
		static constexpr double APPLE80_HEIGHT = 1.0 / 6.0;		// taller and narrower: fills the line, as on the 80 column screen

		// --- input -----------------------------------------------------------

		bool HasData() const { return m_pos < m_data->size(); }

		// Command/text byte: always strip bit 7 (Apple II text has bit 7 set)
		BYTE Next(bool isParam)
		{
			if (!HasData()) return 0;
			BYTE b = (*m_data)[m_pos++];
			if (!isParam || !m_opts.eightBit)
				b &= 0x7F;
			return b;
		}

		// Graphics data byte: 8-bit only if enabled
		BYTE NextData()
		{
			if (!HasData()) return 0;
			BYTE b = (*m_data)[m_pos++];
			if (!m_opts.eightBit)
				b &= 0x7F;
			return b;
		}

		// --- state -----------------------------------------------------------

		void ResetPrinter()
		{
			m_hpos = 0;
			m_lineSpacing = 1.0 / 6.0;
			m_formLength = m_paperH;
			m_elite = m_condensed = m_expanded = m_expandedOneLine = false;
			m_emphasized = m_doubleStrike = m_italic = m_underline = false;
			m_leftMargin = 0;
			m_rightMargin = m_carriageW;
			m_tabCols.clear();
			for (int i = 8; i < 136; i += 8)
				m_tabCols.push_back(i);
			m_gfxModeK = 0; m_gfxModeL = 1; m_gfxModeY = 2; m_gfxModeZ = 3;
		}

		double CharWidth() const
		{
			double cpi = m_elite ? 12.0 : 10.0;
			if (m_condensed && !m_elite) cpi = 17.16;
			double w = 1.0 / cpi;
			if (m_expanded || m_expandedOneLine) w *= 2.0;
			return w;
		}

		// Characters per inch used by the margin commands
		double MarginCpi() const
		{
			if (m_elite) return 12.0;
			return (m_wide && m_condensed) ? 17.16 : 10.0;
		}

		// Column of ESC Q. Without 8-bit data, bit 7 is normally just the Apple II high bit; but on the
		// wide carriage 128-137 (132 and 136 columns) would become a useless margin of 0-9: keep them.
		int NextRightMargin()
		{
			const BYTE raw = HasData() ? (*m_data)[m_pos] : 0;
			const int n = Next(true);
			if (!m_wide)
				return n & 0x7F;
			return (raw >= 128 && raw <= 137) ? raw : n;
		}

		// --- control ---------------------------------------------------------

		void Process(BYTE b)
		{
			switch (b)
			{
			case 0x00: case 0x07: case 0x11: case 0x13: case 0x7F:
				return;
			case 0x08:	// BS
				m_hpos -= CharWidth();
				if (m_hpos < m_leftMargin) m_hpos = m_leftMargin;
				return;
			case 0x09:	// HT
				{
					const double cw = 1.0 / (m_elite ? 12.0 : (m_condensed ? 17.16 : 10.0));
					for (int col : m_tabCols)
					{
						const double x = m_leftMargin + col * cw;
						if (x > m_hpos + 1e-6)
						{
							m_hpos = x;
							while (m_textLine.size() < (size_t)col)
								m_textLine.push_back(' ');
							return;
						}
					}
				}
				return;
			case 0x0A:	// LF
				m_foundLF = true;
				LineFeed();
				return;
			case 0x0B:	// VT (treated as LF)
				LineFeed();
				return;
			case 0x0C:	// FF
				FormFeed();
				return;
			case 0x0D:	// CR
				CarriageReturn();
				if (m_autoLF) LineFeed();
				return;
			case 0x0E:	// SO: expanded for one line
				m_expandedOneLine = true;
				return;
			case 0x0F:	// SI: condensed
				m_condensed = true;
				return;
			case 0x12:	// DC2: cancel condensed
				m_condensed = false;
				return;
			case 0x14:	// DC4: cancel one-line expanded
				m_expandedOneLine = false;
				return;
			case 0x18:	// CAN
				return;
			case 0x1B:
				Escape();
				return;
			default:
				if (b >= 32 && b < 127)
					PrintChar(b);
				return;
			}
		}

		void CarriageReturn()
		{
			m_hpos = m_leftMargin;
			m_expandedOneLine = false;
			m_textCR = true;
		}

		void LineFeed()
		{
			m_vpos += m_lineSpacing;
			m_expandedOneLine = false;
			FlushTextLine(false);
		}

		void FormFeed()
		{
			m_hpos = m_leftMargin;
			m_expandedOneLine = false;
			// Next top-of-form
			const double rel = m_vpos - m_formTop;
			const double n = std::floor(rel / m_formLength + 1e-9) + 1;
			m_formTop += n * m_formLength;
			m_vpos = m_formTop;
			FlushTextLine(true);
		}

		void Escape()
		{
			const BYTE cmd = Next(false);
			switch (cmd)
			{
			case '@': ResetPrinter(); break;
			case '!':
				{
					const BYTE n = Next(true);
					m_elite = (n & 0x01) != 0;
					m_condensed = (n & 0x04) != 0;
					m_emphasized = (n & 0x08) != 0;
					m_doubleStrike = (n & 0x10) != 0;
					m_expanded = (n & 0x20) != 0;
					m_italic = (n & 0x40) != 0;
					m_underline = (n & 0x80) != 0;
				}
				break;
			case '-': m_underline = (Next(true) & 0x01) != 0; break;
			case 'W': m_expanded = (Next(true) & 0x01) != 0; break;
			case '4': m_italic = true; break;
			case '5': m_italic = false; break;
			case 'E': m_emphasized = true; break;
			case 'F': m_emphasized = false; break;
			case 'G': m_doubleStrike = true; break;
			case 'H': m_doubleStrike = false; break;
			case 'M': m_elite = true; break;
			case 'P': m_elite = false; break;
			case 'T': break;
			case 'O': break;
			case '0': m_lineSpacing = 1.0 / 8.0; break;
			case '1': m_lineSpacing = 7.0 / 72.0; break;
			case '2': m_lineSpacing = 1.0 / 6.0; break;
			case '3': m_lineSpacing = Next(true) / 216.0; break;
			case 'A': m_lineSpacing = (Next(true) & 0x7F) / 72.0; break;
			case 'J': m_vpos += Next(true) / 216.0; break;
			case 'j': m_vpos -= Next(true) / 216.0; if (m_vpos < 0) m_vpos = 0; break;
			case 'C':
				{
					const BYTE n = Next(true);
					if (n == 0)
					{
						const BYTE inches = Next(true);
						if (inches) m_formLength = inches;
					}
					else
					{
						m_formLength = n * m_lineSpacing;
					}
					m_formTop = m_vpos;
				}
				break;
			case 'l':
				{
					const bool atLineStart = m_hpos <= m_leftMargin + 1e-6;
					m_leftMargin = (Next(true) & 0x7F) / MarginCpi();
					if (m_leftMargin >= m_carriageW) m_leftMargin = 0;
					if (atLineStart) m_hpos = m_leftMargin;	// takes effect on this line
				}
				break;
			case 'Q':
				{
					m_rightMargin = NextRightMargin() / MarginCpi();
					if (m_rightMargin <= m_leftMargin || m_rightMargin > m_carriageW) m_rightMargin = m_carriageW;
				}
				break;
			case 'D':	// horizontal tabs, terminated by NUL
				m_tabCols.clear();
				while (HasData())
				{
					const BYTE n = Next(true);
					if (n == 0) break;
					if (m_tabCols.empty() || n > m_tabCols.back()) m_tabCols.push_back(n);
				}
				break;
			case 'B':	// vertical tabs, terminated by NUL
				while (HasData() && Next(true) != 0) {}
				break;
			case 'K': Graphics(m_gfxModeK); break;
			case 'L': Graphics(m_gfxModeL); break;
			case 'Y': Graphics(m_gfxModeY); break;
			case 'Z': Graphics(m_gfxModeZ); break;
			case '*': Graphics(Next(true)); break;
			case '^': Graphics9Pin(); break;
			case '?':
				{
					const BYTE which = Next(false);
					const BYTE mode = Next(true);
					switch (which)
					{
					case 'K': m_gfxModeK = mode; break;
					case 'L': m_gfxModeL = mode; break;
					case 'Y': m_gfxModeY = mode; break;
					case 'Z': m_gfxModeZ = mode; break;
					}
				}
				break;
			case '&':	// download characters: ESC & 0 n m {a d1..d11}...
				{
					Next(true);
					const BYTE first = Next(true);
					const BYTE last = Next(true);
					if (last >= first)
						for (int i = 0; i < (last - first + 1) * 12 && HasData(); i++)
							NextData();
				}
				break;
			case ':': Next(true); Next(true); Next(true); break;
			case '%': Next(true); Next(true); break;
			// single parameter commands that do not affect the rendered output
			case 'S': case 'N': case 'U': case 's': case 'x': case 'p': case 'k':
			case 'I': case 'R': case '/': case 'i': case 'r': case 't': case 'w':
			case 'a': case 'b': case 'm': case 'e': case 'f':
				Next(true);
				break;
			default:	// '<', '8', '9', '#', '=', '>', etc: no parameters
				break;
			}
		}

		// --- text ------------------------------------------------------------

		void PrintChar(BYTE c)
		{
			const double cw = CharWidth();
			if (m_hpos + cw > m_rightMargin + 1e-6)
			{
				// auto wrap
				CarriageReturn();
				LineFeed();
			}

			if (m_textCR)
			{
				// overprinting after CR without LF: keep text as is
				m_textCR = false;
			}
			m_textLine.push_back((char)c);

			const double x = m_leftOffset + m_hpos;
			if (m_drawing)
			{
				switch (m_opts.style)
				{
				case STYLE_WINFONT:	DrawCharFont(c, x, m_vpos, cw); break;
				case STYLE_APPLE40:	DrawCharApple(c, x, m_vpos, cw, APPLE40_HEIGHT); break;
				case STYLE_APPLE80:	DrawCharApple(c, x, m_vpos, cw, APPLE80_HEIGHT); break;
				default:			DrawCharDots(c, x, m_vpos, cw); break;
				}
			}

			m_hpos += cw;
		}

		void DrawCharDots(BYTE c, double x, double y, double cw)
		{
			// The FX-80 has its own dot patterns for italics
			const Glyph& g = (m_italic ? g_fx80Italic : g_fx80Regular)[c - 32];
			const double colPitch = cw / GLYPH_COLS;
			for (int r = 0; r < GLYPH_ROWS; r++)
			{
				WORD bits = g.rows[r];
				if (m_underline && r == GLYPH_ROWS - 1)
					bits = 0x0FFF;
				for (int col = 0; col < GLYPH_COLS; col++)
				{
					if (!(bits & (1 << col))) continue;
					const double dx = x + col * colPitch;
					const double dy = y + r / 72.0;
					DrawDot(dx, dy);
					if (m_expanded || m_expandedOneLine)
						DrawDot(dx + colPitch / 2, dy);	// expanded: each dot is printed twice
					if (m_emphasized && !m_condensed)
						DrawDot(dx + 1.0 / 240.0, dy);
					if (m_doubleStrike)
						DrawDot(dx, dy + 1.0 / 216.0);
				}
			}
		}

		// Characters of the Apple //e screen: 7x8 dots of the video ROM. The cell keeps the width of the
		// printer character, so the columns do not change; only the height differs from 40 to 80 columns.
		void DrawCharApple(BYTE c, double x, double y, double cw, double height)
		{
			const int COLS = 7, ROWS = 8;
			const unsigned char* rows = csbits_enhanced2e[0][c | 0x80];	// normal (not inverse) characters; bit 0 = leftmost dot
			height = (std::min)(height, (std::max)(m_lineSpacing, 0.1));	// lines closer together: do not overlap
			const double dotW = cw / COLS;
			const double dotH = height / ROWS;

			for (int r = 0; r < ROWS; r++)
			{
				const double y0 = y + r * dotH;
				const double shift = m_italic ? (ROWS / 2 - r) * dotW / 4 : 0.0;
				for (int col = 0; col < COLS; col++)
				{
					if (!(rows[r] & (1 << col))) continue;
					const double x0 = x + col * dotW + shift;
					const double bold = m_emphasized ? dotW / 2 : (m_doubleStrike ? dotW / 3 : 0.0);
					const double strike = m_doubleStrike ? dotH / 3 : 0.0;
					FillInk(x0, y0, x0 + dotW + bold, y0 + dotH + strike);
				}
			}
			if (m_underline)
				FillInk(x, y + 7.25 * dotH, x + cw, y + 7.75 * dotH);
		}

		void DrawCharFont(BYTE c, double x, double y, double cw)
		{
			// Baseline at the bottom of pin 7
			const double baseY = y + 7.0 / 72.0;
			const double absPx = baseY * RASTER_DPI;
			const int pageIdx = (int)(absPx / m_pagePxH);
			Page* page = GetPage(pageIdx);
			if (!page) return;

			const int cellPx = (int)std::lround(cw * RASTER_DPI);
			HDC hdc = page->GetDC();
			char ch = (char)c;
			int fontWidth = GetFontWidth(hdc, cellPx);
			HGDIOBJ old = SelectObject(hdc, GetFont(fontWidth));
			SIZE size = {0};
			GetTextExtentPoint32A(hdc, &ch, 1, &size);
			if (size.cx > cellPx)
			{
				// Wide character of a proportional font (M, W): narrow it to fit its column
				fontWidth = (std::max)(1, fontWidth * cellPx / (int)size.cx);
				SelectObject(hdc, GetFont(fontWidth));
				GetTextExtentPoint32A(hdc, &ch, 1, &size);
			}
			const int px = (int)std::lround(x * RASTER_DPI);
			const int py = (int)std::lround(absPx) - pageIdx * m_pagePxH;
			const int cx = px + (cellPx - (int)size.cx) / 2;	// centred in the column
			TextOutA(hdc, cx, py, &ch, 1);
			if (m_emphasized || m_doubleStrike)
				TextOutA(hdc, cx + 1, py, &ch, 1);
			SelectObject(hdc, old);
			if (m_underline)
			{
				// Underline at pin 9, like the real printer
				const int uy = (int)std::lround((y + 8.0 / 72.0) * RASTER_DPI) - pageIdx * m_pagePxH;
				RECT rc = { px, uy, px + cellPx, uy + 3 };
				FillRect(hdc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
			}
			if (c != ' ' || m_underline)
				page->MarkInk();
		}

		// Average character width to ask for, so that the font fills columns of cellPx
		int GetFontWidth(HDC hdc, int cellPx)
		{
			if (m_fontNaturalWidth == 0)
			{
				// Capitals up to 7 pins high: taller ones would be cut at the top of the page
				HGDIOBJ old = SelectObject(hdc, GetFont(0));
				GLYPHMETRICS gm = {0};
				const MAT2 identity = { {0, 1}, {0, 0}, {0, 0}, {0, 1} };
				const int capHeight = (int)std::lround(7.0 / 72.0 * RASTER_DPI);
				if (GetGlyphOutlineA(hdc, 'H', GGO_METRICS, &gm, 0, NULL, &identity) != GDI_ERROR && gm.gmptGlyphOrigin.y > capHeight)
				{
					m_fontHeight = m_fontHeight * capHeight / gm.gmptGlyphOrigin.y;
					SelectObject(hdc, old);
					DeleteFonts();
					old = SelectObject(hdc, GetFont(0));
				}
				TEXTMETRICA tm = {0};
				GetTextMetricsA(hdc, &tm);
				SelectObject(hdc, old);
				m_fontNaturalWidth = (std::max)(1, (int)tm.tmAveCharWidth);
				m_fontFixedPitch = (tm.tmPitchAndFamily & TMPF_FIXED_PITCH) == 0;	// (sic) the bit is set for variable pitch
			}
			if (m_fontFixedPitch)
				return (int)std::lround(cellPx * 0.98);
			// Proportional: keep the proportions of the font at 10 cpi
			return (std::max)(1, (int)std::lround(m_fontNaturalWidth * cellPx / (RASTER_DPI / 10.0)));
		}

		void DeleteFonts()
		{
			for (auto& f : m_fonts)
				DeleteObject(f.second);
			m_fonts.clear();
		}

		HFONT GetFont(int width)
		{
			const int key = width * 8 + (m_italic ? 1 : 0) + ((m_emphasized || m_doubleStrike) ? 4 : 0);
			auto it = m_fonts.find(key);
			if (it != m_fonts.end())
				return it->second;

			LOGFONTA lf = {0};
			lf.lfHeight = -m_fontHeight;
			lf.lfWidth = width;		// 0 = natural width
			lf.lfWeight = (m_emphasized || m_doubleStrike) ? FW_BOLD : FW_NORMAL;
			lf.lfItalic = m_italic;
			lf.lfCharSet = ANSI_CHARSET;
			lf.lfQuality = NONANTIALIASED_QUALITY;
			lf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;	// only used if the font is not installed
			strncpy_s(lf.lfFaceName, m_opts.fontName.empty() ? "Courier New" : m_opts.fontName.c_str(), _TRUNCATE);
			HFONT h = CreateFontIndirectA(&lf);
			m_fonts[key] = h;
			return h;
		}

		void FlushTextLine(bool formFeed)
		{
			m_result.text += m_textLine;
			m_result.text += "\r\n";
			if (formFeed)
				m_result.text += "\f";
			m_textLine.clear();
		}

		// --- graphics --------------------------------------------------------

		static double GraphicsDpi(BYTE mode)
		{
			switch (mode & 0x7F)
			{
			case 0: return 60;
			case 1: return 120;
			case 2: return 120;
			case 3: return 240;
			case 4: return 80;
			case 5: return 72;
			case 6: return 90;
			case 7: return 144;
			default: return 60;
			}
		}

		void Graphics(BYTE mode)
		{
			const int n1 = Next(true);
			const int n2 = Next(true);
			const int count = n1 + 256 * n2;
			const double dpi = GraphicsDpi(mode);
			const double x0 = m_leftOffset + m_hpos;
			for (int i = 0; i < count && HasData(); i++)
			{
				const BYTE col = NextData();
				const double x = x0 + i / dpi;
				if (!col) continue;
				for (int pin = 0; pin < 8; pin++)
					if (col & (0x80 >> pin))
						DrawDot(x, m_vpos + pin / 72.0);
			}
			m_hpos += count / dpi;
		}

		void Graphics9Pin()
		{
			const BYTE mode = Next(true);
			const int n1 = Next(true);
			const int n2 = Next(true);
			const int count = n1 + 256 * n2;
			const double dpi = (mode & 1) ? 120 : 60;
			const double x0 = m_leftOffset + m_hpos;
			for (int i = 0; i < count && HasData(); i++)
			{
				const BYTE hi = NextData();
				const BYTE lo = NextData();
				const double x = x0 + i / dpi;
				for (int pin = 0; pin < 8; pin++)
					if (hi & (0x80 >> pin))
						DrawDot(x, m_vpos + pin / 72.0);
				if (lo & 0x80)
					DrawDot(x, m_vpos + 8 / 72.0);
			}
			m_hpos += count / dpi;
		}

		// --- raster ----------------------------------------------------------

		Page* GetPage(int idx)
		{
			if (idx < 0) return NULL;
			if (idx > 2000) return NULL;	// safety limit
			while ((int)m_result.pages.size() <= idx)
				m_result.pages.push_back(std::unique_ptr<Page>(new Page(m_pagePxW, m_pagePxH)));
			return m_result.pages[idx].get();
		}

		// Draw a pin dot (1/72" diameter) centred horizontally at x, top at y (inches)
		void DrawDot(double xIn, double yIn)
		{
			if (!m_drawing) return;
			static const char* const DOT[5] = { ".XXX.", "XXXXX", "XXXXX", "XXXXX", ".XXX." };
			const int cx = (int)std::lround(xIn * RASTER_DPI) - 2;
			const int cy = (int)std::lround(yIn * RASTER_DPI);
			if (cx + 5 <= 0 || cx >= m_pagePxW) return;
			for (int r = 0; r < 5; r++)
			{
				const int absY = cy + r;
				const int pageIdx = absY / m_pagePxH;
				Page* page = GetPage(pageIdx);
				if (!page) continue;
				const int y = absY - pageIdx * m_pagePxH;
				for (int c = 0; c < 5; c++)
					if (DOT[r][c] == 'X')
						page->SetPixel(cx + c, y);
			}
		}

		// Fill a rectangle (inches)
		void FillInk(double x0In, double y0In, double x1In, double y1In)
		{
			const int x0 = (int)std::lround(x0In * RASTER_DPI);
			const int x1 = (int)std::lround(x1In * RASTER_DPI);
			const int y0 = (std::max)(0, (int)std::lround(y0In * RASTER_DPI));
			const int y1 = (int)std::lround(y1In * RASTER_DPI);
			if (x1 <= 0 || x0 >= m_pagePxW) return;
			for (int absY = y0; absY < y1; absY++)
			{
				const int pageIdx = absY / m_pagePxH;
				Page* page = GetPage(pageIdx);
				if (!page) return;
				for (int x = x0; x < x1; x++)
					page->SetPixel(x, absY - pageIdx * m_pagePxH);
			}
		}

		void Finish()
		{
			GdiFlush();
			DeleteFonts();
			// Drop trailing blank pages
			while (!m_result.pages.empty() && m_result.pages.back()->IsBlank())
				m_result.pages.pop_back();
			// Trim trailing empty lines / form feeds from the text
			std::string& t = m_result.text;
			while (!t.empty() && (t.back() == '\r' || t.back() == '\n' || t.back() == '\f' || t.back() == ' '))
				t.pop_back();
			if (!t.empty())
				t += "\r\n";
		}

		const RenderOptions& m_opts;
		RenderResult& m_result;
		const std::vector<BYTE>* m_data = NULL;
		size_t m_pos = 0;
		bool m_autoLF = false;
		bool m_foundLF = false;		// the job sends its own LFs
		bool m_drawing = false;		// false: first pass, nothing is drawn

		double m_paperW, m_paperH;
		int m_pagePxW, m_pagePxH;
		double m_leftOffset;
		bool m_wide = false;					// FX-100 carriage in use
		double m_carriageW = CARRIAGE_WIDTH;	// printable width (inches)

		double m_hpos = 0, m_vpos = 0;
		double m_lineSpacing = 1.0 / 6.0;
		double m_formLength = 11.0, m_formTop = 0;
		double m_leftMargin = 0, m_rightMargin = CARRIAGE_WIDTH;	// set by ResetPrinter
		std::vector<int> m_tabCols;
		bool m_elite = false, m_condensed = false, m_expanded = false, m_expandedOneLine = false;
		bool m_emphasized = false, m_doubleStrike = false, m_italic = false, m_underline = false;
		BYTE m_gfxModeK = 0, m_gfxModeL = 1, m_gfxModeY = 2, m_gfxModeZ = 3;

		std::string m_textLine;
		bool m_textCR = false;
		std::map<int, HFONT> m_fonts;
		int m_fontHeight = (int)(7.0 / 72.0 / 0.60 * RASTER_DPI + 0.5);	// Courier New: capitals ~ 7 pins high
		int m_fontNaturalWidth = 0;		// average width of the Windows font; 0 = not measured yet
		bool m_fontFixedPitch = true;
	};
}

void Render(const std::vector<BYTE>& data, const RenderOptions& opts, RenderResult& result)
{
	result.pages.clear();
	result.text.clear();
	EpsonInterpreter interp(opts, result);
	interp.Run(data);
}

}	// namespace Printer
