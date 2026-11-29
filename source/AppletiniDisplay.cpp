// Appletini guest video integration for AppleWin.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "StdAfx.h"
#include "AppletiniDisplay.h"
#include "AppletiniTextOverlay.h"
#include "AppletiniVideo.h"
#include "Core.h"
#include "CPU.h"
#include "Memory.h"
#include "NTSC.h"
#include "Video.h"
#include "Interface.h"
#include "YamlHelper.h"

namespace
{
constexpr unsigned canvasWidth = 640;
constexpr unsigned canvasHeight = 400;
constexpr unsigned legacyWidth = 560, legacyHeight = 384;
constexpr unsigned legacyLeft = (canvasWidth - legacyWidth) / 2,
				   legacyTop = (canvasHeight - legacyHeight) / 2;
BYTE textColor = 0xF0;
BYTE border = 0;
BYTE monochrome = 0;
AppletiniVideo7State video7;
AppletiniTextOverlay overlay;
std::vector<AppletiniPixel> lastPicture, firstField, secondField, composed;
std::vector<uint32_t> overlayPicture;

const uint32_t textPalette[16] = {0x000000, 0xdd0033, 0x000099, 0xdd22dd, 0x007722, 0x555555,
								  0x2222ff, 0x66aaff, 0x885500, 0xff6600, 0xaaaaaa, 0xff9988,
								  0x11dd00, 0xffff00, 0x44ff99, 0xffffff};

void copyRaster(AppletiniPixel *dst, unsigned x, unsigned y, unsigned columns, unsigned rows,
				unsigned step = 1)
{
	Video &video = GetVideo();
	const unsigned pitch = video.GetFrameBufferWidth();
	const BYTE *src = video.GetFrameBuffer() +
					  4 * ((video.GetFrameBufferHeight() - 1 - video.GetFrameBufferBorderHeight() - y) * pitch +
						   x + video.GetFrameBufferBorderWidth());
	for (unsigned row = 0; row < rows; ++row)
	{
		memcpy(dst + row * columns, src, columns * 4);
		if (row + 1 < rows)
			src -= 4 * pitch * step;
	}
}

void capture(WORD address, BYTE value, LPBYTE page, ULONG cycles)
{
	if (address < 0x200 || address >= 0xc000)
		return;
	const WORD pageBase = address & 0xff00;
	// The CPU may write either a physical page or its cached copy.
	const bool aux = page == MemGetPhysicalRamPtr(true, 0, pageBase);
	if (!aux && page != MemGetPhysicalRamPtr(false, 0, pageBase))
		return;
	CpuCalcCycles(cycles);
	overlay.capture_write(address | (aux ? 0x10000u : 0u), value, g_nCumulativeCycles);
}

void updateCapture()
{
	g_appletiniWriteObserver = overlay.capturing() ? capture : nullptr;
}

bool isShr()
{
	return (GetVideo().GetAppletiniNewVideo() & 0xc0) == 0xc0;
}

void drawLegacyFields(uint32_t mode, BYTE pageMode)
{
	const unsigned fieldSize = legacyWidth * 192;
	firstField.resize(fieldSize);
	secondField.resize(fieldSize);
	composed.resize(legacyWidth * legacyHeight);
	// Render each physical page with its own mixed-text tail. The scanner
	// keeps its position and the guest's paging switches throughout.
	NTSC_RenderAppletiniField(mode & ~(VF_PAGE2 | VF_80STORE));
	copyRaster(firstField.data(), legacyLeft, legacyTop, legacyWidth, 192, 2);
	NTSC_RenderAppletiniField((mode & ~VF_80STORE) | VF_PAGE2);
	copyRaster(secondField.data(), legacyLeft, legacyTop, legacyWidth, 192, 2);
	NTSC_RenderAppletiniField(mode);
	unsigned rows = static_cast<unsigned>(
		appletini_compose_legacy_fields(firstField.data(), secondField.data(), legacyWidth, legacyWidth,
										composed.data(), legacyWidth, (mode & VF_HIRES) != 0, pageMode));
	for (unsigned y = 0; y < legacyHeight; ++y)
		std::copy_n(composed.data() + (rows == legacyHeight ? y : y / 2) * legacyWidth, legacyWidth,
					lastPicture.data() + (legacyTop + y) * canvasWidth + legacyLeft);
}

void updatePicture(bool shr)
{
	// Flush CPU-cached dirty pages once. Both 64-KiB physical banks remain
	// coherent for the entire presentation, including the palette area.
	const BYTE *main = MemGetBankPtr(0);
	const BYTE *aux = MemGetBankPtr(1, false);
	if (!main || !aux)
		return;
	lastPicture.resize(canvasWidth * canvasHeight);
	if (!shr && appletini_legacy_load_hold_requested(main))
		return;
	if (shr)
	{
		appletini_render_shr(main, aux, lastPicture.data(), canvasWidth,
							 (GetVideo().GetAppletiniNewVideo() & 0x20) != 0);
		return;
	}
	copyRaster(lastPicture.data(), 0, 0, canvasWidth, canvasHeight);
	const uint32_t mode = GetVideo().GetVideoMode();
	const BYTE pageMode = appletini_legacy_paged_mode(main, !(mode & VF_TEXT), (mode & VF_HIRES) != 0);
	if (pageMode)
		drawLegacyFields(mode, pageMode);
	const uint32_t rgb = textPalette[border];
	const AppletiniPixel edge = AppletiniPixel::make((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
	for (unsigned y = 0; y < canvasHeight; ++y)
	{
		AppletiniPixel *row = lastPicture.data() + y * canvasWidth;
		if (y < legacyTop || y >= legacyTop + legacyHeight)
		{
			std::fill_n(row, canvasWidth, edge);
			continue;
		}
		std::fill_n(row, legacyLeft, edge);
		std::fill_n(row + legacyLeft + legacyWidth, legacyLeft, edge);
		if (monochrome & 0x80)
			for (unsigned x = legacyLeft; x < legacyLeft + legacyWidth; ++x)
			{
				AppletiniPixel &pixel = row[x];
				const BYTE luma = static_cast<BYTE>((77u * pixel.r + 150u * pixel.g + 29u * pixel.b) >> 8);
				pixel = AppletiniPixel::make(luma, luma, luma);
			}
	}
}
} // namespace

void AppletiniResetDisplay()
{
	g_appletiniWriteObserver = nullptr;
	textColor = 0xf0;
	border = monochrome = 0;
	video7.reset();
	overlay.reset();
	lastPicture.clear();
	// A random $FF in either screen hole belongs to the guest until the guest
	// writes the A2Li signature. Abort only a signed, in-progress transaction.
	for (WORD base : {WORD(0x0878), WORD(0x4078)})
	{
		const BYTE *hole = MemGetPhysicalRamPtr(false, 0, base);
		if (hole && appletini_is_load_hold(hole))
			*MemGetPhysicalRamPtr(false, 0, base + 4, true) = 0;
	}
}
BYTE AppletiniReadVideoRegister(WORD address)
{
	return (address & 0xff) == 0x22 ? textColor : border;
}
void AppletiniWriteVideoRegister(WORD address, BYTE value)
{
	switch (address & 0xff)
	{
	case 0x21:
		monochrome = value;
		break;
	case 0x22:
		textColor = value;
		break;
	case 0x34:
		border = value & 15;
		break;
	}
}
void AppletiniVideo7Switch(WORD address, bool mixed, bool col80)
{
	video7.access(address, mixed, col80);
}
bool AppletiniMixed140()
{
	return video7.mixed140();
}
bool AppletiniMono560()
{
	return video7.mono560() || (GetVideo().GetAppletiniNewVideo() & 0x20);
}
bool AppletiniColoredText()
{
	return textColor != 0xf0;
}
BYTE AppletiniTextColor()
{
	return textColor;
}

BYTE __stdcall AppletiniDevSel(WORD /*pc*/, WORD address, BYTE write, BYTE value, ULONG cycles)
{
	CpuAccessAppletiniBus();
	CpuCalcCycles(cycles);
	overlay.set_canvas(isShr());
	if (write)
		overlay.write(address & 15, value, g_nCumulativeCycles);
	else
		value = overlay.read(address & 15, g_nCumulativeCycles);
	updateCapture();
	return value;
}

void AppletiniVideoFrameBoundary()
{
	overlay.frame_boundary();
	updateCapture();
}

AppletiniFrame AppletiniDisplayFrame()
{
	if (!GetVideo().HasAppletiniVideo() || !GetVideo().GetFrameBuffer() ||
		!MemGetPhysicalRamPtr(false, 0, 0x0200))
		return {};
	const bool shr = isShr();
	updatePicture(shr);
	if (lastPicture.empty())
		return {};
	const auto layer = overlay.frame(shr, g_nCumulativeCycles, GetTickCount64());
	updateCapture();
	if (!layer.visible)
		return {reinterpret_cast<const uint32_t *>(lastPicture.data()), canvasWidth, canvasHeight};
	// Keep all overlay glyph pixels when the host viewport is enlarged.
	const unsigned outputWidth = 2 * canvasWidth, outputHeight = 2 * canvasHeight;
	overlayPicture.resize(outputWidth * outputHeight);
	const int originX = shr ? 0 : 2 * legacyLeft, originY = shr ? 0 : 2 * legacyTop;
	const auto *background = reinterpret_cast<const uint32_t *>(lastPicture.data());
	for (unsigned y = 0; y < outputHeight; ++y)
	{
		for (unsigned x = 0; x < outputWidth; ++x)
		{
			uint32_t color = background[(y / 2) * canvasWidth + x / 2];
			const unsigned overlayX = x - originX, overlayY = y - originY;
			if (overlayX < static_cast<unsigned>(layer.width) &&
				overlayY < static_cast<unsigned>(layer.height))
			{
				const uint32_t over = layer.pixels[overlayY * layer.width + overlayX];
				if (over >> 24)
					color = over;
			}
			overlayPicture[y * outputWidth + x] = color;
		}
	}
	return {overlayPicture.data(), outputWidth, outputHeight};
}

// AppleWin's memory maps have four hexadecimal address digits per key and
// encode eight bytes per group. Start a new map at each 64 KiB boundary.
static void savePages(YamlSaveHelper &yaml, const char *name, BYTE *bytes, size_t size)
{
	for (size_t pos = 0; pos < size; pos += 65536)
	{
		YamlSaveHelper::Label page(yaml, "%s %u:\n", name, static_cast<unsigned>(pos / 65536));
		yaml.SaveMemory(bytes + pos, static_cast<UINT>((std::min)(size - pos, size_t(65536))));
	}
}
static void loadPages(YamlLoadHelper &yaml, const char *name, BYTE *bytes, size_t size)
{
	for (size_t pos = 0; pos < size; pos += 65536)
	{
		std::string key = std::string(name) + " " + std::to_string(pos / 65536);
		if (!yaml.GetSubMap(key))
			throw std::runtime_error("Missing Appletini video map: " + key);
		yaml.LoadMemory(bytes + pos, (std::min)(size - pos, size_t(65536)));
		yaml.PopMap();
	}
}

void AppletiniDisplaySave(YamlSaveHelper &yaml)
{
	yaml.SaveHexUint8("Text Color", textColor);
	yaml.SaveHexUint8("Border", border);
	yaml.SaveHexUint8("Monochrome", monochrome);
	yaml.SaveHexUint8("V7 Flags", video7.flags);
	yaml.SaveHexUint8("V7 Mode", video7.mode);
	yaml.SaveHexUint8("V7 Sequence", video7.sequence);
	auto bytes = overlay.save();
	bytes.resize((bytes.size() + 7) & ~size_t(7));
	savePages(yaml, "Text Overlay", bytes.data(), bytes.size());
	const bool held = !lastPicture.empty() && appletini_legacy_load_hold_requested(MemGetBankPtr(0));
	yaml.SaveBool("Held Frame", held);
	if (held)
		savePages(yaml, "Held Pixels", reinterpret_cast<BYTE *>(lastPicture.data()), 4 * lastPicture.size());
}
void AppletiniDisplayLoad(YamlLoadHelper &yaml)
{
	bool found;
	std::string color = yaml.LoadString_NoThrow("Text Color", found);
	if (!found)
		return; // Stage 2 snapshot.
	textColor = static_cast<BYTE>(strtoul(color.c_str(), nullptr, 0));
	border = yaml.LoadUint("Border") & 15;
	monochrome = static_cast<BYTE>(yaml.LoadUint("Monochrome"));
	video7.flags = static_cast<BYTE>(yaml.LoadUint("V7 Flags"));
	video7.mode = static_cast<BYTE>(yaml.LoadUint("V7 Mode"));
	video7.sequence = static_cast<BYTE>(yaml.LoadUint("V7 Sequence"));
	const size_t size = overlay.save().size();
	std::vector<BYTE> bytes((size + 7) & ~size_t(7));
	loadPages(yaml, "Text Overlay", bytes.data(), bytes.size());
	bytes.resize(size);
	overlay.load(bytes);
	updateCapture();
	if (yaml.LoadBool("Held Frame"))
	{
		lastPicture.resize(canvasWidth * canvasHeight);
		loadPages(yaml, "Held Pixels", reinterpret_cast<BYTE *>(lastPicture.data()), 4 * lastPicture.size());
	}
}
