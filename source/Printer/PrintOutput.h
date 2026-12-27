#pragma once

// Print job output: file naming, PDF/PRN/TXT writers, Windows printing and the
// background spooler thread.

#include <string>
#include <vector>
#include "EpsonPrinter.h"
#include "PrintSettings.h"

namespace Printer
{
	struct PrintJob
	{
		std::vector<BYTE> data;		// raw bytes as sent by the Apple II
		std::string programName;	// disk image name (no extension)
		SYSTEMTIME time = {0};		// end of job (local time)
		PrintSettings settings;		// snapshot of the settings
		PaperType paper = PAPER_LETTER;
		TextStyle style = STYLE_FX80;
		std::string typedName;
		HWND ownerWindow = NULL;	// owner of the Windows print dialog
	};

	// --- naming ------------------------------------------------------------

	std::string SanitizeFileName(const std::string& name);
	std::string FormatDate(const SYSTEMTIME& st);

	// Build the file name (no extension). seq < 0: use "###" placeholder digits.
	std::string BuildFileName(const PrintSettings& s, const std::string& programName, const std::string& typedName,
		const SYSTEMTIME& st, long long seq);

	struct OutputTarget
	{
		std::string ext;		// "pdf", "prn", "txt"
		std::string folder;		// full folder path (no trailing backslash)
	};
	std::vector<OutputTarget> GetOutputTargets(const PrintSettings& s, const std::string& programName);

	// Next free sequence number for this name pattern in the given folders
	long long FindNextSequence(const PrintSettings& s, const std::string& programName, const std::string& typedName,
		const std::vector<OutputTarget>& targets);

	// --- writers -----------------------------------------------------------

	// Writes pages [firstPage, firstPage + pageCount) (pageCount < 0: up to the last page)
	bool WritePdf(const RenderResult& r, const std::string& path, const std::string& title, std::string& error,
		int firstPage = 0, int pageCount = -1);
	bool WriteBinary(const std::string& path, const void* data, size_t size, std::string& error, bool append = false);

	// Sends the bytes unchanged (RAW) to a Windows printer (real dot-matrix printers)
	// Windows printers: the default printer name, and the installed printers
	std::string GetDefaultPrinterName();
	std::vector<std::string> GetInstalledPrinters();

	// printer: the Windows printer to use; empty = the Windows default printer
	bool PrintRawToWindows(const std::vector<BYTE>& data, const std::string& docName, const std::string& printer, bool showDialog, HWND owner,
		bool& cancelled, std::string& error);
	// showDialog: shows the Windows print dialog (choose printer, copies); otherwise uses the default printer.
	// Returns true also when the user cancels the dialog (cancelled is set).
	bool PrintToWindows(const RenderResult& r, const std::string& docName, const std::string& printer, bool showDialog, HWND owner,
		bool& cancelled, std::string& error);

	// Complete processing of a job (rendering + all outputs). Returns false on error.
	bool ProcessJob(const PrintJob& job, std::string& error, std::vector<std::string>* writtenFiles = NULL);

	// Explorer: opens the folder of the first file with the files of that folder selected
	// (an Explorer window already showing that folder is reused)
	void ShowFilesInExplorer(const std::vector<std::string>& files);
	// Explorer: opens the folder, or the nearest parent folder that exists
	void OpenFolderInExplorer(const std::string& folder);

	// --- spooler -----------------------------------------------------------

	void SpoolerSubmit(PrintJob* job);	// takes ownership; processed in a background thread
	void SpoolerShutdown();				// waits for pending jobs and stops the thread
}
