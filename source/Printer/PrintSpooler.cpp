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

/* Description: Print jobs: PDF files, written in a background thread
 *
 * Author: Various
 */

#include "StdAfx.h"

#include "PrintSpooler.h"
#include "EpsonPrinter.h"

#include "../Core.h"
#include "../StrFormat.h"

#include "zlib.h"

namespace Printer
{

//===========================================================================
// PDF: each page is a compressed 1-bit image

static void AddPdfObject(std::string& pdf, std::vector<size_t>& offsets, const std::string& object)
{
	offsets.push_back(pdf.size());
	pdf += StrFormat("%d 0 obj\n", (int)offsets.size()) + object + "\nendobj\n";
}

static std::string GetPdfStream(const std::string& dictionary, const std::string& data)
{
	return StrFormat("<< %s /Length %d >>\nstream\n", dictionary.c_str(), (int)data.size()) + data + "\nendstream";
}

static std::string CreatePdf(const Pages& pages)
{
	// Objects: 1 = catalog, 2 = page list, and then 3 per page: page, contents, image
	const int firstPageObject = 3;
	const int objectsPerPage = 3;
	const int width = (int)(PAPER_WIDTH * 72);	// points
	const int height = (int)(PAPER_HEIGHT * 72);

	std::string pdf = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";	// NB. the 2nd line marks the file as binary
	std::vector<size_t> offsets;

	AddPdfObject(pdf, offsets, "<< /Type /Catalog /Pages 2 0 R >>");

	std::string kids;
	for (size_t i = 0; i < pages.size(); i++)
		kids += StrFormat("%d 0 R ", firstPageObject + (int)i * objectsPerPage);
	AddPdfObject(pdf, offsets, StrFormat("<< /Type /Pages /Count %d /Kids [ ", (int)pages.size()) + kids + "] >>");

	for (size_t i = 0; i < pages.size(); i++)
	{
		const std::vector<BYTE>& bits = pages[i]->GetBits();
		uLongf size = compressBound((uLong)bits.size());
		std::string image(size, 0);
		if (compress((Bytef*)&image[0], &size, &bits[0], (uLong)bits.size()) != Z_OK)
			throw std::runtime_error("Unable to compress the page");
		image.resize(size);

		const int pageObject = firstPageObject + (int)i * objectsPerPage;
		AddPdfObject(pdf, offsets, StrFormat("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %d %d] /Contents %d 0 R /Resources << /XObject << /Image %d 0 R >> >> >>",
			width, height, pageObject + 1, pageObject + 2));
		AddPdfObject(pdf, offsets, GetPdfStream("", StrFormat("%d 0 0 %d 0 0 cm /Image Do", width, height)));
		AddPdfObject(pdf, offsets, GetPdfStream(StrFormat("/Type /XObject /Subtype /Image /Width %d /Height %d /ImageMask true /Decode [1 0] /BitsPerComponent 1 /Filter /FlateDecode",
			Page::WIDTH, Page::HEIGHT), image));
	}

	const size_t xref = pdf.size();
	pdf += StrFormat("xref\n0 %d\n0000000000 65535 f \n", (int)offsets.size() + 1);
	for (size_t i = 0; i < offsets.size(); i++)
		pdf += StrFormat("%010u 00000 n \n", (UINT)offsets[i]);
	pdf += StrFormat("trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%u\n%%%%EOF\n", (int)offsets.size() + 1, (UINT)xref);
	return pdf;
}

//===========================================================================

static bool FileExists(const std::string& pathname)
{
	return GetFileAttributes(pathname.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static void PrintToPdf(const PrintJob& job)
{
	Pages pages;
	const bool complete = RenderJob(job.data, pages);
	if (pages.empty())
		return;	// nothing visible

	const std::string pdf = CreatePdf(pages);

	const std::string folder = g_sProgramDir + "Printouts";
	CreateDirectory(folder.c_str(), NULL);

	// Never overwrite a file
	const std::string pathname = folder + PATH_SEPARATOR + job.name;
	std::string filename = pathname + ".pdf";
	for (int i = 2; FileExists(filename); i++)
		filename = pathname + StrFormat(" (%d).pdf", i);

	FILE* file = fopen(filename.c_str(), "wb");
	bool ok = file != NULL;
	if (file)
	{
		ok = fwrite(pdf.data(), 1, pdf.size(), file) == pdf.size();
		ok = (fclose(file) == 0) && ok;
	}

	if (!ok)
		throw std::runtime_error("Unable to write the file:\n" + filename);
	if (!complete)
		throw std::runtime_error(StrFormat("The print job is too long: only the first %u pages were saved to:\n", MAX_PAGES) + filename);
}

//===========================================================================

void PrintSpooler::Submit(const PrintJob& job)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_jobs.push(job);
	if (!m_thread.joinable())
	{
		m_stop = false;
		m_thread = std::thread(&PrintSpooler::Run, this);
	}
	m_event.notify_one();
}

void PrintSpooler::Shutdown()
{
	if (!m_thread.joinable())
		return;

	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_stop = true;
	}
	m_event.notify_one();
	m_thread.join();
}

void PrintSpooler::Run()
{
	while (true)
	{
		PrintJob job;
		{
			std::unique_lock<std::mutex> lock(m_mutex);
			while (m_jobs.empty() && !m_stop)
				m_event.wait(lock);
			if (m_jobs.empty())
				return;
			job = m_jobs.front();
			m_jobs.pop();
		}

		try
		{
			PrintToPdf(job);
		}
		catch (const std::exception& e)
		{
			MessageBox(NULL, e.what(), "Windows Printer", MB_ICONWARNING | MB_OK | MB_SETFOREGROUND);
		}
	}
}

}	// namespace Printer
