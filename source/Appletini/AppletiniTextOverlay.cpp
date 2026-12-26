// SPDX-License-Identifier: GPL-3.0-only
// Ported from hasseily/gssquared 7d69f2fd, Appletini ONE F1.0.8.
#include "StdAfx.h"

#include "AppletiniTextOverlay.h"
#include "AppletiniTextOverlayFont.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace {
constexpr uint8_t AUX = 0x01, CP437 = 0x02, FONT16 = 0x04;
constexpr uint8_t BLINK = 0x08, TRANSPARENT_BACKGROUND = 0x10;
constexpr uint8_t palette[16][3] = {
    {0,0,0}, {0,0,170}, {0,170,0}, {0,170,170},
    {170,0,0}, {170,0,170}, {170,85,0}, {170,170,170},
    {85,85,85}, {85,85,255}, {85,255,85}, {85,255,255},
    {255,85,85}, {255,85,255}, {255,255,85}, {255,255,255},
};

uint32_t rgba(uint8_t color) {
    const uint8_t bytes[4] = {palette[color][2], palette[color][1], palette[color][0], 255};
    uint32_t result;
    std::memcpy(&result, bytes, sizeof(result));
    return result;
}

const uint8_t *glyph(uint8_t character, bool cp437, bool font16, bool &underline) {
    underline = !cp437 && (character & 0x80) != 0;
    if (!cp437) {
        character &= 0x7F;
        if (character < 0x20) {
            return font16 ? linear_text_overlay_dec_font_8x16[character]
                          : linear_text_overlay_dec_font_8x14[character];
        }
        if (character == 0x7F) character = 0x20;
    }
    return font16 ? linear_text_overlay_cp437_font_8x16[character]
                  : linear_text_overlay_cp437_font_8x14[character];
}
}

AppletiniTextOverlay::AppletiniTextOverlay() {
    for (auto &buffer : m_shadow) buffer.resize(0xC000);
    reset();
}

void AppletiniTextOverlay::reset() {
    m_staged = m_preparing = m_armed_config = m_active = Config{};
    m_index = m_cursor_x = m_cursor_y = m_cursor_control = 0;
    m_armed_slot = m_active_slot = 0;
    m_busy = m_stale = m_error = m_armed = m_visible = false;
    m_pending = Pending::None;
    m_arm_ready_cycle = 0;
    m_dirty = true;
    ++m_generation;
}

void AppletiniTextOverlay::set_canvas(bool shr) {
    const int width = shr ? 1280 : 1120;
    const int height = shr ? 800 : 768;
    if (m_width != width || m_height != height) {
        m_width = width;
        m_height = height;
        m_dirty = true;
    }
}

uint8_t AppletiniTextOverlay::status() const {
    return (m_visible ? VISIBLE : 0) | (m_armed ? ARMED : 0)
         | (m_pending != Pending::None ? FRAME_PENDING : 0)
         | (m_error ? CONFIG_ERROR : 0) | (m_stale ? STALE : 0)
         | (m_busy ? BUSY : 0);
}

uint8_t AppletiniTextOverlay::indexed_read() const {
    switch (m_index) {
        case 0x00: return m_staged.base & 0xFF;
        case 0x01: return m_staged.base >> 8;
        case 0x02: return m_staged.config;
        case 0x03: return m_staged.cols;
        case 0x04: return m_staged.rows;
        case 0x05: return m_staged.x & 0xFF;
        case 0x06: return m_staged.x >> 8;
        case 0x07: return m_staged.y & 0xFF;
        case 0x08: return m_staged.y >> 8;
        case 0x09: return m_staged.scale;
        case 0x0A: return m_cursor_x;
        case 0x0B: return m_cursor_y;
        case 0x0C: return m_cursor_control;
        case 0x0D: return m_staged.fill_char;
        case 0x0E: return m_staged.fill_attr;
        case 0x10: return m_width & 0xFF;
        case 0x11: return m_width >> 8;
        case 0x12: return m_height & 0xFF;
        case 0x13: return m_height >> 8;
        case 0x14: return m_active.base & 0xFF;
        case 0x15: return m_active.base >> 8;
        case 0x16: return m_active.config;
        case 0x17: return m_active.cols;
        case 0x18: return m_active.rows;
        case 0x19: return m_active.x & 0xFF;
        case 0x1A: return m_active.x >> 8;
        case 0x1B: return m_active.y & 0xFF;
        case 0x1C: return m_active.y >> 8;
        case 0x1D: return m_active.scale;
        case 0x1E: return 0x7F;
        default: return 0;
    }
}

