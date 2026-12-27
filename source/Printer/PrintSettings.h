#pragma once

// Windows Printer settings, kept with AppleWin's own settings (Registry, or the .ini given with -conf)

#include <string>
#include "EpsonPrinter.h"

namespace Printer
{
	enum Destination { DEST_WINDOWS = 0, DEST_FILES = 1, DEST_BOTH = 2 };
	enum ChoiceMode { CHOICE_FIXED = 0, CHOICE_LAST = 1 };
	enum NameMode { NAME_APP = 0, NAME_TYPED = 1, NAME_APP_TYPED = 2 };
	enum AffixMode { AFFIX_NONE = 0, AFFIX_PREFIX = 1, AFFIX_SUFFIX = 2 };

	struct PrintSettings
	{
		// Emulation
		int printerModel;		// PrinterModel
		bool eightBit;
		UINT idleSeconds;

		// Destination
		int destination;		// Destination
		bool askBeforePrint;
		bool showWindowsPrintDialog;	// show the Windows print dialog (choose printer, copies)
		std::string printerName;		// Windows printer to use; empty = the Windows default printer

		// Paper
		int paperMode;			// ChoiceMode
		int paperDefault;		// PaperType
		int paperLast;			// PaperType

		// Text style
		int styleMode;			// ChoiceMode
		int styleDefault;		// TextStyle
		int styleLast;			// TextStyle
		std::string windowsFont;		// font of STYLE_WINFONT

		// Files
		std::string folder;
		bool subfolderPerProgram;
		bool formatPDF;
		bool formatPRN;
		bool formatTXT;
		bool pdfPagePerFile;		// one PDF per page: name.pdf, name_2.pdf, ...
		bool openFolderAfter;		// open the folder in Explorer, files selected, after each job

		// Options of the original AppleWin printer card
		bool convertEncoding;		// Pravets clones: convert characters to the printer encoding
		bool rawToPrinter;		// send the original bytes (RAW) to the Windows printer, no rendering
		bool appendSingleFile;		// PRN/TXT: append every job to one file (name without additions)
		bool filterUnprintable;		// TXT: only the printed text; off = bytes as received (old AppleWin file)
		bool convertEncodingSaved;	// (not saved) the Pravets option was found in the settings

		// File name
		int nameMode;			// NameMode
		std::string typedName;
		int affixMode;			// AffixMode
		bool affixDate;
		bool affixText;
		bool affixSeq;
		std::string affixTextValue;
		UINT seqStart;
		UINT seqDigits;
		std::string separator;

		PrintSettings() { SetDefaults(); }
		void SetDefaults();

		PaperType EffectivePaper() const { return GetAvailablePaper(printerModel, paperMode == CHOICE_LAST ? paperLast : paperDefault); }
		TextStyle EffectiveStyle() const { return (TextStyle)(styleMode == CHOICE_LAST ? styleLast : styleDefault); }

		void Load();
		void Save() const;

		static std::string GetDefaultFolder();
	};

	// Global settings instance (UI thread owns writes; jobs take a copy)
	PrintSettings& GetPrintSettings();
}
