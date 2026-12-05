// Ported from hasseily/gssquared 7d69f2fd, Appletini ONE F1.0.8.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>

// Same memory layout as an AppleWin BGRA framebuffer pixel.
struct AppletiniPixel {
    uint8_t b, g, r, a;
    static constexpr AppletiniPixel make(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
        return { b, g, r, a };
    }
};

struct AppletiniVideo7State {
    uint8_t flags = 0;
    uint8_t mode = 0;
    uint8_t sequence = 0;

    void reset();
    void access(uint16_t address, bool mixed, bool col80);
    bool mixed140() const { return mode == 2; }
    bool mono560() const { return mode == 3; }
};

enum class appletini_shr_family_t : uint8_t {
    SHR = 0,
    SHR4,
    SHR_3200,
};

struct AppletiniSHRRenderInfo {
    appletini_shr_family_t family = appletini_shr_family_t::SHR;
    uint8_t selector_mask = 0;
    uint8_t page_mode = 0;
    bool pal256 = false;
};

/* Return the A2Li page mode for the active legacy graphics family.
   The signal always lives in main memory. */
uint8_t appletini_legacy_paged_mode(const uint8_t *main_bank,
                                    bool graphics, bool hires);

/* A signed $FF mode byte is an A2Li loader transaction. Either screen hole
   holds the last complete legacy frame while its replacement is staged. */
bool appletini_legacy_load_hold_requested(const uint8_t *main_bank);

/* Five contiguous screen-hole bytes contain the signature and mode. */
bool appletini_is_load_hold(const uint8_t* screenHole);

/* Compose two decoded 192-row pages using firmware's scanline (HGR) or
   four-scanline nibble-band (LGR) weaving. Mode 2 merges once at 192 rows.
   Inputs may already contain their respective mixed-text rows. */
size_t appletini_compose_legacy_fields(const AppletiniPixel* page1, const AppletiniPixel* page2,
                                      size_t width, size_t input_stride,
                                      AppletiniPixel* output, size_t output_stride,
                                      bool hires, uint8_t page_mode);

/* Render the Appletini SHR surface as 640x400 RGBA pixels. Main and aux
   point at complete, linear 64 KiB Apple II banks. */
AppletiniSHRRenderInfo appletini_render_shr(const uint8_t *main_bank,
                                            const uint8_t *aux_bank,
                                            AppletiniPixel *output,
                                            size_t output_stride,
                                            bool force_monochrome);
