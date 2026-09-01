/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <cstdint>

#include <QtGlobal>

typedef struct soxr *soxr_t;

/**
 * Keeps the playback buffer at its target when the two ends disagree about what a second is.
 *
 * Sender and receiver crystals differ by tens of ppm, which is inaudible per frame and fatal per
 * hour: at 50 ppm the buffer moves 180 ms in an hour, so a link that sounds perfect for ten minutes
 * stutters forever afterwards. The fill is averaged over 30 seconds - long enough that network
 * jitter averages out and only the clock difference is left - and the difference from target drives
 * a fractional resampling ratio.
 *
 * Corrections are bounded to +/- 200 ppm and slewed, never stepped. Dropping or duplicating whole
 * frames would be simpler and is not an option: it is audible.
 */
class DriftCompensator
{
public:
    ~DriftCompensator();

    DriftCompensator() = default;

    /// Movable, never copyable: two objects owning one soxr_create() would free it twice.
    DriftCompensator(const DriftCompensator &) = delete;
    DriftCompensator &operator=(const DriftCompensator &) = delete;
    DriftCompensator(DriftCompensator &&other) noexcept;
    DriftCompensator &operator=(DriftCompensator &&other) noexcept;

    /// @p targetFrames is the playback buffer fill this aims to hold.
    bool start(int rate, int channels, int frameMs, int targetFrames);
    void stop();

    /// The playback buffer's fill, sampled once per frame handed to process().
    void observe(std::uint32_t fillFrames);

    /// Resamples @p frames of interleaved input. Returns frames written, which is near but rarely
    /// exactly @p frames. @p capacity must have room for the ratio running slow.
    int process(const float *in, int frames, float *out, int capacity);

    /// What is being corrected for, positive when the sender's clock runs fast relative to ours.
    double driftPpm() const;

private:
    soxr_t m_soxr = nullptr;

    int m_rate = 48000;
    int m_channels = 2;
    int m_targetFrames = 0;

    /// Weight of one frame in the 30 second average.
    double m_weight = 0.0;
    double m_fill = 0.0;
    /// The average as it stood one window ago, which is what the trend is measured against.
    double m_windowStart = 0.0;
    int m_ticks = 0;
    int m_ticksPerWindow = 1;

    /// The clock mismatch as it has been taken up so far, as a fraction, not ppm.
    double m_correction = 0.0;
    double m_ratio = 1.0;
    double m_slewPerFrame = 0.0;
};
