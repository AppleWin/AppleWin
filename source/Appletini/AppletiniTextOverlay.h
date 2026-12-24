// Ported from hasseily/gssquared 7d69f2fd, Appletini ONE F1.0.8.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <cstdint>
#include <vector>

// Appletini ONE F1.0.8 Linear RAM Text Overlay Interface 1.0. The core has
// no slot/renderer dependency: it sees only resolved Apple RAM bus writes.
class AppletiniTextOverlay {
public:
    struct Frame {
        // Straight-alpha RGBA bytes, suitable for the native BGRA framebuffer.
        const uint32_t *pixels = nullptr;
        int width = 0;
        int height = 0;
        uint64_t generation = 0;
        bool visible = false;
    };

    static constexpr uint8_t VISIBLE = 0x01;
    static constexpr uint8_t ARMED = 0x02;
    static constexpr uint8_t FRAME_PENDING = 0x10;
    static constexpr uint8_t CONFIG_ERROR = 0x20;
    static constexpr uint8_t STALE = 0x40;
    static constexpr uint8_t BUSY = 0x80;
    // The firmware's shadow clearing is asynchronous. A bounded emulated
    // delay keeps BUSY observable without adding host scheduling to the ABI.
    static constexpr uint64_t ARM_CLEAR_CYCLES = 32;

    AppletiniTextOverlay();
    void reset();
    void set_canvas(bool shr);
    uint8_t read(uint8_t offset, uint64_t cycle);
    void write(uint8_t offset, uint8_t value, uint64_t cycle);
    void advance(uint64_t cycle);
    void capture_write(uint32_t resolved_address, uint8_t value, uint64_t cycle);
    void capture_gap();
    void frame_boundary();
    Frame frame(bool shr_canvas, uint64_t cycle, uint64_t milliseconds);
    uint8_t status() const;
    bool capturing() const { return m_armed || m_busy; }
    std::vector<uint8_t> save() const;
    void load(const std::vector<uint8_t>& data);

private:
    struct Config {
        uint16_t base = 0;
        uint8_t config = 0x08;
        uint8_t cols = 80;
        uint8_t rows = 24;
        uint16_t x = 0;
        uint16_t y = 0;
        uint8_t scale = 0x11;
        uint8_t fill_char = 0x20;
        uint8_t fill_attr = 0x07;
    };
    enum class Pending : uint8_t { None, Show, Hide, Off };

    uint8_t indexed_read() const;
    void indexed_write(uint8_t value);
    void command(uint8_t value, uint64_t cycle);
    void rasterize(bool blink_on);

    Config m_staged, m_preparing, m_armed_config, m_active;
    std::array<std::vector<uint8_t>, 2> m_shadow;
    std::vector<uint32_t> m_pixels;
    uint8_t m_index = 0;
    uint8_t m_cursor_x = 0;
    uint8_t m_cursor_y = 0;
    uint8_t m_cursor_control = 0;
    uint8_t m_armed_slot = 0;
    uint8_t m_active_slot = 0;
    bool m_busy = false;
    bool m_stale = false;
    bool m_error = false;
    bool m_armed = false;
    bool m_visible = false;
    bool m_dirty = true;
    bool m_blink_on = true;
    int m_width = 1120;
    int m_height = 768;
    Pending m_pending = Pending::None;
    uint64_t m_arm_ready_cycle = 0;
    uint64_t m_generation = 0;
};
