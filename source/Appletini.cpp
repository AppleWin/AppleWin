// SPDX-License-Identifier: GPL-3.0-or-later
#include "StdAfx.h"

#include "Appletini.h"
#include "Core.h"
#include "Interface.h"
#include "Memory.h"
#include "Registry.h"
#include "YamlHelper.h"
#include "../resource/resource.h"

namespace
{
	constexpr UINT kSnapshotVersion = 2;
	constexpr UINT kHddUnitSchema = 6; // Includes both filename and absolute path.
	constexpr UINT kRamBankSize = 64 * 1024;
	constexpr char kRamDiskKey[] = "Appletini RAM32";

	template<typename Bytes>
	void SaveFifo(YamlSaveHelper& yaml, const char* name, const Bytes& bytes)
	{
		YamlSaveHelper::Label fifo(yaml, "%s:\n", name);
		yaml.SaveUint("Length", static_cast<UINT>(bytes.size()));
		if (!bytes.empty())
		{
			// SaveMemory writes whole groups of eight bytes.
			std::vector<BYTE> padded(bytes.begin(), bytes.end());
			padded.resize((padded.size() + 7) & ~size_t{7});
			YamlSaveHelper::Label data(yaml, "Data:\n");
			yaml.SaveMemory(padded.data(), static_cast<UINT>(padded.size()));
		}
	}

	template<typename Bytes>
	void LoadFifo(YamlLoadHelper& yaml, const char* name, Bytes& bytes)
	{
		if (!yaml.GetSubMap(name))
			throw std::runtime_error(std::string("Missing Appletini FIFO: ") + name);
		const UINT length = yaml.LoadUint("Length");
		if (length > 1024)
			throw std::runtime_error("Invalid Appletini FIFO length");
		bytes.clear();
		if (length)
		{
			if (!yaml.GetSubMap("Data"))
				throw std::runtime_error("Missing Appletini FIFO contents");
			std::vector<BYTE> padded((length + 7) & ~7u);
			yaml.LoadMemory(padded.data(), padded.size());
			bytes.assign(padded.begin(), padded.begin() + length);
			yaml.PopMap();
		}
		yaml.PopMap();
	}
}

AppletiniCard::AppletiniCard(UINT slot)
	: HarddiskInterfaceCard(slot, CT_Appletini),
	  m_port(static_cast<BYTE>(slot),
		[this](BYTE drive) { return DescribeUnit(drive); },
		[this](BYTE drive, UINT block, BYTE* data) {
			return ImageReadBlock(GetDrive(drive).m_imagehandle, block, data)
				? AppletiniSmartPort::ok : AppletiniSmartPort::io_error;
		},
		[this](BYTE drive, UINT block, const BYTE* data) {
			// AppleWin's legacy image writer takes a mutable sector buffer.
			// The device buffer also records the last write in the drive snapshot.
			auto& image = GetDrive(drive);
			memcpy(image.m_buf, data, sizeof(image.m_buf));
			return ImageWriteBlock(image.m_imagehandle, block, image.m_buf)
				? AppletiniSmartPort::ok : AppletiniSmartPort::io_error;
		})
{
	m_port.set_memory(MemGetPhysicalRamPtr);
	if (slot != SLOT7)
		ThrowErrorInvalidSlot();
	uint32_t enabled = 0;
	RegLoadValue(RegGetConfigSlotSection(slot).c_str(), kRamDiskKey, true, &enabled, 0);
	m_port.enable_ramdisk(enabled != 0);
}

AppletiniSmartPort::Unit AppletiniCard::DescribeUnit(BYTE drive)
{
	const auto& image = GetDrive(drive);
	if (!image.m_imagehandle)
		return {};

	const ImageInfo& info = *image.m_imagehandle;
	const UINT size = info.uImageSize >= info.uOffset ? info.uImageSize - info.uOffset : 0;
	return {true, size / HD_BLOCK_SIZE, image.m_bWriteProtected, true};
}

void AppletiniCard::SetRamDiskEnabled(bool enabled)
{
	m_port.enable_ramdisk(enabled);
	RegSaveValue(RegGetConfigSlotSection(m_slot).c_str(), kRamDiskKey, true, enabled);
}

void AppletiniCard::InitializeIO(LPBYTE pCxRomPeripheral)
{
	BYTE* slotRom = GetFrame().GetResource(IDR_APPLETINI_C700, "FIRMWARE", APPLE_SLOT_SIZE);
	m_expansionRom = GetFrame().GetResource(IDR_APPLETINI_C800, "FIRMWARE", FIRMWARE_EXPANSION_SIZE);
	if (!slotRom || !m_expansionRom)
		throw std::runtime_error("Missing Appletini ONE firmware");
	memcpy(pCxRomPeripheral + m_slot * APPLE_SLOT_SIZE, slotRom, APPLE_SLOT_SIZE);
	RegisterIoHandler(m_slot, nullptr, nullptr, nullptr, nullptr, this, m_expansionRom, IOExpansion);
}

BYTE __stdcall AppletiniCard::IOExpansion(WORD, WORD address, BYTE write, BYTE value, ULONG cycles)
{
	auto& card = *static_cast<AppletiniCard*>(MemGetSlotParameters(SLOT7));
	if (write)
	{
		switch (address)
		{
		case 0xCFF0: card.m_port.data_write(value); break;
		case 0xCFF1: card.m_port.execute(value); break;
		case 0xCFF2: card.m_port.pop(); break;
		}
		return 0;
	}

	switch (address)
	{
	case 0xCFF0: return card.m_port.data_read();
	case 0xCFF1: return card.m_port.control_read();
	case 0xCFF2: return MemReadFloatingBus(cycles);
	default: return card.m_expansionRom[address - FIRMWARE_EXPANSION_BEGIN];
	}
}

