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

/* Description: Epson FX-80 printer emulation (text)
 *
 * Author: Various
 */

#include "StdAfx.h"

#include "EpsonPrinter.h"

#include "../NTSC_CharSet.h"

#include <cmath>

namespace Printer
{

//===========================================================================
// FX-80
//
// The commands are those of the FX-80, but the characters are those of the Apple //e screen (from the video ROM).
// All positions are in inches. The vertical position grows continuously (as on continuous paper).

class EpsonFX80
{
public:
	EpsonFX80(const std::vector<BYTE>& data, Pages& pages) :
		m_data(data),
		m_pages(pages),
		m_pos(0),
		m_draw(false),
		m_foundLineFeed(false),
		m_autoLineFeed(false),
		m_tooManyPages(false)
	{
	}

	bool Run();

private:
	static constexpr double LINE_WIDTH = 8.0;	// 80 columns at 10 cpi

	void Interpret();
	void ResetPrinter();
	BYTE GetNext();
	double GetCharsPerInch() const;
	void Control(BYTE c);
	void Escape();
	void HorizontalTab();
	void CarriageReturn();
	void LineFeed();
	void FormFeed();
	void SkipGraphics(UINT bytesPerColumn);
	void PrintChar(BYTE c);
	void PrintRect(double left, double top, double right, double bottom);

	const std::vector<BYTE>& m_data;
	Pages& m_pages;

	size_t m_pos;			// in m_data
	bool m_draw;
	bool m_foundLineFeed;
	bool m_autoLineFeed;	// CR = CR+LF
	bool m_tooManyPages;

	double m_x, m_y;
	double m_formTop, m_formLength;
	double m_lineSpacing;
	double m_leftMargin, m_rightMargin;
	std::vector<int> m_tabs;	// columns