void AppletiniTextOverlay::indexed_write(uint8_t value) {
    switch (m_index) {
        case 0x00: m_staged.base = (m_staged.base & 0xFF00) | value; break;
        case 0x01: m_staged.base = (m_staged.base & 0x00FF) | (uint16_t(value) << 8); break;
        case 0x02: m_staged.config = value; break;
        case 0x03: m_staged.cols = value; break;
        case 0x04: m_staged.rows = value; break;
        case 0x05: m_staged.x = (m_staged.x & 0xFF00) | value; break;
        case 0x06: m_staged.x = (m_staged.x & 0x00FF) | (uint16_t(value) << 8); break;
        case 0x07: m_staged.y = (m_staged.y & 0xFF00) | value; break;
        case 0x08: m_staged.y = (m_staged.y & 0x00FF) | (uint16_t(value) << 8); break;
        case 0x09: m_staged.scale = value; break;
        case 0x0A: m_cursor_x = value; m_dirty = true; break;
        case 0x0B: m_cursor_y = value & 0x7F; m_dirty = true; break;
        case 0x0C: m_cursor_control = value & 0x0F; m_dirty = true; break;
        case 0x0D: m_staged.fill_char = value; break;
        case 0x0E: m_staged.fill_attr = value; break;
        default: break;
    }
}

uint8_t AppletiniTextOverlay::read(uint8_t offset, uint64_t cycle) {
    advance(cycle);
    switch (offset & 0x0F) {
        case 0: return m_index;
        case 1: return indexed_read();
        case 2: { const uint8_t value = indexed_read(); ++m_index; return value; }
        case 4: return status();
        case 8: return 'L';
        case 9: return 'I';
        case 10: return 'N';
        case 11: return 'T';
        case 12: return 'X';
        case 13: return 'T';
        case 14: return 0x4C;
        case 15: return 0x10;
        default: return 0;
    }
}

void AppletiniTextOverlay::write(uint8_t offset, uint8_t value, uint64_t cycle) {
    advance(cycle);
    switch (offset & 0x0F) {
        case 0: m_index = value; break;
        case 1: indexed_write(value); break;
        case 2: indexed_write(value); ++m_index; break;
        case 3: command(value, cycle); break;
        default: break;
    }
}

void AppletiniTextOverlay::command(uint8_t value, uint64_t cycle) {
    if (m_busy) return;
    switch (value) {
        case 0: m_pending = Pending::Off; break;
        case 1:
            // The pending frame still owns the armed snapshot.
            if (m_pending != Pending::None) return;
            if (!m_staged.cols || !m_staged.rows || m_staged.rows > 127
                || !(m_staged.scale & 0x0F) || !(m_staged.scale >> 4)
                || m_staged.base < 0x0200 || (m_staged.config & 0xE0)) {
                m_error = true;
                return;
            }
            m_preparing = m_staged;
            m_busy = true;
            m_arm_ready_cycle = cycle + ARM_CLEAR_CYCLES;
            break;
        case 2:
            if (m_armed && !m_stale && !m_error) m_pending = Pending::Show;
            break;
        case 3: m_pending = Pending::Hide; break;
        default: break;
    }
}

