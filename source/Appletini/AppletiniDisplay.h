#pragma once

class YamlLoadHelper;
class YamlSaveHelper;

// Top-down BGRA, in guest display order.
struct AppletiniFrame
{
	const uint32_t *pixels = nullptr;
	unsigned width = 0, height = 0;
};

void AppletiniResetDisplay();
void AppletiniVideoFrameBoundary();
BYTE AppletiniReadVideoRegister(WORD address);
void AppletiniWriteVideoRegister(WORD address, BYTE value);
void AppletiniVideo7Switch(WORD address, bool mixed, bool col80);
bool AppletiniMixed140();
bool AppletiniMono560();
bool AppletiniColoredText();
BYTE AppletiniTextColor();
BYTE __stdcall AppletiniDevSel(WORD /*pc*/, WORD address, BYTE write, BYTE value, ULONG cycles);
AppletiniFrame AppletiniDisplayFrame();
void AppletiniDisplaySave(YamlSaveHelper &yaml);
void AppletiniDisplayLoad(YamlLoadHelper &yaml);
