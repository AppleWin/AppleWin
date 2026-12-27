/*
AppleWin : An Apple //e emulator for Windows

Copyright (C) 1994-1996, Michael O'Brien
Copyright (C) 1999-2001, Oliver Schmidt
Copyright (C) 2002-2005, Tom Charlesworth
Copyright (C) 2006-2014, Tom Charlesworth, Michael Pohoreski, Nick Westgate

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

#include "StdAfx.h"

#include "PageAdvanced.h"
#include "PropertySheet.h"

#include <shlobj.h>

#include "../Common.h"
#include "../Registry.h"
#include "../SaveState.h"
#include "../CardManager.h"
#include "../CopyProtectionDongles.h"
#include "../Interface.h"
#include "../Memory.h"
#include "../resource/resource.h"

CPageAdvanced* CPageAdvanced::ms_this = 0;	// reinit'd in ctor

enum CLONECHOICE {MENUITEM_CLONEMIN, MENUITEM_PRAVETS82=MENUITEM_CLONEMIN, MENUITEM_PRAVETS8M, MENUITEM_PRAVETS8A, MENUITEM_TK30002E, MENUITEM_BASE64A, MENUITEM_CLONEMAX};
const char CPageAdvanced::m_CloneChoices[] =
				"Pravets 82\0"	// Bulgarian
				"Pravets 8M\0"	// Bulgarian
				"Pravets 8A\0"	// Bulgarian
				"TK3000 //e\0"	// Brazilian
				"Base 64A\0"; 	// Taiwanese

const char CPageAdvanced::m_gameIOConnectorChoices[] =
				"Empty\0"
				"SDS DataKey - SpeedStar\0"		/* Protection dongle for Southwestern Data Systems "SpeedStar" Applesoft Compiler */
				"Cortechs Corp - CodeWriter\0"	/* Protection key for Dynatech Microsoftware / Cortechs Corp "CodeWriter" */
				"Robocom Ltd - Robo 500\0"		/* Interface Module for Robocom Ltd's Robo 500 */
				"Robocom Ltd - Robo 1000\0"		/* Interface Module for Robocom Ltd's Robo 1000 */
				"Robocom Ltd - Robo 1500, CAD-2P\0"	/* Interface Module for Robocom Ltd's Robo 1500, Robo Systems CAD-2P */
				"Hayden - Applesoft Compiler\0";	/* Protection key for Hayden Book Company, Inc's Applesoft Compiler (1981) */


INT_PTR CALLBACK CPageAdvanced::DlgProc(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam)
{
	// Switch from static func to our instance
	return CPageAdvanced::ms_this->DlgProcInternal(hWnd, message, wparam, lparam);
}

