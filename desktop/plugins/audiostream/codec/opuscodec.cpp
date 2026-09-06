/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "opuscodec.h"

#include <utility>

#include <opus.h>

AudioProfile::Profile AudioProfile::forName(const QString &latencyProfile)
{
    if (latencyProfile == QLatin1String("balanced")) {
        return {20, 128000, 192000, 60, false};
    }
    if (latencyProfile == QLatin1String("stable")) {
        return {20, 96000, 160000, 200, false};
    }
    return {10, 96000, 160000, 20, true};
}

bool AudioProfile::isSupportedFrameMs(int frameMs)
{
    // Opus also does 2.5 ms, which an integer field cannot express
    return frameMs == 5 || frameMs == 10 || frameMs == 20 || frameMs == 40 || frameMs == 60;
}

OpusCodec::Parameters OpusCodec::parametersFor(const QString &latencyProfile, int rate, int channels, int maxBitrate)
{
    const AudioProfile::Profile profile = AudioProfile::forName(latencyProfile);

    Parameters parameters;
    parameters.rate = rate;
    parameters.channels = channels;
    parameters.frameMs = profile.frameMs;
    parameters.bitrate = maxBitrate > 0 ? qMin(maxBitrate, profile.maxBitrate) : profile.maxBitrate;
    parameters.lowDelay = profile.lowDelay;
    return parameters;
}

OpusCodec::~OpusCodec()
{
    stop();
}

OpusCodec::OpusCodec(OpusCodec &&other) noexcept
    : m_encoder(std::exchange(other.m_encoder, nullptr))
    , m_decoder(std::exchange(other.m_decoder, nullptr))
    , m_parameters(other.m_parameters)
{
}

OpusCodec &OpusCodec::operator=(OpusCodec &&other) noexcept
{
    if (this != &other) {
        stop();
        m_encoder = std::exchange(other.m_encoder, nullptr);
        m_decoder = std::exchange(other.m_decoder, nullptr);
        m_parameters = other.m_parameters;
    }
    return *this;
}

bool OpusCodec::startEncoder(const Parameters &parameters)
{
    stop();
    m_parameters = parameters;

    int error = OPUS_OK;
    m_encoder =
        opus_encoder_create(parameters.rate, parameters.channels, parameters.lowDelay ? OPUS_APPLICATION_RESTRICTED_LOWDELAY : OPUS_APPLICATION_AUDIO, &error);
    if (error != OPUS_OK || !m_encoder) {
        m_encoder = nullptr;
        return false;
    }

    opus_encoder_ctl(m_encoder, OPUS_SET_BITRATE(parameters.bitrate));
    opus_encoder_ctl(m_encoder, OPUS_SET_INBAND_FEC(parameters.fec ? 1 : 0));
    // Bandwidth we do not need to save, and a receiver clock that does not have to guess at silence
    opus_encoder_ctl(m_encoder, OPUS_SET_DTX(0));
    opus_encoder_ctl(m_encoder, OPUS_SET_SIGNAL(OPUS_AUTO));
    return true;
}

bool OpusCodec::startDecoder(const Parameters &parameters)
{
    stop();
    m_parameters = parameters;

    int error = OPUS_OK;
    m_decoder = opus_decoder_create(parameters.rate, parameters.channels, &error);
    if (error != OPUS_OK || !m_decoder) {
        m_decoder = nullptr;
        return false;
    }
    return true;
}

void OpusCodec::stop()
{
    if (m_encoder) {
        opus_encoder_destroy(m_encoder);
        m_encoder = nullptr;
    }
    if (m_decoder) {
        opus_decoder_destroy(m_decoder);
        m_decoder = nullptr;
    }
}

int OpusCodec::frameSize() const
{
    return m_parameters.rate * m_parameters.frameMs / 1000;
}

int OpusCodec::channels() const
{
    return m_parameters.channels;
}

void OpusCodec::setBitrate(int bitrate)
{
    m_parameters.bitrate = bitrate;
    if (m_encoder) {
        opus_encoder_ctl(m_encoder, OPUS_SET_BITRATE(bitrate));
    }
}

void OpusCodec::setPacketLossPercent(int percent)
{
    if (m_encoder) {
        opus_encoder_ctl(m_encoder, OPUS_SET_PACKET_LOSS_PERC(qBound(0, percent, 100)));
    }
}

int OpusCodec::encode(const float *pcm, unsigned char *packet, int capacity)
{
    if (!m_encoder) {
        return -1;
    }

    const int written = opus_encode_float(m_encoder, pcm, frameSize(), packet, capacity);
    return written < 0 ? -1 : written;
}

int OpusCodec::decode(const unsigned char *packet, int size, float *pcm, int capacity)
{
    if (!m_decoder || capacity < frameSize()) {
        return -1;
    }

    const int decoded = opus_decode_float(m_decoder, packet, packet ? size : 0, pcm, frameSize(), 0);
    return decoded < 0 ? -1 : decoded;
}

int OpusCodec::decodeFec(const unsigned char *packet, int size, float *pcm, int capacity)
{
    if (!m_decoder || !packet || capacity < frameSize()) {
        return -1;
    }

    const int decoded = opus_decode_float(m_decoder, packet, size, pcm, frameSize(), 1);
    return decoded < 0 ? -1 : decoded;
}
