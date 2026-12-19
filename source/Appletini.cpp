// SPDX-License-Identifier: GPL-3.0-or-later
#include "StdAfx.h"

#include "Appletini.h"
#include "Appletini/AppletiniDisplay.h"
#include "CPU.h"
#include "Video.h"
#include "Core.h"
#include "Interface.h"
#include "Memory.h"
#include "Registry.h"
#include "Video.h"
#include "YamlHelper.h"
#include "../resource/resource.h"

namespace
{
	constexpr UINT kSnapshotVersion = 1;
	constexpr UINT kHddUnitSchema = 6; // Includes both filename and absolute path.
	constexpr UINT kRamBankSize = 64 * 1024;
	constexpr char kRamDiskKey[] = "Appletini RAM32";
	constexpr char kClockKey[] = "Appletini Clock Hz";
	constexpr char kIgnoreKey[] = "Appletini Ignore C074";
	constexpr char kRamWorksKey[] = "Appletini RamWorks"; // Legacy enable flag
	constexpr char kRamWorksSizeKey[] = "Appletini RamWorks MB";

	bool IsValidRamWorksSize(UINT sizeMB)
	{
		return sizeMB == 0 || sizeMB == 8 || sizeMB == 16;
	}

	bool IsValidClock(UINT hz)
	{
		const auto& choices = AppletiniSettings::clockChoices;
		return std::find(std::begin(choices), std::end(choices), hz) != std::end(choices);
	}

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
	const std::string section = RegGetConfigSlotSection(slot);
	char clock[32];
	RegLoadString(section.c_str(), kClockKey, true, clock, sizeof(clock), "0");
	const UINT hz = strtoul(clock, nullptr, 10);
	m_settings.clockHz = IsValidClock(hz) ? hz : 0;
	uint32_t value;
	RegLoadValue(section.c_str(), kIgnoreKey, true, &value, 0);
	m_settings.ignoreC074 = value != 0;
	RegLoadValue(section.c_str(), kRamWorksKey, true, &value, 1);
	m_settings.ramWorksMB = value ? 8 : 0;
	if (RegLoadValue(section.c_str(), kRamWorksSizeKey, true, &value) && IsValidRamWorksSize(value))
		m_settings.ramWorksMB = value;
	m_port.amem_.set_ramworks_16mb(m_settings.ramWorksMB == 16);
	RegLoadValue(section.c_str(), kRamDiskKey, true, &value, 0);
	m_settings.ram32 = value != 0;
	m_port.enable_ramdisk(m_settings.ram32);
}

AppletiniSmartPort::Unit AppletiniCard::DescribeUnit(BYTE drive)
{
	const auto& image = GetDrive(drive);
	if (!image.m_imagehandle)
		return {false, 0, false, !image.m_unavailablePath.empty()};

	const ImageInfo& info = *image.m_imagehandle;
	const UINT size = info.uImageSize >= info.uOffset ? info.uImageSize - info.uOffset : 0;
	return {true, size / HD_BLOCK_SIZE, image.m_bWriteProtected, true};
}

void AppletiniCard::ApplySettings(const AppletiniSettings& settings)
{
	const bool clockChanged = m_settings.clockHz != settings.clockHz || m_settings.ignoreC074 != settings.ignoreC074;
	m_settings = settings;
	m_port.amem_.set_ramworks_16mb(settings.ramWorksMB == 16);
	m_port.enable_ramdisk(settings.ram32);
	if (clockChanged)
		ApplyClock();
	const std::string section = RegGetConfigSlotSection(m_slot);
	RegSaveString(section.c_str(), kClockKey, true, std::to_string(settings.clockHz));
	RegSaveValue(section.c_str(), kIgnoreKey, true, settings.ignoreC074);
	RegSaveValue(section.c_str(), kRamWorksKey, true, settings.ramWorksMB != 0);
	RegSaveValue(section.c_str(), kRamWorksSizeKey, true, settings.ramWorksMB);
	RegSaveValue(section.c_str(), kRamDiskKey, true, settings.ram32);
}

void AppletiniCard::ApplyClock() const
{
	CpuSetAppletiniClock(m_speedControl && !m_settings.ignoreC074 ? 0 : m_settings.clockHz);
}

void AppletiniCard::WriteSpeedControl(BYTE value)
{
	if (!m_settings.clockHz || m_settings.ignoreC074 || m_speedControl == 3)
		return;
	const bool wasSlow = m_speedControl != 0;
	m_speedControl = value & 3;
	if (wasSlow != (m_speedControl != 0))
		ApplyClock();
}

void AppletiniCard::Deactivate()
{
	if (m_expansionRom)
	{
		CpuSetAppletiniClock(0);
		GetVideo().ResetAppletiniVideo();
		m_expansionRom = nullptr;
	}
}

AppletiniCard::~AppletiniCard()
{
	Deactivate();
}

