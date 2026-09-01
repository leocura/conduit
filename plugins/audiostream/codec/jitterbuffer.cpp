/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "jitterbuffer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
/// Comfortably above any Opus frame the profiles can produce.
constexpr int maxPacketSize = 1500;
/// Past this the link is not jittery, it is broken, and holding more only delays admitting that.
constexpr int ceilingMs = 400;
/// How long the measured need has to stay below target before the target gives a frame back.
constexpr qint64 shrinkIntervalMs = 5000;
/// RFC 3550's smoothing constant for the interarrival jitter estimate.
constexpr double jitterGain = 1.0 / 16.0;
}

void JitterBuffer::start(int rate, int frameMs, int targetMs)
{
    m_rate = rate;
    m_frameMs = qMax(1, frameMs);
    m_floorMs = qMax(m_frameMs, targetMs);
    m_maxMs = qMax(m_floorMs * 2, ceilingMs);

    std::uint32_t slots = 1;
    while (slots < std::uint32_t(m_maxMs / m_frameMs) * 2) {
        slots <<= 1;
    }
    m_slots.assign(std::size_t(slots), Slot());
    for (Slot &slot : m_slots) {
        slot.data.assign(std::size_t(maxPacketSize), 0);
    }
    m_mask = slots - 1;

    reset();
    m_targetMs = m_floorMs;
}

void JitterBuffer::setFloorMs(int targetMs)
{
    // Clamped to what start() sized the slots for, so a profile change can never ask the buffer to
    // hold more packets than it has room for
    m_floorMs = qBound(m_frameMs, targetMs, m_maxMs);
    // Up now, down at the usual pace: shrinking as fast as the target grows is what oscillates
    m_targetMs = qMax(m_targetMs, m_floorMs);
}

void JitterBuffer::reset()
{
    for (Slot &slot : m_slots) {
        slot.filled = false;
        slot.size = 0;
    }
    m_started = false;
    m_haveTransit = false;
    m_jitter = 0.0;
    m_calmSinceMs = 0;
}

JitterBuffer::Slot *JitterBuffer::slotFor(quint16 sequence)
{
    return &m_slots[std::size_t(sequence) & m_mask];
}

bool JitterBuffer::insert(quint16 sequence, quint32 timestamp, const unsigned char *payload, int size, qint64 arrivalMs)
{
    if (size <= 0 || size > maxPacketSize || m_slots.empty()) {
        return false;
    }

    // RFC 3550: the jitter is the smoothed difference in transit time, in timestamp units
    const qint64 transit = arrivalMs * m_rate / 1000 - qint64(timestamp);
    if (m_haveTransit) {
        m_jitter += (std::abs(double(transit - m_lastTransit)) - m_jitter) * jitterGain;
    }
    m_lastTransit = transit;
    m_haveTransit = true;

    if (!m_started) {
        m_started = true;
        m_playhead = sequence;
        m_highest = sequence;
        m_calmSinceMs = arrivalMs;
    }

    const qint16 ahead = qint16(sequence - m_playhead);
    if (ahead < 0) {
        ++m_late;
        return false;
    }
    // Further ahead than the buffer can hold is a stream that restarted, not a reorder
    if (std::size_t(ahead) >= m_slots.size()) {
        reset();
        m_started = true;
        m_playhead = sequence;
        m_highest = sequence;
        m_calmSinceMs = arrivalMs;
    }

    Slot *slot = slotFor(sequence);
    if (slot->filled && slot->sequence == sequence) {
        ++m_duplicated;
        return false;
    }

    std::memcpy(slot->data.data(), payload, std::size_t(size));
    slot->size = size;
    slot->sequence = sequence;
    slot->filled = true;
    ++m_received;

    if (qint16(sequence - m_highest) > 0) {
        m_highest = sequence;
    }
    adaptTarget(arrivalMs);
    return true;
}

void JitterBuffer::adaptTarget(qint64 nowMs)
{
    // Two standard deviations of arrival spread, plus the frame we are always waiting on anyway
    const int needMs = qMax(m_floorMs, int(2.0 * jitterMs() + m_frameMs + 0.5));

    if (needMs > m_targetMs) {
        m_targetMs = qMin(needMs, m_maxMs);
        m_calmSinceMs = nowMs;
        return;
    }
    if (needMs < m_targetMs && nowMs - m_calmSinceMs >= shrinkIntervalMs) {
        m_targetMs = qMax(m_floorMs, m_targetMs - m_frameMs);
        m_calmSinceMs = nowMs;
    }
}

JitterBuffer::Next JitterBuffer::pop(const unsigned char **payload, int *size, const unsigned char **fec, int *fecSize)
{
    *payload = nullptr;
    *size = 0;
    *fec = nullptr;
    *fecSize = 0;

    if (!m_started) {
        return Next::Nothing;
    }

    const qint16 span = qint16(m_highest - m_playhead);
    if (span < 0 || (span + 1) * m_frameMs <= m_targetMs) {
        return Next::Nothing;
    }

    Slot *slot = slotFor(m_playhead);
    const quint16 due = m_playhead;
    ++m_playhead;

    if (slot->filled && slot->sequence == due) {
        slot->filled = false;
        *payload = slot->data.data();
        *size = slot->size;
        return Next::Packet;
    }

    // Opus carries the previous frame's FEC data in the next packet, so a single gap is recoverable
    Slot *following = slotFor(quint16(due + 1));
    if (following->filled && following->sequence == quint16(due + 1)) {
        *fec = following->data.data();
        *fecSize = following->size;
    }
    ++m_lost;
    return Next::Gap;
}

int JitterBuffer::targetMs() const
{
    return m_targetMs;
}

int JitterBuffer::heldMs() const
{
    if (!m_started) {
        return 0;
    }
    const qint16 span = qint16(m_highest - m_playhead);
    return span < 0 ? 0 : (span + 1) * m_frameMs;
}

double JitterBuffer::jitterMs() const
{
    return m_jitter * 1000.0 / m_rate;
}

quint64 JitterBuffer::received() const
{
    return m_received;
}

quint64 JitterBuffer::lost() const
{
    return m_lost;
}

quint64 JitterBuffer::late() const
{
    return m_late;
}

quint64 JitterBuffer::duplicated() const
{
    return m_duplicated;
}
