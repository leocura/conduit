/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

/**
 * Single producer, single consumer, wait-free at both ends. Interleaved float frames.
 *
 * resize() allocates and is the only part that may not run from an audio callback. Capacity is
 * rounded up to a power of two so that the free-running 32 bit positions wrap without a modulo.
 */
class RingBuffer
{
public:
    void resize(std::uint32_t frames, std::uint32_t channels)
    {
        std::uint32_t capacity = 1;
        while (capacity < frames) {
            capacity <<= 1;
        }
        m_capacity = capacity;
        m_mask = capacity - 1;
        m_channels = channels;
        m_data.assign(std::size_t(capacity) * channels, 0.0f);
        m_write.store(0, std::memory_order_relaxed);
        m_read.store(0, std::memory_order_relaxed);
    }

    std::uint32_t capacity() const
    {
        return m_capacity;
    }

    std::uint32_t channels() const
    {
        return m_channels;
    }

    std::uint32_t readable() const
    {
        return m_write.load(std::memory_order_acquire) - m_read.load(std::memory_order_acquire);
    }

    std::uint32_t writable() const
    {
        return m_capacity - readable();
    }

    /// Producer side. Short writes mean the consumer is behind; the surplus is dropped.
    std::uint32_t write(const float *frames, std::uint32_t count)
    {
        const std::uint32_t position = m_write.load(std::memory_order_relaxed);
        const std::uint32_t free = m_capacity - (position - m_read.load(std::memory_order_acquire));
        const std::uint32_t taken = std::min(count, free);

        const std::uint32_t offset = position & m_mask;
        const std::uint32_t first = std::min(taken, m_capacity - offset);
        std::memcpy(m_data.data() + std::size_t(offset) * m_channels, frames, std::size_t(first) * m_channels * sizeof(float));
        if (taken > first) {
            std::memcpy(m_data.data(), frames + std::size_t(first) * m_channels, std::size_t(taken - first) * m_channels * sizeof(float));
        }

        m_write.store(position + taken, std::memory_order_release);
        return taken;
    }

    /// Consumer side. Short reads mean the producer is behind; the caller decides what to play.
    std::uint32_t read(float *frames, std::uint32_t count)
    {
        const std::uint32_t position = m_read.load(std::memory_order_relaxed);
        const std::uint32_t filled = m_write.load(std::memory_order_acquire) - position;
        const std::uint32_t taken = std::min(count, filled);

        const std::uint32_t offset = position & m_mask;
        const std::uint32_t first = std::min(taken, m_capacity - offset);
        std::memcpy(frames, m_data.data() + std::size_t(offset) * m_channels, std::size_t(first) * m_channels * sizeof(float));
        if (taken > first) {
            std::memcpy(frames + std::size_t(first) * m_channels, m_data.data(), std::size_t(taken - first) * m_channels * sizeof(float));
        }

        m_read.store(position + taken, std::memory_order_release);
        return taken;
    }

private:
    std::vector<float> m_data;
    std::atomic<std::uint32_t> m_write{0};
    std::atomic<std::uint32_t> m_read{0};
    std::uint32_t m_capacity = 0;
    std::uint32_t m_mask = 0;
    std::uint32_t m_channels = 0;
};
