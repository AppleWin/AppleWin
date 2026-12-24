// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from hasseily/gssquared, src/devices/pdblock3/AppletiniSmartPort.hpp.
#pragma once

#include "AppletiniMemoryApi.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <utility>
#include <vector>

// Apple-visible byte protocol from Appletini ONE F1.0.8, c5044416.
// The host supplies mounted block devices; hardware DMA is intentionally absent.
class AppletiniSmartPort {
public:
    static constexpr uint8_t max_units = 8;
    static constexpr uint32_t m_ramblocks = 65535;
    static constexpr uint8_t ok = 0, badctl = 0x21, io_error = 0x27,
                             no_device = 0x28, no_write = 0x2B;
    struct Unit {
        bool present = false;
        uint32_t blocks = 0;
        bool protected_media = false;
        bool configured = false; // Failed configured images must not become RAM32.
    };
    using Describe = std::function<Unit(uint8_t)>;
    using Read = std::function<uint8_t(uint8_t, uint32_t, uint8_t*)>;
    using Write = std::function<uint8_t(uint8_t, uint32_t, const uint8_t*)>;

    AppletiniSmartPort(uint8_t slot, Describe describe, Read read, Write write)
        : m_slot(slot), m_describe(std::move(describe)), m_read(std::move(read)),
          m_write(std::move(write)) {}

    void set_memory(AppletiniMemoryApi::Memory memory) { m_memory = memory; }

    void reset() {
        m_command.clear();
        m_response.clear();
        m_preflight_prefix.clear();
        m_preflight_family = 0;
        m_ready = false;
        m_amem.reset_results();
    }
    void data_write(uint8_t value) {
        // Match the hardware's 1024-byte FIFO: writes when full are ignored.
        if (m_command.size() < 1024) m_command.push_back(value);
    }
    uint8_t data_read() const { return m_response.empty() ? 0 : m_response.front(); }
    void pop() { if (!m_response.empty()) m_response.pop_front(); }
    uint8_t control_read() const { return (m_ready ? 0x80 : 0) | 0x20; } // Fast port; no direct block DMA.

    void enable_ramdisk(bool enabled) {
        m_m_ramenabled = enabled;
        if (!enabled) { m_ram.clear(); m_ram.shrink_to_fit(); m_ramunit = -1; }
    }
    bool ramdisk_enabled() const { return m_m_ramenabled; }
    int ramdisk_unit() { refresh_ramdisk(); return m_ramunit; }

    void execute(uint8_t family) {
        m_ready = false;
        m_response.clear();
        if (family & 0x80) {
            // The ROM first sends the write prefix to check for direct block
            // DMA. With bit 6 clear it follows up with a streamed payload.
            m_preflight_family = 0;
            m_preflight_prefix.clear();
            const uint8_t request = family & 0x7F;
            const size_t size = request == 1 ? 6 : (request == 2 ? 10 : 0);
            if (size && m_command.size() >= size && m_command[0] == 2) {
                m_preflight_family = request;
                m_preflight_prefix.assign(m_command.begin(), m_command.begin() + size);
                m_response.push_back(ok);
            } else {
                m_response.push_back(badctl);
            }
            m_command.clear();
            m_ready = true;
            return;
        }
        if (m_preflight_family == family && !m_preflight_prefix.empty())
            m_command.insert(m_command.begin(), m_preflight_prefix.begin(), m_preflight_prefix.end());
        m_preflight_family = 0;
        m_preflight_prefix.clear();
        refresh_ramdisk();
        if (family == 1 && m_command.size() >= 6) {
            const uint8_t drive = ((m_command[1] >> 4) & 7) == m_slot
                ? m_command[1] >> 7 : max_units;
            if (m_command[0] == 0) {
                const Unit info = unit(drive);
                const uint32_t blocks = (std::min)(info.blocks, uint32_t{65535});
                append({info.present ? ok : no_device,
                        static_cast<uint8_t>(blocks), static_cast<uint8_t>(blocks >> 8)});
            } else {
                block_command(m_command[0], drive,
                    m_command[4] | (uint32_t{m_command[5]} << 8), 6);
            }
        } else if (family == 2 && m_command.size() >= 10) {
            if (m_command[0] == 0) status(m_command[2], m_command[5]);
            else if (m_command[0] == 4 && m_command[2] == 0 && m_command[5] == AppletiniMemoryApi::SELECTOR)
                m_response.push_back(m_amem.control_frame(m_command.data(), m_command.size(), m_memory));
            else block_command(m_command[0], static_cast<uint8_t>(m_command[2] - 1),
                m_command[5] | (uint32_t{m_command[6]} << 8) |
                    (uint32_t{m_command[7]} << 16), 10);
        } else {
            m_response.push_back(badctl); // Includes unsupported $40 config family.
        }
        m_command.clear();
        m_ready = true;
    }

private:
    friend class AppletiniCard; // AppleWin saves the FIFO and volatile RAM in snapshots.
    AppletiniMemoryApi m_amem;
    AppletiniMemoryApi::Memory m_memory = nullptr;
    uint8_t m_preflight_family = 0;
    std::vector<uint8_t> m_preflight_prefix;
    uint8_t m_slot;
    Describe m_describe;
    Read m_read;
    Write m_write;
    std::vector<uint8_t> m_command;
    std::deque<uint8_t> m_response;
    bool m_ready = false, m_m_ramenabled = false;
    int m_ramunit = -1;
    std::vector<uint8_t> m_ram;

