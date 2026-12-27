#pragma once

#include "IPropertySheetPage.h"
#include "PropertySheetDefs.h"
#include "PropertySheetHelper.h"
#include "Common.h"

class CPageAdvanced : private IPropertySheetPage
{
public:
	CPageAdvanced(CPropertySheetHelper& PropertySheetHelper) :
		m_Page(PG_ADVANCED),
		m_PropertySheetHelper(PropertySheetHelper),
		m_uTheFreezesF8Rom(kTheFreezesF8Rom_Default),
		m_hWndPage(NULL)
	{
		CPageAdvanced::ms_this = this;
	}
	virtual ~CPageAdvanced(){}

	static INT_PTR CALLBACK DlgProc(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);

	UINT GetTheFreezesF8Rom() { return m_uTheFreezesF8Rom; }
	void SetTheFreezesF8Rom(UINT uValue) { m_uTheFreezesF8Rom = uValue; }

	virtual void ApplyConfigAfterClose();	// IPropertySheetPage
	virtual void ResetToDefault();			// IPropertySheetPage

	void LoadSaveStateOptions();			// Before the property sheet opens
	void ApplySaveStateOptions();			// After it closes with OK

protected:
	// IPropertySheetPage
	virtual INT_PTR DlgProcInternal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	virtual void DlgOK(HWND hWnd);
	virtual void DlgCANCEL(HWND hWnd){}

private:
	void InitOptions(HWND hWnd);
	void InitSaveStateOptions(HWND hWnd);
	void ReadSaveStateOptions(HWND hWnd);
	void BrowseSaveStateFolder(HWND hWnd);
	void OpenSaveStateFolder(HWND hWnd);
	eApple2Type GetCloneType(uint32_t NewMenuItem);
	int GetCloneMenuItem();
	void InitFreezeDlgButton(HWND hWnd);
	void InitCloneDropdownMenu(HWND hWnd);
	void InitGameIOConnectorDropdownMenu(HWND hWnd);
	bool IsOkToBenchmark(HWND hWnd, const bool bConfigChanged);

	static CPageAdvanced* ms_this;
	static const char m_CloneChoices[];
	static const char m_gameIOConnectorChoices[];

	static const UINT kTheFreezesF8Rom_Default = 0;

	const PAGETYPE m_Page;
	CPropertySheetHelper& m_PropertySheetHelper;
	UINT m_uTheFreezesF8Rom;
	SaveStateOptions m_saveStateOptions;
	HWND m_hWndPage;	// NULL: the page has not been created
};
