/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <QString>

struct OpusEncoder;
struct OpusDecoder;

/**
 * The three latency profiles of PROTOCOL.md, in one place. The offer, the encoder and the jitter
 * buffer all read the same numbers from here, so they cannot drift apart.
 */
namespace AudioProfile
{
struct Profile {
    int frameMs;
    /// The range the sender's rate control moves in, per PROTOCOL.md's profile table.
    int minBitrate;
    int maxBitrate;
    /// What the receiver holds before it starts playing, and how deep its ring has to be.
    int jitterMs;
    bool lowDelay;
};

Profile forName(const QString &latencyProfile);

/// The frame durations Opus can actually encode. Anything else in an offer is refused, not clamped.
bool isSupportedFrameMs(int frameMs);
}

/**
 * One direction of Opus. An instance is either an encoder or a decoder, never both, because a
 * session only ever moves audio one way.
 */
class OpusCodec
{
public:
    struct Parameters {
        int rate = 48000;
        int channels = 2;
        int frameMs = 10;
        int bitrate = 160000;
        bool lowDelay = true;
        bool fec = false;
    };

    static Parameters parametersFor(const QString &latencyProfile, int rate, int channels, int maxBitrate);

    OpusCodec() = default;
    ~OpusCodec();

    /// Movable, never copyable: two objects owning one opus_encoder_create() would free it twice.
    OpusCodec(const OpusCodec &) = delete;
    OpusCodec &operator=(const OpusCodec &) = delete;
    OpusCodec(OpusCodec &&other) noexcept;
    OpusCodec &operator=(OpusCodec &&other) noexcept;

    bool startEncoder(const Parameters &parameters);
    bool startDecoder(const Parameters &parameters);
    void stop();

    /// Frames per packet, which is what encode() consumes and decode() produces.
    int frameSize() const;
    int channels() const;

    void setBitrate(int bitrate);
    /// What the encoder assumes about the network, and therefore how much FEC it spends bits on.
    void setPacketLossPercent(int percent);

    /// Bytes written to @p packet, or -1.
    int encode(const float *pcm, unsigned char *packet, int capacity);

    /// Frames written to @p pcm, or -1. A null @p packet conceals one lost frame.
    int decode(const unsigned char *packet, int size, float *pcm, int capacity);

    /// Recovers the *previous* frame from the FEC data carried in @p packet.
    int decodeFec(const unsigned char *packet, int size, float *pcm, int capacity);

private:
    OpusEncoder *m_encoder = nullptr;
    OpusDecoder *m_decoder = nullptr;
    Parameters m_parameters;
};