    void append(std::initializer_list<uint8_t> bytes) {
        m_response.insert(m_response.end(), bytes.begin(), bytes.end());
    }
    Unit unit(uint8_t index) const {
        if (index >= max_units) return {};
        if (index == m_ramunit) return {true, m_ramblocks, false, true};
        return m_describe(index);
    }
    void refresh_ramdisk() {
        if (!m_m_ramenabled) return;
        // File mounts are authoritative. Move RAM32 only when its unit is
        // explicitly occupied. Apple reset alone preserves its contents.
        if (m_ramunit >= 0) {
            const Unit existing = m_describe(static_cast<uint8_t>(m_ramunit));
            if (!existing.present && !existing.configured) return;
            // Firmware closes the old RAM device before assigning a real path;
            // a new free unit gets a freshly formatted volatile volume.
            m_ram.clear();
        }
        m_ramunit = -1;
        for (uint8_t i = 0; i < max_units; ++i) {
            const Unit info = m_describe(i);
            if (!info.present && !info.configured) { m_ramunit = i; break; }
        }
        if (m_ramunit < 0 || !m_ram.empty()) return;
        m_ram.assign(size_t{m_ramblocks} * 512, 0);
        for (uint8_t i = 2; i <= 5; ++i) {
            m_ram[i * 512] = i == 2 ? 0 : i - 1;
            m_ram[i * 512 + 2] = i == 5 ? 0 : i + 1;
        }
        uint8_t* header = m_ram.data() + 1028;
        header[0] = 0xF5;
        std::memcpy(header + 1, "RAM32", 5);
        header[0x1E] = 0xC3; header[0x1F] = 0x27; header[0x20] = 0x0D;
        header[0x23] = 6; header[0x25] = 0xFF; header[0x26] = 0xFF;
        std::fill(m_ram.begin() + 6 * 512, m_ram.begin() + 22 * 512, 0xFF);
        for (uint32_t i = 0; i < 22; ++i)
            m_ram[6 * 512 + (i >> 3)] &= static_cast<uint8_t>(~(0x80 >> (i & 7)));
        m_ram[22 * 512 - 1] &= 0xFE; // Nonexistent block 65535 is not free.
    }
    void status(uint8_t number, uint8_t code) {
        std::array<uint8_t, AppletiniMemoryApi::STATUS_SIZE> payload{};
        size_t size = 0;
        if (number == 0) {
            for (uint8_t i = 0; i < max_units; ++i) if (unit(i).present) ++payload[0];
            if (code == AppletiniMemoryApi::SELECTOR) {
                m_amem.status(payload.data(), m_memory);
                size = AppletiniMemoryApi::STATUS_SIZE;
            } else if (code == 0) size = 8;
            else if (code == 3) {
                payload[8] = 12;
                std::memcpy(payload.data() + 9, "Appletini SP", 12);
                std::fill(payload.begin() + 21, payload.begin() + 25, ' ');
                payload[27] = 1; size = 29; // Firmware's DIB version remains 1,0.
            }
        } else {
            const Unit info = unit(number - 1);
            if (!info.present) { m_response.push_back(no_device); return; }
            payload[0] = info.protected_media ? 0xFC : 0xF8;
            payload[1] = info.blocks; payload[2] = info.blocks >> 8;
            payload[3] = info.blocks >> 16;
            if (code == 0) size = 4;
            else if (code == 3) {
                payload[4] = 12;
                std::memcpy(payload.data() + 5, "Appletini HD", 12);
                std::fill(payload.begin() + 17, payload.begin() + 21, ' ');
                payload[21] = 2; payload[22] = 0x20; payload[23] = 1; size = 25;
            }
        }
        if (!size) { m_response.push_back(badctl); return; }
        append({ok, static_cast<uint8_t>(size), 0});
        m_response.insert(m_response.end(), payload.begin(), payload.begin() + size);
    }
    void block_command(uint8_t command, uint8_t index, uint32_t block, size_t prefix) {
        if (command == 3 && prefix == 10) { m_response.push_back(no_write); return; }
        if (command != 1 && command != 2) { m_response.push_back(badctl); return; }
        const Unit info = unit(index);
        uint8_t result = !info.present ? no_device :
            (command == 2 && info.protected_media ? no_write :
             (block >= info.blocks ? io_error : ok));
        std::array<uint8_t, 512> data{};
        if (result == ok && command == 1) {
            if (index == m_ramunit) std::memcpy(data.data(), m_ram.data() + size_t{block} * 512, 512);
            else result = m_read(index, block, data.data());
        } else if (result == ok && command == 2) {
            if (m_command.size() < prefix + 512) result = io_error;
            else if (index == m_ramunit) std::memcpy(m_ram.data() + size_t{block} * 512, m_command.data() + prefix, 512);
            else result = m_write(index, block, m_command.data() + prefix);
        }
        m_response.push_back(result);
        if (command == 1 && result == ok) m_response.insert(m_response.end(), data.begin(), data.end());
    }
};
