/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <memory>

#include <QString>

#include "ringbuffer.h"

/**
 * The audio device side of a session, backend neutral.
 *
 * Exactly one node per engine, because a session only ever moves audio one way.
 */
class AudioEngine
{
public:
    enum class Role {
        /// A virtual sink. Applications play into it, we read what they played.
        Capture,
        /// A virtual source. Applications record from it, we supply what they get.
        Playback,
    };

    struct Format {
        int rate = 48000;
        int channels = 2;
        int frameMs = 10;
    };

    virtual ~AudioEngine() = default;

    virtual bool start(Role role, const Format &format, const QString &nodeName, const QString &description) = 0;
    virtual void stop() = 0;
    virtual bool isRunning() const = 0;

    /// The node went away under us - the server exited, or the graph could not keep it running.
    /// Set from the audio thread and polled from the event loop; there is nothing to do about it
    /// inside the callback but say so.
    virtual bool failed() const = 0;

    /// Read from it in Capture, write into it in Playback. Valid between start() and stop().
    virtual RingBuffer *buffer() = 0;

    /// Overruns and underruns seen by the audio callback, plus buffers it was never handed.
    virtual quint64 xruns() const = 0;
    virtual quint64 frames() const = 0;
    /// Discards the counters above. For priming a Playback ring before anyone is listening.
    virtual void resetStats() = 0;

    /// Null when no backend is available on this machine.
    static std::unique_ptr<AudioEngine> create();
};