	bool m_elite, m_condensed, m_expanded, m_expandedLine;
	bool m_emphasized, m_doubleStrike, m_italic, m_underline;
};

bool EpsonFX80::Run()
{
	// The Apple II normally sends CR only, but some programs send CR+LF.
	// So first interpret the job without drawing it, to find out if it has any LF.
	// NB. Just searching for 0x0A isn't enough, as it can also be the parameter of a command.
	Interpret();
	m_autoLineFeed = !m_foundLineFeed;

	m_draw = true;
	Interpret();

	while (!m_pages.empty() && m_pages.back()->IsBlank())
		m_pages.pop_back();

	return !m_tooManyPages;
}

void EpsonFX80::Interpret()
{
	m_pos = 0;
	m_y = 0;
	m_formTop = 0;
	ResetPrinter();

	while (m_pos < m_data.size() && !m_tooManyPages)
	{
		const BYTE c = GetNext();
		if (c < 0x20)
			Control(c);
		else if (c < 0x7F)
			PrintChar(c);
	}
}

// ESC @
void EpsonFX80::ResetPrinter()
{
	m_x = 0;
	m_formLength = PAPER_HEIGHT;
	m_lineSpacing = 1.0 / 6;
	m_leftMargin = 0;
	m_rightMargin = LINE_WIDTH;

	m_tabs.clear();
	for (int i = 8; i < 136; i += 8)
		m_tabs.push_back(i);

	m_elite = m_condensed = m_expanded = m_expandedLine = false;
	m_emphasized = m_doubleStrike = m_italic = m_underline = false;
}

// The Apple II sends text with bit 7 set, and its Parallel Interface Card passes only 7 bits
BYTE EpsonFX80::GetNext()
{
	return (m_pos < m_data.size()) ? (m_data[m_pos++] & 0x7F) : 0;
}

double EpsonFX80::GetCharsPerInch() const
{
	return m_elite ? 12.0 : m_condensed ? 17.16 : 10.0;
}

void EpsonFX80::Control(BYTE c)
{
	switch (c)
	{
	case 0x08:	// BS
		m_x = (std::max)(m_x - 1 / GetCharsPerInch(), m_leftMargin);
		break;
	case 0x09:	// HT
		HorizontalTab();
		break;
	case 0x0A:	// LF
		m_foundLineFeed = true;
		LineFeed();
		break;
	case 0x0B:	// VT (NB. vertical tabs aren't supported)
		LineFeed();
		break;
	case 0x0C:	// FF
		FormFeed();
		break;
	case 0x0D:	// CR
		CarriageReturn();
		if (m_autoLineFeed)
			LineFeed();
		break;
	case 0x0E:	// SO: expanded for one line
		m_expandedLine = true;
		break;
	case 0x0F:	// SI
		m_condensed = true;
		break;
	case 0x12:	// DC2
		m_condensed = false;
		break;
	case 0x14:	// DC4
		m_expandedLine = false;
		break;
	case 0x1B:	// ESC
		Escape();
		break;
	}
}

void EpsonFX80::Escape()
{
	const BYTE command = GetNext();
	switch (command)
	{
	case '@':
		ResetPrinter();
		break;

	// Text style
	case '!':
		{
			const BYTE style = GetNext();
			m_elite = (style & 0x01) != 0;
			m_condensed = (style & 0x04) != 0;
			m_emphasized = (style & 0x08) != 0;
			m_doubleStrike = (style & 0x10) != 0;
			m_expanded = (style & 0x20) != 0;
			m_italic = (style & 0x40) != 0;
		}
		break;
	case 'M': m_elite = true; break;
	case 'P': m_elite = false; break;
	case 'W': m_expanded = (GetNext() & 1) != 0; break;
	case 'E': m_emphasized = true; break;
	case 'F': m_emphasized = false; break;
	case 'G': m_doubleStrike = true; break;
	case 'H': m_doubleStrike = false; break;
	case '4': m_italic = true; break;
	case '5': m_italic = false; break;
	case '-': m_underline = (GetNext() & 1) != 0; break;

	// Line spacing and paper feed
	case '0': m_lineSpacing = 1.0 / 8; break;
	case '1': m_lineSpacing = 7.0 / 72; break;
	case '2': m_lineSpacing = 1.0 / 6; break;
	case '3': m_lineSpacing = GetNext() / 216.0; break;
	case 'A': m_lineSpacing = GetNext() / 72.0; break;
	case 'J': m_y += GetNext() / 216.0; break;
	case 'j': m_y = (std::max)(m_y - GetNext() / 216.0, 0.0); break;
	case 'C':	// form length: in lines, or 0 and inches
		{
			const BYTE lines = GetNext();
			const double length = lines ? lines * m_lineSpacing : GetNext();
			if (length > 0)
			{
				m_formLength = length;
				m_formTop = m_y;
			}
		}
		break;

	// Margins and tabs
	case 'l':
		{
			const bool startOfLine = m_x <= m_leftMargin;
			m_leftMargin = GetNext() / GetCharsPerInch();
			if (m_leftMargin >= m_rightMargin)
				m_leftMargin = 0;
			if (startOfLine)
				m_x = m_leftMargin;
		}
		break;
	case 'Q':
		m_rightMargin = GetNext() / GetCharsPerInch();
		if (m_rightMargin <= m_leftMargin || m_rightMargin > LINE_WIDTH)
			m_rightMargin = LINE_WIDTH;
		break;
	case 'D':	// columns, terminated by 0
		m_tabs.clear();
		while (const BYTE column = GetNext())
			m_tabs.push_back(column);
		break;
	case 'B':	// vertical tabs, terminated by 0 (not supported)
		while (GetNext())
			;
		break;

	// Graphics and user-defined characters: not supported yet, so skip their data
	case 'K': case 'L': case 'Y': case 'Z':
		SkipGraphics(1);
		break;
	case '*':
		GetNext();	// mode
		SkipGraphics(1);
		break;
	case '^':
		GetNext();	// mode
		SkipGraphics(2);
		break;
	case '&':
		{
			GetNext();
			const int first = GetNext();
			const int last = GetNext();
			for (int i = first; i <= last; i++)
				m_pos += 12;
		}
		break;

	// Commands that don't change the output: skip their parameters
	case ':':
		GetNext();
		// fall through
	case '%': case '?':
		GetNext();
		// fall through
	case 'I': case 'N': case 'R': case 'S': case 'U':
	case 'b': case 'i': case 'p': case 's':
		GetNext();
		break;
	}
}

void EpsonFX80::HorizontalTab()
{
	for (size_t i = 0; i < m_tabs.size(); i++)
	{
		const double x = m_leftMargin + m_tabs[i] / GetCharsPerInch();
		if (x > m_x + 0.001)
		{
			m_x = x;
			return;
		}
	}
}

void EpsonFX80::CarriageReturn()
{
	m_x = m_leftMargin;
	m_expandedLine = false;
}

void EpsonFX80::LineFeed()
{
	m_y += m_lineSpacing;
	m_expandedLine = false;
}

void EpsonFX80::FormFeed()
{
	const double forms = floor((m_y - m_formTop) / m_formLength + 0.0001) + 1;
	m_formTop += forms * m_formLength;
	m_y = m_formTop;
	CarriageReturn();
}

void EpsonFX80::SkipGraphics(UINT bytesPerColumn)
{
	const UINT low = GetNext();
	const UINT high = GetNext();
	m_pos += (low + 256 * high) * bytesPerColumn;
}

void EpsonFX80::PrintChar(BYTE c)
{
	const bool expanded = m_expanded || m_expandedLine;
	const double width = (expanded ? 2 : 1) / GetCharsPerInch();
	if (m_x + width > m_rightMargin + 0.001)
	{
		CarriageReturn();
		LineFeed();
	}

	if (m_draw)
	{
		// Same proportions as the 40 column screen, but less high if the lines are too close
		const int columns = 7;
		const int rows = 8;
		const double dotWidth = width / columns;
		const double dotHeight = (std::min)(1.0 / 8, (std::max)(m_lineSpacing, 0.1)) / rows;
		const double x = (PAPER_WIDTH - LINE_WIDTH) / 2 + m_x;

		// Bold: wider dots, and also higher for double-strike
		const double extraWidth = m_emphasized ? dotWidth / 2 : m_doubleStrike ? dotWidth / 3 : 0;
		const double extraHeight = m_doubleStrike ? dotHeight / 3 : 0;

		const unsigned char* pBits = csbits_enhanced2e[0][c | 0x80];	// normal characters (not inverse); bit 0 = leftmost dot
		for (int row = 0; row < rows; row++)
		{
			const double dotY = m_y + row * dotHeight;
			const double italicX = m_italic ? (rows / 2 - row) * dotWidth / 4 : 0;
			for (int col = 0; col < columns; col++)
			{
				if (!(pBits[row] & (1 << col)))
					continue;

				const double dotX = x + col * dotWidth + italicX;
				PrintRect(dotX, dotY, dotX + dotWidth + extraWidth, dotY + dotHeight + extraHeight);
			}
		}

		if (m_underline)
			PrintRect(x, m_y + 7.25 * dotHeight, x + width, m_y + 7.75 * dotHeight);
	}

	m_x += width;
}

void EpsonFX80::PrintRect(double left, double top, double right, double bottom)
{
	const int x1 = (int)floor(left * PAGE_DPI + 0.5);
	const int y1 = (int)floor(top * PAGE_DPI + 0.5);
	const int x2 = (int)floor(right * PAGE_DPI + 0.5);
	const int y2 = (int)floor(bottom * PAGE_DPI + 0.5);

	for (int y = y1; y < y2; y++)
	{
		const UINT page = y / Page::HEIGHT;
		if (page >= MAX_PAGES)
		{
			m_tooManyPages = true;
			return;
		}

		while (m_pages.size() <= page)
			m_pages.push_back(std::unique_ptr<Page>(new Page));

		for (int x = x1; x < x2; x++)
			m_pages[page]->SetPixel(x, y % Page::HEIGHT);
	}
}

//===========================================================================

bool RenderJob(const std::vector<BYTE>& data, Pages& pages)
{
	EpsonFX80 printer(data, pages);
	return printer.Run();
}

}	// namespace Printer
