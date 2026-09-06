/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <atomic>

#include <pipewire/pipewire.h>

#include "audioengine.h"

/**
 * One pw_stream carrying a media.class of Audio/Sink or Audio/Source, which is what makes it show
 * up as a device rather than as a stream. The node belongs to our client connection, so it goes
 * away with the process even on SIGKILL - nothing is loaded into the server that could be left
 * behind.
 */
class PipeWireEngine : public AudioEngine
{
public:
    ~PipeWireEngine() override;

    bool start(Role role, const Format &format, const QString &nodeName, const QString &description) override;
    void stop() override;
    bool isRunning() const override;
    bool failed() const override;

    RingBuffer *buffer() override;

    quint64 xruns() const override;
    quint64 frames() const override;
    void resetStats() override;

    static void onProcessTrampoline(void *data);
    static void onStateChangedTrampoline(void *data, pw_stream_state old, pw_stream_state state, const char *error);

private:
    void process();

    pw_thread_loop *m_loop = nullptr;
    pw_stream *m_stream = nullptr;
    spa_hook m_listener = {};

    RingBuffer m_buffer;
    Role m_role = Role::Capture;
    Format m_format;
    std::uint32_t m_quantum = 0;
    std::uint32_t m_stride = 0;

    std::atomic<quint64> m_xruns{0};
    std::atomic<quint64> m_frames{0};
    std::atomic<bool> m_failed{false};
    /// Tells a state change we asked for apart from one the server made on its own.
    std::atomic<bool> m_stopping{false};
};