INT_PTR CPageAdvanced::DlgProcInternal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam)
{
	switch (message)
	{
	case WM_NOTIFY:
		{
			// Property Sheet notifications

			switch (((LPPSHNOTIFY)lparam)->hdr.code)
			{
			case PSN_SETACTIVE:
				// About to become the active page
				m_PropertySheetHelper.SetLastPage(m_Page);
				InitOptions(hWnd);
				break;
			case PSN_KILLACTIVE:
				ReadSaveStateOptions(hWnd);	// InitOptions() uses them when this page becomes active again
				SetWindowLongPtr(hWnd, DWLP_MSGRESULT, FALSE);			// Changes are valid
				break;
			case PSN_APPLY:
				DlgOK(hWnd);
				SetWindowLongPtr(hWnd, DWLP_MSGRESULT, PSNRET_NOERROR);	// Changes are valid
				break;
			case PSN_QUERYCANCEL:
				// Can use this to ask user to confirm cancel
				break;
			case PSN_RESET:
				DlgCANCEL(hWnd);
				break;
			}
		}
		break;

	case WM_COMMAND:
		switch (LOWORD(wparam))
		{
		case IDC_SAVESTATE_FILENAME:
			break;
		case IDC_SAVESTATE_BROWSE:
			if (m_PropertySheetHelper.SaveStateSelectImage(hWnd, "Select Save State file", true))
				SendDlgItemMessage(hWnd, IDC_SAVESTATE_FILENAME, WM_SETTEXT, 0, (LPARAM)m_PropertySheetHelper.GetSSNewFilename().c_str());
			break;
		case IDC_SAVESTATE_ON_EXIT:
			break;
		case IDC_SAVESTATE_FOLDER_BROWSE:
			BrowseSaveStateFolder(hWnd);
			break;
		case IDC_SAVESTATE_FOLDER_RESET:
			SetDlgItemText(hWnd, IDC_SAVESTATE_FOLDER, SaveStateOptions::GetDefaultFolder().c_str());
			break;
		case IDC_SAVESTATE_FOLDER_OPEN:
			OpenSaveStateFolder(hWnd);
			break;
		case IDC_SAVESTATE_NAMEMODE:
			if (HIWORD(wparam) == CBN_SELCHANGE)
				EnableWindow(GetDlgItem(hWnd, IDC_SAVESTATE_TYPEDNAME), SendDlgItemMessage(hWnd, IDC_SAVESTATE_NAMEMODE, CB_GETCURSEL, 0, 0) == SS_NAME_TYPED);
			break;
		case IDC_SAVESTATE:
			m_PropertySheetHelper.GetConfigNew().m_uSaveLoadStateMsg = WM_USER_SAVESTATE;
			break;
		case IDC_LOADSTATE:
			m_PropertySheetHelper.GetConfigNew().m_uSaveLoadStateMsg = WM_USER_LOADSTATE;
			break;

		//

		case IDC_CIDERPRESS_BROWSE:
			{
				std::string CiderPressLoc = m_PropertySheetHelper.BrowseToFile(hWnd, "Select path to CiderPress", REGVALUE_CIDERPRESSLOC, "Applications (*.exe)\0*.exe\0" "All Files\0*.*\0");
				SendDlgItemMessage(hWnd, IDC_CIDERPRESS_FILENAME, WM_SETTEXT, 0, (LPARAM)CiderPressLoc.c_str());
			}
			break;

		case IDC_THE_FREEZES_F8_ROM_FW:
			{
				const UINT newState = IsDlgButtonChecked(hWnd, IDC_THE_FREEZES_F8_ROM_FW) ? 1 : 0;
				m_PropertySheetHelper.GetConfigNew().m_enableTheFreezesF8Rom = newState;
			}
			break;

		case IDC_CLONETYPE:
			if (HIWORD(wparam) == CBN_SELCHANGE)
			{
				const uint32_t NewCloneMenuItem = (uint32_t) SendDlgItemMessage(hWnd, IDC_CLONETYPE, CB_GETCURSEL, 0, 0);
				const eApple2Type NewCloneType = GetCloneType(NewCloneMenuItem);
				m_PropertySheetHelper.GetConfigNew().m_Apple2Type = NewCloneType;
				m_PropertySheetHelper.GetConfigNew().m_CpuType = ProbeMainCpuDefault(NewCloneType);

				// Same as in PageConfig() for IDC_COMPUTER:
				m_PropertySheetHelper.GetConfigNew().m_shiftKeyMod = GetPropertySheet().GetShiftKeyModDefault(m_PropertySheetHelper.GetConfigNew().m_Apple2Type);
			}
			break;

		case IDC_COMBO_GAME_IO_CONNECTOR:
			if (HIWORD(wparam) == CBN_SELCHANGE)
			{
				const DONGLETYPE newCopyProtectionDongleType = (DONGLETYPE)SendDlgItemMessage(hWnd, IDC_COMBO_GAME_IO_CONNECTOR, CB_GETCURSEL, 0, 0);
				m_PropertySheetHelper.GetConfigNew().m_gameIOConnectorType = newCopyProtectionDongleType;
			}
			break;

		case IDC_NO_SLOT_CLOCK:
			{
				const bool newState = IsDlgButtonChecked(hWnd, IDC_NO_SLOT_CLOCK);
				m_PropertySheetHelper.GetConfigNew().m_NoSlotClock = newState;
			}
			break;

		case IDC_BENCHMARK:
			if (!IsOkToBenchmark(hWnd, m_PropertySheetHelper.IsConfigChangedForRestart()))
				break;
			m_PropertySheetHelper.SetDoBenchmark();
			PropSheet_PressButton(GetParent(hWnd), PSBTN_OK);
			break;
		}
		break;

	case WM_INITDIALOG:
		m_hWndPage = hWnd;
		SendDlgItemMessage(hWnd, IDC_SAVESTATE_FOLDER, EM_LIMITTEXT, MAX_PATH - 1, 0);
		SendDlgItemMessage(hWnd, IDC_SAVESTATE_TYPEDNAME, EM_LIMITTEXT, 100, 0);
		InitOptions(hWnd);
		break;

	case WM_DESTROY:
		m_hWndPage = NULL;
		break;
	}

	return FALSE;
}

