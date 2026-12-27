#pragma once

// Epson FX-80 emulation: interprets the bytes sent by the Apple II and draws the text on page bitmaps

namespace Printer
{
	const int PAGE_DPI = 360;
	const double PAPER_WIDTH = 8.5;		// Letter (inches)
	const double PAPER_HEIGHT = 11.0;

	// 1 bit per pixel, top-down bitmap (bit set = ink)
	class Page
	{
	public:
		Page() :
			m_bits(STRIDE * HEIGHT, 0),
			m_hasInk(false)
		{
		}

		void SetPixel(int x, int y)
		{
			if (x < 0 || y < 0 || x >= WIDTH || y >= HEIGHT)
				return;
			m_bits[y * STRIDE + (x >> 3)] |= 0x80 >> (x & 7);
			m_hasInk = true;
		}

		const std::vector<BYTE>& GetBits() const { return m_bits; }
		bool IsBlank() const { return !m_hasInk; }

		static const int WIDTH = (int)(PAPER_WIDTH * PAGE_DPI);
		static const int HEIGHT = (int)(PAPER_HEIGHT * PAGE_DPI);
		static const int STRIDE = (WIDTH + 7) / 8;		// bytes per row

	private:
		std::vector<BYTE> m_bits;
		bool m_hasInk;
	};

	typedef std::vector<std::unique_ptr<Page>> Pages;

	// Draws a complete print job. Returns false if the job has more than MAX_PAGES (the rest is not drawn).
	const UINT MAX_PAGES = 200;
	bool RenderJob(const std::vector<BYTE>& data, Pages& pages);
}
