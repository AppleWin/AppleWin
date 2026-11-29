// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Harddisk.h"
#include "AppletiniSmartPort.h"

class AppletiniCard : public HarddiskInterfaceCard
{
public:
	explicit AppletiniCard(UINT slot);

	void InitializeIO(LPBYTE pCxRomPeripheral) override;
	void Reset(bool powerCycle) override;
	void SaveSnapshot(YamlSaveHelper& yaml) override;
	bool LoadSnapshot(YamlLoadHelper& yaml, UINT version) override;
	static const std::string& GetSnapshotCardName();

	void SetRamDiskEnabled(bool enabled);
	bool IsRamDiskEnabled() const { return m_port.ramdisk_enabled(); }

private:
	static BYTE __stdcall IOExpansion(WORD pc, WORD address, BYTE write, BYTE value, ULONG cycles);
	AppletiniSmartPort::Unit DescribeUnit(BYTE drive);
	void SaveRamDisk(YamlSaveHelper& yaml);
	void LoadRamDisk(YamlLoadHelper& yaml);

	AppletiniSmartPort m_port;
	BYTE* m_expansionRom = nullptr;
};