void AppletiniCard::Reset(bool powerCycle)
{
	HarddiskInterfaceCard::Reset(powerCycle);
	m_port.reset();
	if (powerCycle && m_port.ramdisk_enabled())
	{
		m_port.enable_ramdisk(false);
		m_port.enable_ramdisk(true);
	}
}

const std::string& AppletiniCard::GetSnapshotCardName()
{
	static const std::string name("Appletini ONE");
	return name;
}

void AppletiniCard::SaveRamDisk(YamlSaveHelper& yaml)
{
	yaml.SaveBool("RAM32 Enabled", m_port.ram_enabled_);
	const int unit = m_port.ramdisk_unit();
	yaml.SaveInt("RAM32 Unit", unit);
	if (unit < 0)
		return;

	// SaveMemory uses 16-bit offsets. Store only nonzero 64 KiB banks.
	for (size_t offset = 0; offset < m_port.ram_.size(); offset += kRamBankSize)
	{
		BYTE* data = m_port.ram_.data() + offset;
		const UINT length = static_cast<UINT>((std::min)(size_t{kRamBankSize}, m_port.ram_.size() - offset));
		if (std::any_of(data, data + length, [](BYTE value) { return value != 0; }))
		{
			YamlSaveHelper::Label bank(yaml, "RAM32 Bank %u:\n", static_cast<UINT>(offset / kRamBankSize));
			yaml.SaveMemory(data, length);
		}
	}
}

void AppletiniCard::LoadRamDisk(YamlLoadHelper& yaml)
{
	m_port.enable_ramdisk(false);
	m_port.enable_ramdisk(yaml.LoadBool("RAM32 Enabled"));
	const int unit = yaml.LoadInt("RAM32 Unit");
	if (unit == -1)
		return;
	if (!m_port.ram_enabled_ || unit < 0 || unit >= AppletiniSmartPort::max_units || DescribeUnit(static_cast<BYTE>(unit)).present)
		throw std::runtime_error("Invalid RAM32 unit in Appletini snapshot");
	m_port.ram_unit_ = unit;
	m_port.ram_.resize(size_t{AppletiniSmartPort::ram_blocks} * HD_BLOCK_SIZE);
	for (size_t offset = 0; offset < m_port.ram_.size(); offset += kRamBankSize)
	{
		if (yaml.GetSubMap("RAM32 Bank " + std::to_string(offset / kRamBankSize)))
		{
			const size_t length = (std::min)(size_t{kRamBankSize}, m_port.ram_.size() - offset);
			yaml.LoadMemory(m_port.ram_.data() + offset, length);
			yaml.PopMap();
		}
	}
}

void AppletiniCard::SaveSnapshot(YamlSaveHelper& yaml)
{
	YamlSaveHelper::Slot slot(yaml, GetSnapshotCardName(), m_slot, kSnapshotVersion);
	YamlSaveHelper::Label state(yaml, "%s:\n", SS_YAML_KEY_STATE);
	yaml.SaveBool("Ready", m_port.ready_);
	SaveFifo(yaml, "Command FIFO", m_port.command_);
	SaveFifo(yaml, "Response FIFO", m_port.response_);
	for (UINT drive = 0; drive < NUM_HARDDISKS; ++drive)
		if (GetDrive(drive).m_imageloaded)
			SaveSnapshotHDDUnit(yaml, drive);
	SaveRamDisk(yaml);
	yaml.SaveUint("Preflight Family", m_port.preflight_family_);
	SaveFifo(yaml, "Preflight Prefix", m_port.preflight_prefix_);
	yaml.SaveUint("AMEM Last Error", m_port.amem_.last_error_);
	yaml.SaveUint("AMEM Completed Descriptors", m_port.amem_.last_completed_descriptors_);
	yaml.SaveUint("AMEM Completed Bytes", m_port.amem_.last_completed_bytes_);
	yaml.SaveUint("AMEM Elapsed Microseconds", m_port.amem_.last_elapsed_us_);
}

bool AppletiniCard::LoadSnapshot(YamlLoadHelper& yaml, UINT version)
{
	if (version < 1 || version > kSnapshotVersion)
		ThrowErrorInvalidVersion(version);
	m_port.reset();
	m_port.ready_ = yaml.LoadBool("Ready");
	LoadFifo(yaml, "Command FIFO", m_port.command_);
	LoadFifo(yaml, "Response FIFO", m_port.response_);
	for (UINT drive = 0; drive < NUM_HARDDISKS; ++drive)
		Unplug(drive);
	for (UINT drive = 0; drive < NUM_HARDDISKS; ++drive)
		LoadSnapshotHDDUnit(yaml, drive, kHddUnitSchema);
	LoadRamDisk(yaml);
	if (version >= 2)
	{
		const UINT family = yaml.LoadUint("Preflight Family");
		LoadFifo(yaml, "Preflight Prefix", m_port.preflight_prefix_);
		const size_t length = m_port.preflight_prefix_.size();
		if (family > 2 || length != (family == 1 ? 6u : (family == 2 ? 10u : 0u)) ||
			(length && m_port.preflight_prefix_.front() != 2))
			throw std::runtime_error("Invalid Appletini write preflight");
		m_port.preflight_family_ = static_cast<BYTE>(family);
		m_port.amem_.last_error_ = static_cast<BYTE>(yaml.LoadUint("AMEM Last Error"));
		m_port.amem_.last_completed_descriptors_ = static_cast<BYTE>(yaml.LoadUint("AMEM Completed Descriptors"));
		m_port.amem_.last_completed_bytes_ = yaml.LoadUint("AMEM Completed Bytes");
		m_port.amem_.last_elapsed_us_ = yaml.LoadUint("AMEM Elapsed Microseconds");
	}
	return true;
}