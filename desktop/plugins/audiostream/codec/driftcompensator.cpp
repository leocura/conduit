/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "driftcompensator.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include <soxr.h>

namespace
{
/// PROTOCOL.md's bound. Beyond this the two ends do not have a drift problem, they have a bug.
constexpr double maxPpm = 200.0;
/// How fast the correction is allowed to move. Slewed, never stepped.
constexpr double slewPpmPerSecond = 20.0;
/// The fill average window, long enough that jitter averages out and only the clocks are left.
constexpr double windowSeconds = 30.0;
/// Fraction of each observed trend that is taken up, so that noise in one window averages out
/// instead of being believed whole.
constexpr double trendGain = 0.5;
/// Below this the trend is indistinguishable from the noise in the average that produced it.
constexpr double trendDeadbandPpm = 2.0;
/// How long the residual level error is given to work itself off. Deliberately much longer than the
/// window: the trend term is what answers the drift, and this only has to recentre what is left.
constexpr double recoverySeconds = 300.0;
}

DriftCompensator::~DriftCompensator()
{
    stop();
}

DriftCompensator::DriftCompensator(DriftCompensator &&other) noexcept
    : m_soxr(std::exchange(other.m_soxr, nullptr))
    , m_rate(other.m_rate)
    , m_channels(other.m_channels)
    , m_targetFrames(other.m_targetFrames)
    , m_weight(other.m_weight)
    , m_fill(other.m_fill)
    , m_windowStart(other.m_windowStart)
    , m_ticks(other.m_ticks)
    , m_ticksPerWindow(other.m_ticksPerWindow)
    , m_correction(other.m_correction)
    , m_ratio(other.m_ratio)
    , m_slewPerFrame(other.m_slewPerFrame)
{
}

DriftCompensator &DriftCompensator::operator=(DriftCompensator &&other) noexcept
{
    if (this != &other) {
        stop();
        m_soxr = std::exchange(other.m_soxr, nullptr);
        m_rate = other.m_rate;
        m_channels = other.m_channels;
        m_targetFrames = other.m_targetFrames;
        m_weight = other.m_weight;
        m_fill = other.m_fill;
        m_windowStart = other.m_windowStart;
        m_ticks = other.m_ticks;
        m_ticksPerWindow = other.m_ticksPerWindow;
        m_correction = other.m_correction;
        m_ratio = other.m_ratio;
        m_slewPerFrame = other.m_slewPerFrame;
    }
    return *this;
}

bool DriftCompensator::start(int rate, int channels, int frameMs, int targetFrames)
{
    stop();

    m_rate = rate;
    m_channels = channels;
    m_targetFrames = targetFrames;
    m_fill = double(targetFrames);
    m_windowStart = double(targetFrames);
    m_correction = 0.0;
    m_ticks = 0;
    m_ratio = 1.0;

    const double frameSeconds = double(frameMs) / 1000.0;
    m_weight = std::min(1.0, frameSeconds / windowSeconds);
    m_slewPerFrame = slewPpmPerSecond * 1e-6 * frameSeconds;
    m_ticksPerWindow = std::max(1, int(windowSeconds / frameSeconds));

    soxr_error_t error = nullptr;
    soxr_io_spec_t io = soxr_io_spec(SOXR_FLOAT32_I, SOXR_FLOAT32_I);
    // Cubic interpolation: the correction never exceeds 200 ppm, so there is nothing here that a
    // longer filter would resolve, and a longer filter would add delay to the path we are budgeting
    soxr_quality_spec_t quality = soxr_quality_spec(SOXR_QQ, SOXR_VR);
    m_soxr = soxr_create(1, 1, unsigned(channels), &error, &io, &quality, nullptr);
    if (error || !m_soxr) {
        m_soxr = nullptr;
        return false;
    }

    soxr_set_io_ratio(m_soxr, m_ratio, 0);
    return true;
}

void DriftCompensator::stop()
{
    if (m_soxr) {
        soxr_delete(m_soxr);
        m_soxr = nullptr;
    }
}

void DriftCompensator::observe(std::uint32_t fillFrames)
{
    m_fill += (double(fillFrames) - m_fill) * m_weight;

    // The trend of the fill over the window *is* the clock mismatch, in seconds of audio per
    // second, so it is taken up directly rather than inferred from how far the level has strayed.
    // Correcting on the level alone leaves a steady offset proportional to the drift, and the lag
    // of the average that measures it turns the loop into a slow oscillation.
    if (++m_ticks >= m_ticksPerWindow) {
        const double trend = (m_fill - m_windowStart) / (windowSeconds * double(m_rate));
        if (std::abs(trend) > trendDeadbandPpm * 1e-6) {
            m_correction = std::clamp(m_correction + trend * trendGain, -maxPpm * 1e-6, maxPpm * 1e-6);
        }
        m_windowStart = m_fill;
        m_ticks = 0;
    }

    // What is left is where the level sits, which only has to be recentred, slowly
    const double levelError = (m_fill - double(m_targetFrames)) / double(m_rate);
    const double wanted = std::clamp(m_correction + levelError / recoverySeconds, -maxPpm * 1e-6, maxPpm * 1e-6);

    const double step = std::clamp(wanted - (m_ratio - 1.0), -m_slewPerFrame, m_slewPerFrame);
    m_ratio += step;
}

int DriftCompensator::process(const float *in, int frames, float *out, int capacity)
{
    if (!m_soxr) {
        const int taken = std::min(frames, capacity);
        std::memcpy(out, in, std::size_t(taken) * std::size_t(m_channels) * sizeof(float));
        return taken;
    }

    soxr_set_io_ratio(m_soxr, m_ratio, std::size_t(frames));

    std::size_t consumed = 0;
    std::size_t produced = 0;
    if (soxr_process(m_soxr, in, std::size_t(frames), &consumed, out, std::size_t(capacity), &produced) != nullptr) {
        return 0;
    }
    return int(produced);
}

double DriftCompensator::driftPpm() const
{
    return (m_ratio - 1.0) * 1e6;
}