void AppletiniTextOverlay::advance(uint64_t cycle) {
    if (!m_busy || cycle < m_arm_ready_cycle) return;
    m_busy = false;
    const uint32_t count = 2u * m_preparing.cols * m_preparing.rows;
    if (uint32_t(m_preparing.base) + count > 0xC000u) {
        m_error = true;
        return;
    }
    m_armed_config = m_preparing;
    m_armed_slot = m_active_slot ^ 1;
    auto &buffer = m_shadow[m_armed_slot];
    for (uint32_t i = 0; i < count; i += 2) {
        buffer[i] = m_preparing.fill_char;
        buffer[i + 1] = m_preparing.fill_attr;
    }
    m_armed = true;
    m_stale = m_error = false;
}

void AppletiniTextOverlay::capture_write(uint32_t address, uint8_t value, uint64_t cycle) {
    advance(cycle);
    if (!m_armed || m_busy || (address & 0xFFFE0000u)) return;
    if (((address >> 16) & 1u) != (m_armed_config.config & AUX)) return;
    const uint32_t lo = address & 0xFFFFu;
    const uint32_t count = 2u * m_armed_config.cols * m_armed_config.rows;
    if (lo < m_armed_config.base || lo - m_armed_config.base >= count) return;
    auto &cell = m_shadow[m_armed_slot][lo - m_armed_config.base];
    if (cell != value) {
        cell = value;
        if (m_armed_slot == m_active_slot) m_dirty = true;
    }
}

void AppletiniTextOverlay::capture_gap() {
    if (!m_armed) return;
    m_stale = true;
    m_armed = false;
    m_pending = Pending::Hide;
}

void AppletiniTextOverlay::frame_boundary() {
    if (m_pending != Pending::None) {
        if (m_pending == Pending::Show) {
            m_active = m_armed_config;
            m_active_slot = m_armed_slot;
            m_visible = true;
        } else {
            m_visible = false;
            if (m_pending == Pending::Off) m_armed = false;
        }
        m_pending = Pending::None;
        m_dirty = true;
        ++m_generation;
    }
}

AppletiniTextOverlay::Frame AppletiniTextOverlay::frame(bool shr, uint64_t cycle, uint64_t milliseconds) {
    advance(cycle);
    set_canvas(shr);
    const bool blink = ((milliseconds / 500) & 1) == 0;
    if (m_visible && (m_dirty || blink != m_blink_on)) {
        rasterize(blink);
        m_blink_on = blink;
        m_dirty = false;
        ++m_generation;
    }
    return {m_pixels.data(), m_width, m_height, m_generation, m_visible};
}

void AppletiniTextOverlay::rasterize(bool blink_on) {
    m_pixels.assign(size_t(m_width) * m_height, 0);
    const int sx = m_active.scale & 15;
    const int sy = m_active.scale >> 4;
    const int font_height = (m_active.config & FONT16) ? 16 : 14;
    const bool transparent = (m_active.config & TRANSPARENT_BACKGROUND) != 0;
    const auto &cells = m_shadow[m_active_slot];
    for (int row = 0; row < m_active.rows; ++row) {
        const int y0 = m_active.y + row * font_height * sy;
        if (y0 >= m_height) break;
        for (int col = 0; col < m_active.cols; ++col) {
            const int x0 = m_active.x + col * 8 * sx;
            if (x0 >= m_width) break;
            const size_t index = 2u * (size_t(row) * m_active.cols + col);
            const uint8_t attr = cells[index + 1];
            uint8_t fg = attr & 15;
            uint8_t bg = (attr >> 4) & ((m_active.config & BLINK) ? 7 : 15);
            const bool attr_blink = (m_active.config & BLINK) && (attr & 0x80);
            bool underline = false;
            const uint8_t *bits = glyph(cells[index], (m_active.config & CP437) != 0,
                                       font_height == 16, underline);
            const bool cursor = (m_cursor_control & 1) && m_cursor_x == col && m_cursor_y == row
                && (!(m_cursor_control & 2) || blink_on);
            const uint8_t shape = (m_cursor_control >> 2) & 3;
            if (cursor && shape == 0) std::swap(fg, bg);
            for (int gy = 0; gy < font_height; ++gy) {
                uint8_t mask = bits[gy];
                if ((underline || (cursor && shape == 1)) && gy == font_height - 2) mask = 0xFF;
                if (attr_blink && !blink_on) mask = 0;
                for (int ry = 0; ry < sy; ++ry) {
                    const int y = y0 + gy * sy + ry;
                    if (y >= m_height) break;
                    for (int gx = 0; gx < 8; ++gx) {
                        const bool set = (mask & (0x80u >> gx)) || (cursor && shape == 2 && gx == 0);
                        if (!set && transparent) continue;
                        const uint32_t color = rgba(set ? fg : bg);
                        for (int rx = 0; rx < sx; ++rx) {
                            const int x = x0 + gx * sx + rx;
                            if (x >= m_width) break;
                            m_pixels[size_t(y) * m_width + x] = color;
                        }
                    }
                }
            }
        }
    }
}

