/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

/**
 * The sender's rate control, driven by what the receiver reports in `stats`.
 *
 * Down fast and up slowly, deliberately asymmetric: backing off costs a little quality on a link
 * that is already losing packets, while probing upward costs packets on a link that was working.
 *
 * One report covers about two seconds, which is the averaging. A single dropped packet cannot move
 * the rate; a link that is losing 5% of two seconds of audio is not having a blip.
 */
class BitrateController
{
public:
    /// Loss at or above this is what the encoder spends FEC bits on, and where the rate stops climbing.
    static constexpr int lossyPercent = 1;

    void start(int minBitrate, int maxBitrate, int bitrate);
    /// A mid-session `update` moves the ceiling; the current rate follows it down.
    void setCeiling(int maxBitrate);

    /// @p lossPercent is over the last report, never the session total. Returns the rate to use.
    int report(int lossPercent);

    int bitrate() const;

private:
    int m_min = 96000;
    int m_max = 160000;
    int m_bitrate = 160000;
    int m_calmReports = 0;
};
