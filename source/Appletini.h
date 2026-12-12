// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CPU.h"
#include "Harddisk.h"
#include "Appletini/AppletiniSmartPort.h"

struct AppletiniSettings
{
	static constexpr UINT clockChoices[] = {0, 2800000, 7000000, 14000000, 33333333, kAppletiniTurbo, UINT_MAX};
	UINT clockHz = 0;
	bool ignoreC074 = false;
	UINT ramWorksMB = 8;
	bool ram32 = false;
};

class AppletiniCard : public HarddiskInterfaceCard
{
public:
	explicit AppletiniCard(UINT slot);
	~AppletiniCard() override;
	void Destroy() override;

	void InitializeIO(LPBYTE pCxRomPeripheral) override;
	void Reset(bool powerCycle) override;
	void SaveSnapshot(YamlSaveHelper& yaml) override;
	bool LoadSnapshot(YamlLoadHelper& yaml, UINT version) override;
	static const std::string& GetSnapshotCardName();

	const AppletiniSettings& GetSettings() const { return m_settings; }
	void ApplySettings(const AppletiniSettings& settings);
	UINT GetRamWorksBankCount() const
	{
		// The 16 MB FPGA translates logical AUX banks 0..254 to physical 1..255.
		return m_settings.ramWorksMB == 16 ? 255 : m_settings.ramWorksMB * 16;
	}
	void WriteSpeedControl(BYTE value);

private:
	static BYTE __stdcall IOExpansion(WORD pc, WORD address, BYTE write, BYTE value, ULONG cycles);
	AppletiniSmartPort::Unit DescribeUnit(BYTE drive);
	void SaveRamDisk(YamlSaveHelper& yaml);
	void LoadRamDisk(YamlLoadHelper& yaml);

	void ApplyClock() const;
	void Deactivate();

	AppletiniSettings m_settings;
	BYTE m_speedControl = 0;
	AppletiniSmartPort m_port;
	BYTE* m_expansionRom = nullptr;
};