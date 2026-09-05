/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "pipewireengine.h"

#include <mutex>

#include <spa/param/audio/format-utils.h>
#include <spa/utils/result.h>

#include "audiostream_engine_debug.h"

namespace
{
/// How much slack the ring gets between the audio callback and whoever else is on the other end.
constexpr int quantaOfSlack = 8;

const pw_stream_events streamEvents = {
    .version = PW_VERSION_STREAM_EVENTS,
    .state_changed = &PipeWireEngine::onStateChangedTrampoline,
    .process = &PipeWireEngine::onProcessTrampoline,
};
}

PipeWireEngine::~PipeWireEngine()
{
    stop();
}

bool PipeWireEngine::start(Role role, const Format &format, const QString &nodeName, const QString &description)
{
    static std::once_flag initialized;
    std::call_once(initialized, [] {
        pw_init(nullptr, nullptr);
    });

    if (m_loop) {
        return false;
    }

    m_role = role;
    m_format = format;
    m_quantum = std::uint32_t(format.rate * format.frameMs / 1000);
    m_stride = std::uint32_t(sizeof(float)) * std::uint32_t(format.channels);
    m_buffer.resize(m_quantum * quantaOfSlack, std::uint32_t(format.channels));
    m_xruns.store(0);
    m_frames.store(0);
    m_failed.store(false);
    m_stopping.store(false);

    m_loop = pw_thread_loop_new("kdeconnect-audio", nullptr);
    if (!m_loop) {
        qCWarning(KDECONNECT_AUDIOSTREAM_ENGINE) << "could not create the PipeWire loop";
        return false;
    }

    const QByteArray name = nodeName.toUtf8();
    const QByteArray label = description.toUtf8();
    pw_properties *props = pw_properties_new(PW_KEY_MEDIA_TYPE,
                                             "Audio",
                                             PW_KEY_MEDIA_CLASS,
                                             role == Role::Capture ? "Audio/Sink" : "Audio/Source",
                                             PW_KEY_NODE_NAME,
                                             name.constData(),
                                             PW_KEY_NODE_DESCRIPTION,
                                             label.constData(),
                                             PW_KEY_APP_NAME,
                                             "kdeconnect",
                                             // Or the session manager makes our node the default the moment it appears,
                                             // and the user's sound goes to the phone without them asking for it.
                                             // These two do that and nothing else: measured against null sinks carrying
                                             // one property each, a node with either of them still appears in Plasma's
                                             // output list. PW_KEY_NODE_VIRTUAL is the one that hides it there, which is
                                             // why it is not set - a device the user cannot select is not a device.
                                             "node.dont-fallback",
                                             "true",
                                             "node.ignore-default",
                                             "true",
                                             PW_KEY_PRIORITY_SESSION,
                                             "100",
                                             nullptr);
    pw_properties_setf(props, PW_KEY_NODE_LATENCY, "%u/%d", m_quantum, format.rate);

    m_stream = pw_stream_new_simple(pw_thread_loop_get_loop(m_loop), name.constData(), props, &streamEvents, this);
    if (!m_stream) {
        qCWarning(KDECONNECT_AUDIOSTREAM_ENGINE) << "could not create the PipeWire stream";
        pw_thread_loop_destroy(m_loop);
        m_loop = nullptr;
        return false;
    }

    std::uint8_t podBuffer[1024];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(podBuffer, sizeof(podBuffer));
    spa_audio_info_raw info = {};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.rate = std::uint32_t(format.rate);
    info.channels = std::uint32_t(format.channels);
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;

    const spa_pod *params[1];
    params[0] = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);

    const int connected = pw_stream_connect(m_stream,
                                            role == Role::Capture ? PW_DIRECTION_INPUT : PW_DIRECTION_OUTPUT,
                                            PW_ID_ANY,
                                            static_cast<pw_stream_flags>(PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
                                            params,
                                            1);
    if (connected < 0) {
        qCWarning(KDECONNECT_AUDIOSTREAM_ENGINE) << "could not connect the PipeWire stream:" << spa_strerror(connected);
        stop();
        return false;
    }

    if (pw_thread_loop_start(m_loop) < 0) {
        qCWarning(KDECONNECT_AUDIOSTREAM_ENGINE) << "could not start the PipeWire loop";
        stop();
        return false;
    }

    return true;
}