void CPageAdvanced::InitSaveStateOptions(HWND hWnd)
{
	SetDlgItemText(hWnd, IDC_SAVESTATE_FOLDER, m_saveStateOptions.folder.c_str());
	m_PropertySheetHelper.FillComboBox(hWnd, IDC_SAVESTATE_NAMEMODE, "Typed name\0Disk 1 image name\0Disk 2 image name\0", m_saveStateOptions.nameMode);
	SetDlgItemText(hWnd, IDC_SAVESTATE_TYPEDNAME, m_saveStateOptions.typedName.c_str());
	EnableWindow(GetDlgItem(hWnd, IDC_SAVESTATE_TYPEDNAME), m_saveStateOptions.nameMode == SS_NAME_TYPED);
	CheckDlgButton(hWnd, IDC_SAVESTATE_NUMBERING, m_saveStateOptions.numbering ? BST_CHECKED : BST_UNCHECKED);
}

void CPageAdvanced::ReadSaveStateOptions(HWND hWnd)
{
	char buffer[MAX_PATH] = "";
	GetDlgItemText(hWnd, IDC_SAVESTATE_FOLDER, buffer, MAX_PATH);
	m_saveStateOptions.folder = buffer;

	buffer[0] = 0;
	GetDlgItemText(hWnd, IDC_SAVESTATE_TYPEDNAME, buffer, MAX_PATH);
	m_saveStateOptions.typedName = buffer;

	const LRESULT nameMode = SendDlgItemMessage(hWnd, IDC_SAVESTATE_NAMEMODE, CB_GETCURSEL, 0, 0);
	if (nameMode >= 0 && nameMode < SS_NAME_NUM)
		m_saveStateOptions.nameMode = (UINT)nameMode;

	m_saveStateOptions.numbering = IsDlgButtonChecked(hWnd, IDC_SAVESTATE_NUMBERING) == BST_CHECKED;
}

static int CALLBACK BrowseFolderCallback(HWND hWnd, UINT message, LPARAM lparam, LPARAM data)
{
	if (message == BFFM_INITIALIZED && *(const char*)data)
		SendMessage(hWnd, BFFM_SETSELECTION, TRUE, data);
	return 0;
}

void CPageAdvanced::BrowseSaveStateFolder(HWND hWnd)
{
	char folder[MAX_PATH] = "";
	GetDlgItemText(hWnd, IDC_SAVESTATE_FOLDER, folder, MAX_PATH);

	BROWSEINFO bi = { 0 };
	bi.hwndOwner = hWnd;
	bi.lpszTitle = "Select the default folder for the save-states";
	bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
	bi.lpfn = BrowseFolderCallback;
	bi.lParam = (LPARAM)folder;

	LPITEMIDLIST pidl = SHBrowseForFolder(&bi);
	if (!pidl)
		return;	// Cancelled

	if (SHGetPathFromIDList(pidl, folder))
		SetDlgItemText(hWnd, IDC_SAVESTATE_FOLDER, folder);
	CoTaskMemFree(pidl);
}

