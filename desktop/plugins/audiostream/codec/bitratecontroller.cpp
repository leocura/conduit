/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "bitratecontroller.h"

#include <QtGlobal>

namespace
{
/// Loss this deep is congestion, not a stray packet, and the rate comes down at once.
constexpr int backoffPercent = 5;
constexpr double backoffFactor = 0.75;
/// Reports of clean audio before the rate is allowed to climb one step. Roughly ten seconds.
constexpr int calmReportsBeforeRecovery = 5;
/// Eight steps from floor to ceiling, so a full recovery takes over a minute.
constexpr int recoverySteps = 8;
/// Below this a step is too small to be worth the churn of reconfiguring the encoder.
constexpr int minimumStep = 4000;
}

void BitrateController::start(int minBitrate, int maxBitrate, int bitrate)
{
    m_max = maxBitrate;
    // A peer that asks for a ceiling below the profile's floor gets the ceiling, not an empty range
    m_min = qMin(minBitrate, maxBitrate);
    m_bitrate = qBound(m_min, bitrate, m_max);
    m_calmReports = 0;
}

void BitrateController::setCeiling(int maxBitrate)
{
    m_max = maxBitrate;
    m_min = qMin(m_min, m_max);
    m_bitrate = qBound(m_min, m_bitrate, m_max);
}

int BitrateController::report(int lossPercent)
{
    if (lossPercent >= backoffPercent) {
        m_bitrate = qMax(m_min, int(m_bitrate * backoffFactor));
        m_calmReports = 0;
        return m_bitrate;
    }
    // Loss that is not congestion still means the link has nothing to spare, so the rate holds
    // where it is rather than probing into it
    if (lossPercent >= lossyPercent) {
        m_calmReports = 0;
        return m_bitrate;
    }

    if (++m_calmReports >= calmReportsBeforeRecovery) {
        m_calmReports = 0;
        m_bitrate = qMin(m_max, m_bitrate + qMax(minimumStep, (m_max - m_min) / recoverySteps));
    }
    return m_bitrate;
}

int BitrateController::bitrate() const
{
    return m_bitrate;
}
