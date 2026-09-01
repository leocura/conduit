/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <cstdint>
#include <vector>

#include <QtGlobal>

/**
 * Holds arriving packets long enough to put them back in order, and no longer than it has to.
 *
 * It buffers *encoded* packets, not decoded PCM. An Opus decoder carries state from one frame to
 * the next, so frames have to reach it in order or not at all; reinserting a packet that arrived
 * late is only possible before it is decoded.
 *
 * The target grows the moment the measured jitter asks for it and shrinks one frame at a time after
 * a quiet spell, because a target that follows the jitter down as fast as it followed it up spends
 * its life oscillating.
 *
 * Nothing here allocates after start().
 */
class JitterBuffer
{
public:
    enum class Next {
        /// Nothing is due yet, which is the normal answer while the buffer fills to target.
        Nothing,
        /// A packet is due; @p payload points into the buffer and stays valid until the next call.
        Packet,
        /// The packet that was due never arrived. Conceal it.
        Gap,
    };

    /// @p targetMs is the profile's target and the floor the adaptive target never goes below.
    void start(int rate, int frameMs, int targetMs);

    /// A mid-session `update` moving the latency profile. Never resizes: the slots are sized once.
    void setFloorMs(int targetMs);

    /// False when the packet was dropped as late, as a duplicate, or as too large to hold.
    bool insert(quint16 sequence, quint32 timestamp, const unsigned char *payload, int size, qint64 arrivalMs);

    /// One frame's worth. On Gap, @p fec points at the *next* packet when it is already here, which
    /// is what Opus needs to recover the missing frame from its inband FEC.
    Next pop(const unsigned char **payload, int *size, const unsigned char **fec, int *fecSize);

    /// Forgets the stream. The next insert() starts a new one.
    void reset();

    int targetMs() const;
    /// What the buffer is sitting on right now, which is what `bufferMs` reports.
    int heldMs() const;
    double jitterMs() const;

    quint64 received() const;
    quint64 lost() const;
    quint64 late() const;
    quint64 duplicated() const;

private:
    void adaptTarget(qint64 nowMs);

    struct Slot {
        std::vector<unsigned char> data;
        int size = 0;
        quint16 sequence = 0;
        bool filled = false;
    };

    Slot *slotFor(quint16 sequence);

    std::vector<Slot> m_slots;
    quint32 m_mask = 0;

    int m_rate = 48000;
    int m_frameMs = 10;
    int m_floorMs = 20;
    int m_maxMs = 400;
    int m_targetMs = 20;

    bool m_started = false;
    quint16 m_playhead = 0;
    quint16 m_highest = 0;

    /// RFC 3550 interarrival jitter, in RTP timestamp units.
    double m_jitter = 0.0;
    bool m_haveTransit = false;
    qint64 m_lastTransit = 0;
    qint64 m_calmSinceMs = 0;

    quint64 m_received = 0;
    quint64 m_lost = 0;
    quint64 m_late = 0;
    quint64 m_duplicated = 0;
};