// Open the folder in Explorer: the one in the edit box, or else the folder of the current save-state file
void CPageAdvanced::OpenSaveStateFolder(HWND hWnd)
{
	char buffer[MAX_PATH] = "";
	GetDlgItemText(hWnd, IDC_SAVESTATE_FOLDER, buffer, MAX_PATH);

	std::string folder = buffer;
	if (folder.empty())
		folder = Snapshot_GetPath();
	if (folder.empty())
		folder = g_sCurrentDir;

	if (_stricmp(folder.c_str(), SaveStateOptions::GetDefaultFolder().c_str()) == 0)
		SHCreateDirectoryEx(NULL, folder.c_str(), NULL);	// It isn't there until the first save

	const DWORD attributes = GetFileAttributes(folder.c_str());
	if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
	{
		const std::string text = "This folder was not found:\n\n" + folder;
		MessageBox(hWnd, text.c_str(), "Save State", MB_ICONWARNING | MB_OK);
		return;
	}

	ShellExecute(hWnd, "open", folder.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

void CPageAdvanced::LoadSaveStateOptions()
{
	m_saveStateOptions = SaveStateOptions::Load();
}

void CPageAdvanced::ApplySaveStateOptions()
{
	if (!(m_saveStateOptions == SaveStateOptions::Load()))
		m_saveStateOptions.Save();
}

//
// For InitOptions(), DlgOK() and ApplyConfigAfterClose(), see comment in PageConfig.cpp about "Property Sheet Page flow"
//

void CPageAdvanced::InitOptions(HWND hWnd)
{
	SendDlgItemMessage(hWnd, IDC_SAVESTATE_FILENAME, WM_SETTEXT, 0, (LPARAM)Snapshot_GetFilename().c_str());

	CheckDlgButton(hWnd, IDC_SAVESTATE_ON_EXIT, m_PropertySheetHelper.GetConfigNew().m_saveStateOnExit ? BST_CHECKED : BST_UNCHECKED);
	InitSaveStateOptions(hWnd);

	SendDlgItemMessage(hWnd, IDC_CIDERPRESS_FILENAME, WM_SETTEXT, 0, (LPARAM)m_PropertySheetHelper.GetConfigNew().m_ciderPressPathname.c_str());

	InitFreezeDlgButton(hWnd);
	InitCloneDropdownMenu(hWnd);
	InitGameIOConnectorDropdownMenu(hWnd);

	CheckDlgButton(hWnd, IDC_NO_SLOT_CLOCK, m_PropertySheetHelper.GetConfigNew().m_NoSlotClock ? BST_CHECKED : BST_UNCHECKED);
}

void CPageAdvanced::DlgOK(HWND hWnd)
{
	// Update CiderPress pathname
	{
		char szFilename[MAX_PATH];
		memset(szFilename, 0, sizeof(szFilename));
		*(USHORT*)szFilename = sizeof(szFilename);

		LRESULT nLineLength = SendDlgItemMessage(hWnd, IDC_CIDERPRESS_FILENAME, EM_LINELENGTH, 0, 0);

		SendDlgItemMessage(hWnd, IDC_CIDERPRESS_FILENAME, EM_GETLINE, 0, (LPARAM)szFilename);

		nLineLength = nLineLength > sizeof(szFilename) - 1 ? sizeof(szFilename) - 1 : nLineLength;
		szFilename[nLineLength] = 0x00;

		m_PropertySheetHelper.GetConfigNew().m_ciderPressPathname = szFilename;
	}

	m_PropertySheetHelper.GetConfigNew().m_saveStateOnExit = IsDlgButtonChecked(hWnd, IDC_SAVESTATE_ON_EXIT);
	ReadSaveStateOptions(hWnd);

	m_PropertySheetHelper.PostMsgAfterClose(hWnd, m_Page);
}

void CPageAdvanced::ApplyConfigAfterClose()
{
	// Update save-state filename
	{
		// NB. if SaveStateSelectImage() was called (by pressing the "Save State -> Browse..." button)
		// and a new save-state file was selected ("OK" from the openfilename dialog) then m_bSSNewFilename etc. will have been set
		m_PropertySheetHelper.SaveStateUpdate();
	}

	ApplySaveStateOptions();

	RegSaveString(REG_CONFIG, REGVALUE_CIDERPRESSLOC, true, m_PropertySheetHelper.GetConfigNew().m_ciderPressPathname);

	SetSaveStateOnExit(m_PropertySheetHelper.GetConfigNew().m_saveStateOnExit);
	REGSAVE(REGVALUE_SAVE_STATE_ON_EXIT, m_PropertySheetHelper.GetConfigNew().m_saveStateOnExit);

	// Save the copy protection dongle type
	SetCopyProtectionDongleType(m_PropertySheetHelper.GetConfigNew().m_gameIOConnectorType);
	RegSetConfigGameIOConnectorNewDongleType(GAME_IO_CONNECTOR, m_PropertySheetHelper.GetConfigNew().m_gameIOConnectorType);
}

// Advanced->Clone: Menu item to eApple2Type
eApple2Type CPageAdvanced::GetCloneType(uint32_t NewMenuItem)
{
	switch (NewMenuItem)
	{
		case MENUITEM_PRAVETS82:	return A2TYPE_PRAVETS82;
		case MENUITEM_PRAVETS8M:	return A2TYPE_PRAVETS8M;
		case MENUITEM_PRAVETS8A:	return A2TYPE_PRAVETS8A;
		case MENUITEM_TK30002E:		return A2TYPE_TK30002E;
		case MENUITEM_BASE64A:		return A2TYPE_BASE64A;
		default:					return A2TYPE_PRAVETS82;
	}
}

int CPageAdvanced::GetCloneMenuItem()
{
	const eApple2Type type = m_PropertySheetHelper.GetConfigNew().m_Apple2Type;
	if (!IsClone(type))
		return MENUITEM_CLONEMIN;

	int nMenuItem = MENUITEM_CLONEMIN;
	switch (type)
	{
		case A2TYPE_CLONE:	// Set as generic clone type from Config page
			{
				// Need to set a real clone type & CPU in case the user never touches the clone menu
				nMenuItem = MENUITEM_CLONEMIN;
				const eApple2Type NewCloneType = GetCloneType(MENUITEM_CLONEMIN);
				m_PropertySheetHelper.GetConfigNew().m_Apple2Type = GetCloneType(NewCloneType);
				m_PropertySheetHelper.GetConfigNew().m_CpuType = ProbeMainCpuDefault(NewCloneType);
			}
			break;
		case A2TYPE_PRAVETS82:	nMenuItem = MENUITEM_PRAVETS82; break;
		case A2TYPE_PRAVETS8M:	nMenuItem = MENUITEM_PRAVETS8M; break;
		case A2TYPE_PRAVETS8A:	nMenuItem = MENUITEM_PRAVETS8A; break;
		case A2TYPE_TK30002E:	nMenuItem = MENUITEM_TK30002E;  break;
		case A2TYPE_BASE64A:	nMenuItem = MENUITEM_BASE64A;   break;
		default:	// New clone needs adding here?
			_ASSERT(0);
	}

	return nMenuItem;
}

void CPageAdvanced::InitFreezeDlgButton(HWND hWnd)
{
	const bool bIsApple2Plus = IsApple2Plus( m_PropertySheetHelper.GetConfigNew().m_Apple2Type );
	EnableWindow(GetDlgItem(hWnd, IDC_THE_FREEZES_F8_ROM_FW), bIsApple2Plus);

	const UINT CheckTheFreezesRom = m_PropertySheetHelper.GetConfigNew().m_enableTheFreezesF8Rom ? BST_CHECKED : BST_UNCHECKED;
	CheckDlgButton(hWnd, IDC_THE_FREEZES_F8_ROM_FW, CheckTheFreezesRom);
}

void CPageAdvanced::InitCloneDropdownMenu(HWND hWnd)
{
	// Set clone menu choice (ok even if it's not a clone)
	const int nCurrentChoice = GetCloneMenuItem();
	m_PropertySheetHelper.FillComboBox(hWnd, IDC_CLONETYPE, m_CloneChoices, nCurrentChoice);

	const bool bIsClone = IsClone( m_PropertySheetHelper.GetConfigNew().m_Apple2Type );
	EnableWindow(GetDlgItem(hWnd, IDC_CLONETYPE), bIsClone);
}

void CPageAdvanced::InitGameIOConnectorDropdownMenu(HWND hWnd)
{
	// Set copy protection dongle menu choice
	const int nCurrentChoice = m_PropertySheetHelper.GetConfigNew().m_gameIOConnectorType;
	m_PropertySheetHelper.FillComboBox(hWnd, IDC_COMBO_GAME_IO_CONNECTOR, m_gameIOConnectorChoices, nCurrentChoice);
}

bool CPageAdvanced::IsOkToBenchmark(HWND hWnd, const bool bConfigChanged)
{
	if (bConfigChanged)
	{
		if (MessageBox(hWnd,
			"The hardware configuration has changed. Benchmarking will lose these changes.\n\n"
			"Are you sure you want to do this?",
			"Benchmarks",
			MB_ICONQUESTION | MB_OKCANCEL | MB_SETFOREGROUND) == IDCANCEL)
			return false;
	}

	if (g_nAppMode == MODE_LOGO)
		return true;

	if (MessageBox(hWnd,
		"Running the benchmarks will reset the state of "
		"the emulated machine, causing you to lose any "
		"unsaved work.\n\n"
		"Are you sure you want to do this?",
		"Benchmarks",
		MB_ICONQUESTION | MB_OKCANCEL | MB_SETFOREGROUND) == IDCANCEL)
		return false;

	return true;
}

void CPageAdvanced::ResetToDefault()
{
	m_saveStateOptions = SaveStateOptions::GetDefaults();
	if (m_hWndPage)
		InitSaveStateOptions(m_hWndPage);	// DlgOK() reads the controls, even if this page isn't shown again

	m_PropertySheetHelper.GetConfigNew().m_saveStateOnExit = kSaveStateOnExit_Default;
	m_PropertySheetHelper.GetConfigNew().m_enableTheFreezesF8Rom = kTheFreezesF8Rom_Default;
	m_PropertySheetHelper.GetConfigNew().m_gameIOConnectorType = DT_DEFAULT;
}
