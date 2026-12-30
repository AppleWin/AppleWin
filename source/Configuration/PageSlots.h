#pragma once

#include "IPropertySheetPage.h"
#include "PropertySheetDefs.h"
#include "PageConfigTfe.h"
#include "Card.h"

class CPropertySheetHelper;

class CPageSlots : private IPropertySheetPage
{
public:
	CPageSlots(CPropertySheetHelper& PropertySheetHelper) :
		m_Page(PG_SLOTS),
		m_PropertySheetHelper(PropertySheetHelper),
		m_mouseShowCrosshair(0),
		m_mouseRestrictToWindow(0)
	{
		CPageSlots::ms_this = this;
		ms_slot = NUM_SLOTS;	// invalid
	}
	virtual ~CPageSlots(){}

	static INT_PTR CALLBACK DlgProc(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);

	UINT GetMouseShowCrosshair() { return m_mouseShowCrosshair; }
	void SetMouseShowCrosshair(UINT uValue) { m_mouseShowCrosshair = uValue; }
	UINT GetMouseRestrictToWindow() { return m_mouseRestrictToWindow; }
	void SetMouseRestrictToWindow(UINT uValue) { m_mouseRestrictToWindow = uValue; }

	virtual void ApplyConfigAfterClose();	// IPropertySheetPage
	virtual void ResetToDefault();			// IPropertySheetPage

protected:
	// IPropertySheetPage
	virtual INT_PTR DlgProcInternal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	virtual void DlgOK(HWND hWnd);
	virtual void DlgCANCEL(HWND hWnd);

private:
	void InitOptions(HWND hWnd);
	void ResetCardOptionsToDefault(UINT slot);
	void DiskCardCleanup();
	int CardTypeToComboItem(UINT slot);
	bool CardTypeHasOptions(SS_CARDTYPE card);

	static INT_PTR CALLBACK DlgProcDisk2(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	INT_PTR DlgProcDisk2Internal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	static INT_PTR CALLBACK DlgProcAppletini(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	static INT_PTR CALLBACK DlgProcHarddisk(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	INT_PTR DlgProcHarddiskInternal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	static INT_PTR CALLBACK DlgProcSSC(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	INT_PTR DlgProcSSCInternal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	static INT_PTR CALLBACK DlgProcPrinter(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	INT_PTR DlgProcPrinterInternal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	static INT_PTR CALLBACK DlgProcMouseCard(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	INT_PTR DlgProcMouseCardInternal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	static INT_PTR CALLBACK DlgProcSaturn(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	INT_PTR DlgProcSaturnInternal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	static INT_PTR CALLBACK DlgProcMockingboard(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	INT_PTR DlgProcMockingboardInternal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	static INT_PTR CALLBACK DlgProcRamWorks3(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);
	INT_PTR DlgProcRamWorks3Internal(HWND hWnd, UINT message, WPARAM wparam, LPARAM lparam);

	static std::string GetCardNameChoices(const std::vector<SS_CARDTYPE> &choicesList);

	void InitComboFloppyDrive(HWND hWnd, UINT slot);
	bool CheckFloppyPathnameInUse(const std::string& pathname, BYTE& inUseSlot, BYTE& inUseDrive);
	void HandleFloppyDriveCombo(HWND hWnd, UINT driveSelected, UINT comboSelected, UINT slot);
	void EnableFloppyDrive(HWND hWnd, bool enable);
	void HandleFloppyDriveSwap(HWND hWnd, UINT slot);

	void InitComboHDD(HWND hWnd, UINT slot);
	bool CheckHDDPathnameInUse(const std::string& pathname, BYTE& inUseSlot, BYTE& inUseDrive);
	void HandleHDDCombo(HWND hWnd, UINT driveSelected, UINT comboSelected, UINT slot);
	void EnableHDD(HWND hWnd, bool enable);
	void HandleHDDSwap(HWND hWnd, UINT slot);

	void DlgDisk2OK(HWND hWnd);
	void DlgHarddiskOK(HWND hWnd);
	void DlgSSCOK(HWND hWnd);
	void DlgPrinterOK(HWND hWnd);
	void DlgMouseCardOK(HWND hWnd);
	void DlgSaturnOK(HWND hWnd);
	void DlgMockingboardOK(HWND hWnd);
	void DlgRamWorks3OK(HWND hWnd);

	void ConfigResetDisk2(UINT slot);
	void ConfigResetAppletini(UINT slot);
	void ConfigResetHarddisk(UINT slot);
	void ConfigResetSSC(UINT slot);
	void ConfigResetPrinter(UINT slot);
	void ConfigResetMouseCard(UINT slot);
	void ConfigResetSaturn(UINT slot);
	void ConfigResetMockingboard(UINT slot);
	void ConfigResetRamWorks();

	UINT RemovalConfirmation(HWND hWnd, UINT command);

	static CPageSlots* ms_this;
	static UINT ms_slot;

	const PAGETYPE m_Page;
	CPropertySheetHelper& m_PropertySheetHelper;
	CPageConfigTfe m_PageConfigTfe;

	static const char m_defaultDiskOptions[];
	static const char m_defaultHDDOptions[];

	std::vector<SS_CARDTYPE> m_choicesList[NUM_SLOTS];
	std::vector<SS_CARDTYPE> m_choicesListAux;

	UINT m_mouseShowCrosshair;
	UINT m_mouseRestrictToWindow;
};