void AppletiniCard::Destroy()
{
	Deactivate();
	HarddiskInterfaceCard::Destroy();
}

void AppletiniCard::InitializeIO(LPBYTE pCxRomPeripheral)
{
	BYTE* slotRom = GetFrame().GetResource(IDR_APPLETINI_C700, "FIRMWARE", APPLE_SLOT_SIZE);
	m_expansionRom = GetFrame().GetResource(IDR_APPLETINI_C800, "FIRMWARE", FIRMWARE_EXPANSION_SIZE);
	if (!slotRom || !m_expansionRom)
		throw std::runtime_error("Missing Appletini ONE firmware");
	memcpy(pCxRomPeripheral + m_slot * APPLE_SLOT_SIZE, slotRom, APPLE_SLOT_SIZE);
	RegisterIoHandler(m_slot, AppletiniDevSel, AppletiniDevSel, nullptr, nullptr, this, m_expansionRom, IOExpansion);
	ApplyClock();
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
	m_speedControl = 0;
	ApplyClock();
	GetVideo().ResetAppletiniVideo();
	m_port.reset();
	if (powerCycle && m_port.ramdisk_enabled())
	{
		m_port.enable_ramdisk(false);
		m_port.enable_ramdisk(true);
	}
}

//===========================================================================

const std::string& AppletiniCard::GetSnapshotCardName()
{
	static const std::string name("Appletini ONE");
	return name;
}

constexpr const char kAppletiniVideoKey[] = "Appletini Video";
constexpr const char kNewVideoKey[] = "New Video";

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
	{
		const auto& image = GetDrive(drive);
		if (image.m_imageloaded)
			SaveSnapshotHDDUnit(yaml, drive);
		else if (!image.m_unavailablePath.empty())
			yaml.SaveString(("Unavailable Unit " + std::to_string(drive + 1)).c_str(), image.m_unavailablePath);
	}
	SaveRamDisk(yaml);
	yaml.SaveUint("CPU Clock Hz", m_settings.clockHz);
	yaml.SaveBool("Ignore C074", m_settings.ignoreC074);
	yaml.SaveUint("RamWorks MB", m_settings.ramWorksMB);
	yaml.SaveHexUint8("Speed Control", m_speedControl);
	yaml.SaveUint("Preflight Family", m_port.preflight_family_);
	SaveFifo(yaml, "Preflight Prefix", m_port.preflight_prefix_);
	yaml.SaveUint("AMEM Last Error", m_port.amem_.last_error_);
	yaml.SaveUint("AMEM Completed Descriptors", m_port.amem_.last_completed_descriptors_);
	yaml.SaveUint("AMEM Completed Bytes", m_port.amem_.last_completed_bytes_);
	yaml.SaveUint("AMEM Elapsed Microseconds", m_port.amem_.last_elapsed_us_);

	CpuAppletiniSaveSnapshot(yaml);

	if (GetVideo().HasAppletiniVideo())
	{
		YamlSaveHelper::Label appletini(yaml, "%s:\n", kAppletiniVideoKey);
		yaml.SaveHexUint8(kNewVideoKey, GetVideo().GetAppletiniNewVideo());
		AppletiniDisplaySave(yaml);
	}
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
	{
		bool reserved = false;
		const std::string path = yaml.LoadString_NoThrow("Unavailable Unit " + std::to_string(drive + 1), reserved);
		if (reserved)
			Insert(drive, path);
		else
			LoadSnapshotHDDUnit(yaml, drive, kHddUnitSchema);
	}
	LoadRamDisk(yaml);
	m_settings = AppletiniSettings{};
	m_settings.ram32 = m_port.ramdisk_enabled();
	m_speedControl = 0;
	if (version >= 3)
	{
		m_settings.clockHz = yaml.LoadUint("CPU Clock Hz");
		m_settings.ignoreC074 = yaml.LoadBool("Ignore C074");
		m_settings.ramWorksMB = version >= 4 ? yaml.LoadUint("RamWorks MB") : (yaml.LoadBool("RamWorks Enabled") ? 8 : 0);
		if (!IsValidRamWorksSize(m_settings.ramWorksMB))
			throw std::runtime_error("Invalid Appletini RamWorks size");
		const UINT control = yaml.LoadUint("Speed Control");
		if (!IsValidClock(m_settings.clockHz) || control > 3)
			throw std::runtime_error("Invalid Appletini clock setting");
		m_speedControl = static_cast<BYTE>(control);
	}
	m_port.amem_.set_ramworks_16mb(m_settings.ramWorksMB == 16);
	ApplyClock();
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

	CpuAppletiniLoadSnapshot(yaml);

	if (yaml.GetSubMap(kAppletiniVideoKey))
	{
		GetVideo().SetAppletiniNewVideo((BYTE)yaml.LoadUint(kNewVideoKey));
		AppletiniDisplayLoad(yaml);
		yaml.PopMap();
	}

	return true;
}
