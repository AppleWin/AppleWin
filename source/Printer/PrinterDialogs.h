#pragma once

#include "PrintOutput.h"

namespace Printer
{
	// Printer settings dialog (opened from Configuration > Slots > Printer > Options)
	void ShowPrinterSettingsDialog(HWND parent);

	// Called by the printer card (emulation thread) when a print job ends.
	// Takes ownership of the job. If the "ask before printing" option is on, the job
	// is queued and the frame window is notified (WM_USER_PRINTJOB); otherwise it
	// goes straight to the background spooler.
	void OnJobFinished(PrintJob* job);

	// WM_USER_PRINTJOB handler: shows the pre-print window for each queued job
	void ProcessPendingJobs(HWND hFrame);

	// Program name used in file names: disk image in drive 1 (without extension)
	std::string GetCurrentProgramName();
}
