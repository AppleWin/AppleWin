#pragma once

// Epson ESC/P (FX-80 class, 9-pin) printer emulation.
// Interprets the raw byte stream sent by the Apple II and renders it onto
// monochrome page bitmaps (continuous paper model, split into physical pages).

#include <windows.h>
#include <string>
#include <vector>
#include <memory>

namespace Printer
{
	// The values are saved in the settings: only add new ones at the end
	enum PaperType { PAPER_LETTER = 0, PAPER_A4, PAPER_A5, PAPER_A3, PAPER_A2, PAPER_A1, PAPER_A0, PAPER_LEGAL, PAPER_FANFOLD, PAPER_NUM };	// New sizes go at the end: settings store the number
	enum TextStyle { STYLE_FX80 = 0, STYLE_WINFONT = 1, STYLE_APPLE40 = 2, STYLE_APPLE80 = 3, STYLE_NUM };
	enum PrinterModel { PRINTER_FX80 = 0, PRINTER_FX100 = 1, PRINTER_NUM };	// FX-100: FX-80 with a 13.6" carriage

	struct PaperSize
	{
		double widthIn;
		double heightIn;
	};
	PaperSize GetPaperSize(PaperType paper);
	const char* GetPaperName(PaperType paper);

	// The 14 7/8" paper only fits the FX-100
	bool IsPaperAvailable(int model, int paper);
	PaperType GetAvailablePaper(int model, int paper);	// the paper, or Letter if the printer can't take it

	// The page the printer prints on: Letter, Legal and 14 7/8" as they are, or A4 for every A size. The output (PDF page,
	// Windows paper) uses the chosen paper, with the page scaled to it (same proportions).
	PaperType GetLayoutPaper(PaperType paper);
	double GetPaperScale(PaperType paper);	// chosen paper width / layout paper width

	// One rendered page: 1bpp top-down bitmap, bit set = ink (black)
	class Page
	{
	public:
		Page(int width, int height);
		~Page();

		int Width() const { return m_width; }
		int Height() const { return m_height; }
		int Stride() const { return m_stride; }		// bytes per row (DWORD aligned)
		const BYTE* Bits() const { return m_bits; }
		BYTE* Bits() { return m_bits; }
		HBITMAP Bitmap() const { return m_hBitmap; }
		HDC GetDC();		// memory DC selecting this page (created on demand)
		bool IsBlank() const { return !m_hasInk; }
		void MarkInk() { m_hasInk = true; }

		void SetPixel(int x, int y)
		{
			if (x < 0 || y < 0 || x >= m_width || y >= m_height) return;
			m_bits[y * m_stride + (x >> 3)] |= (BYTE)(0x80 >> (x & 7));
			m_hasInk = true;
		}

	private:
		int m_width, m_height, m_stride;
		BYTE* m_bits;
		HBITMAP m_hBitmap;
		HDC m_hDC;
		HGDIOBJ m_hOldBitmap;
		bool m_hasInk;
	};

	struct RenderOptions
	{
		PaperType paper = PAPER_LETTER;
		TextStyle style = STYLE_FX80;
		std::string fontName;		// STYLE_WINFONT: Windows font (empty = Courier New)
		PrinterModel model = PRINTER_FX80;
		bool eightBit = false;		// false: strip bit 7 from every byte (Apple II compatible)
	};

	struct RenderResult
	{
		std::vector<std::unique_ptr<Page>> pages;	// trailing blank pages removed
		std::string text;							// plain text (CRLF line ends, FF as \f)
		double dpi = 0;
		PaperType paper = PAPER_LETTER;
		PrinterModel model = PRINTER_FX80;
	};

	// Render a complete print job
	void Render(const std::vector<BYTE>& data, const RenderOptions& opts, RenderResult& result);

	const int RASTER_DPI = 360;
}