void PipeWireEngine::stop()
{
    m_stopping.store(true, std::memory_order_relaxed);
    if (m_loop) {
        pw_thread_loop_stop(m_loop);
    }
    if (m_stream) {
        pw_stream_destroy(m_stream);
        m_stream = nullptr;
    }
    if (m_loop) {
        pw_thread_loop_destroy(m_loop);
        m_loop = nullptr;
    }
}

bool PipeWireEngine::isRunning() const
{
    return m_stream != nullptr;
}

bool PipeWireEngine::failed() const
{
    return m_failed.load(std::memory_order_relaxed);
}

RingBuffer *PipeWireEngine::buffer()
{
    return &m_buffer;
}

quint64 PipeWireEngine::xruns() const
{
    return m_xruns.load(std::memory_order_relaxed);
}

quint64 PipeWireEngine::frames() const
{
    return m_frames.load(std::memory_order_relaxed);
}

void PipeWireEngine::resetStats()
{
    m_xruns.store(0, std::memory_order_relaxed);
    m_frames.store(0, std::memory_order_relaxed);
}

void PipeWireEngine::onProcessTrampoline(void *data)
{
    static_cast<PipeWireEngine *>(data)->process();
}

void PipeWireEngine::onStateChangedTrampoline(void *data, pw_stream_state old, pw_stream_state state, const char *error)
{
    PipeWireEngine *engine = static_cast<PipeWireEngine *>(data);
    if (engine->m_stopping.load(std::memory_order_relaxed)) {
        return;
    }

    // Unconnected after the node had been placed in the graph is the server disappearing or the
    // node being removed under us; before that it is just the stream on its way up
    const bool lost = state == PW_STREAM_STATE_UNCONNECTED && old != PW_STREAM_STATE_CONNECTING;
    if (state == PW_STREAM_STATE_ERROR || lost) {
        qCWarning(KDECONNECT_AUDIOSTREAM_ENGINE) << "PipeWire stream lost:" << (error ? error : "node removed");
        engine->m_failed.store(true, std::memory_order_relaxed);
    }
}

/// Realtime. No allocation, no locks, no logging, no Qt.
void PipeWireEngine::process()
{
    pw_buffer *held = pw_stream_dequeue_buffer(m_stream);
    if (!held) {
        m_xruns.fetch_add(1, std::memory_order_relaxed);
        return;
    }

    spa_data &data = held->buffer->datas[0];
    if (data.data) {
        if (m_role == Role::Capture) {
            const std::uint32_t frames = data.chunk->size / m_stride;
            const float *samples = static_cast<const float *>(SPA_PTROFF(data.data, data.chunk->offset, void));
            if (m_buffer.write(samples, frames) < frames) {
                m_xruns.fetch_add(1, std::memory_order_relaxed);
            }
            m_frames.fetch_add(frames, std::memory_order_relaxed);
        } else {
            std::uint32_t frames = held->requested ? std::uint32_t(held->requested) : m_quantum;
            frames = std::min(frames, data.maxsize / m_stride);
            float *samples = static_cast<float *>(data.data);

            const std::uint32_t filled = m_buffer.read(samples, frames);
            if (filled < frames) {
                std::memset(samples + std::size_t(filled) * m_buffer.channels(), 0, std::size_t(frames - filled) * m_stride);
                m_xruns.fetch_add(1, std::memory_order_relaxed);
            }

            data.chunk->offset = 0;
            data.chunk->stride = std::int32_t(m_stride);
            data.chunk->size = frames * m_stride;
            held->size = frames;
            m_frames.fetch_add(frames, std::memory_order_relaxed);
        }
    }

    pw_stream_queue_buffer(m_stream, held);
}

std::unique_ptr<AudioEngine> AudioEngine::create()
{
    return std::make_unique<PipeWireEngine>();
}