std::vector<uint8_t> AppletiniTextOverlay::save() const {
    std::vector<uint8_t> out;
    auto byte = [&](uint8_t v) { out.push_back(v); };
    auto word = [&](uint16_t v) { byte(v & 255); byte(v >> 8); };
    auto config = [&](const Config& c) {
        word(c.base); byte(c.config); byte(c.cols); byte(c.rows);
        word(c.x); word(c.y); byte(c.scale); byte(c.fill_char); byte(c.fill_attr);
    };
    config(m_staged); config(m_preparing); config(m_armed_config); config(m_active);
    byte(m_index); byte(m_cursor_x); byte(m_cursor_y); byte(m_cursor_control);
    byte(m_armed_slot); byte(m_active_slot); byte(static_cast<uint8_t>(m_pending));
    byte(m_busy); byte(m_stale); byte(m_error); byte(m_armed); byte(m_visible);
    for (unsigned i = 0; i < 8; ++i) byte(static_cast<uint8_t>(m_arm_ready_cycle >> (8*i)));
    for (const auto& buffer : m_shadow) out.insert(out.end(), buffer.begin(), buffer.end());
    return out;
}

void AppletiniTextOverlay::load(const std::vector<uint8_t>& bytes) {
    size_t at = 0;
    auto byte = [&]() { return bytes.at(at++); };
    auto word = [&]() -> uint16_t {
        uint16_t lo = byte();
        return static_cast<uint16_t>(lo | (uint16_t(byte()) << 8));
    };
    auto config = [&](Config& c) {
        c.base=word(); c.config=byte(); c.cols=byte(); c.rows=byte();
        c.x=word(); c.y=word(); c.scale=byte(); c.fill_char=byte(); c.fill_attr=byte();
    };
    config(m_staged); config(m_preparing); config(m_armed_config); config(m_active);
    m_index=byte(); m_cursor_x=byte(); m_cursor_y=byte(); m_cursor_control=byte();
    m_armed_slot=byte(); m_active_slot=byte(); m_pending=static_cast<Pending>(byte());
    m_busy=byte()!=0; m_stale=byte()!=0; m_error=byte()!=0; m_armed=byte()!=0; m_visible=byte()!=0;
    m_arm_ready_cycle=0;
    for (unsigned i=0; i<8; ++i) m_arm_ready_cycle |= uint64_t(byte()) << (8*i);
    auto fits = [](const Config& c) {
        return c.rows <= 127 && c.cols && c.rows && c.base >= 0x200 &&
               uint32_t(c.base) + 2u*c.cols*c.rows <= 0xc000 &&
               (c.scale & 15) && (c.scale >> 4);
    };
    if (m_armed_slot > 1 || m_active_slot > 1 || m_pending > Pending::Off ||
        (m_armed && !fits(m_armed_config)) || (m_visible && !fits(m_active)) ||
        bytes.size() != at + 2*m_shadow[0].size())
        throw std::runtime_error("Invalid Appletini text state");
    for (auto& buffer : m_shadow) {
        std::copy_n(bytes.data()+at, buffer.size(), buffer.begin());
        at += buffer.size();
    }
    m_dirty=true;
    ++m_generation;
}
