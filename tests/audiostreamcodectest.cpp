/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include <QTest>

#include <cmath>
#include <map>
#include <random>

#include "opuscodec.h"
#include "rtp.h"

namespace
{
constexpr int rate = 48000;
constexpr int channels = 2;
constexpr int packetCount = 200;
constexpr quint8 opusPayloadType = 96;
constexpr quint32 testSsrc = 0x5eed1234;

QList<float> makeSignal(int frames)
{
    QList<float> signal;
    signal.resize(qsizetype(frames) * channels);
    for (int frame = 0; frame < frames; ++frame) {
        const double t = double(frame) / rate;
        signal[frame * channels] = float(0.35 * std::sin(2.0 * M_PI * 440.0 * t) + 0.15 * std::sin(2.0 * M_PI * 1320.0 * t));
        signal[frame * channels + 1] = float(0.35 * std::sin(2.0 * M_PI * 587.33 * t) + 0.15 * std::sin(2.0 * M_PI * 1174.66 * t));
    }
    return signal;
}

/// Median of the per-segment SNR, so that a few concealed segments cannot drag the verdict down.
double medianSegmentalSnr(const QList<float> &reference, const QList<float> &output, qsizetype offset, int segmentFrames)
{
    QList<double> segments;
    const qsizetype length = qMin(reference.size(), output.size() - offset);

    for (qsizetype start = 0; start + qsizetype(segmentFrames) * channels <= length; start += qsizetype(segmentFrames) * channels) {
        double signal = 0.0;
        double noise = 0.0;
        for (qsizetype i = start; i < start + qsizetype(segmentFrames) * channels; ++i) {
            const double want = reference[i];
            const double got = output[offset + i];
            signal += want * want;
            noise += (want - got) * (want - got);
        }
        if (signal > 0.0) {
            segments += 10.0 * std::log10(signal / qMax(noise, 1e-12));
        }
    }

    if (segments.isEmpty()) {
        return -1000.0;
    }
    std::sort(segments.begin(), segments.end());
    return segments[segments.size() / 2];
}

/// Opus delays the signal. Find by how much rather than hardcoding a number that a profile change
/// would silently invalidate.
qsizetype bestOffset(const QList<float> &reference, const QList<float> &output)
{
    qsizetype best = 0;
    double bestSnr = -1000.0;
    for (qsizetype offset = 0; offset <= 480; ++offset) {
        const double snr = medianSegmentalSnr(reference.mid(0, 48000), output.mid(offset * channels, 48000 + 4800), 0, 960);
        if (snr > bestSnr) {
            bestSnr = snr;
            best = offset * channels;
        }
    }
    return best;
}
}

class AudioStreamCodecTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void packUnpackRoundTrips();
    void malformedPacketsAreDropped();
    void extensionsAndPaddingAreSkipped();
    void randomBytesNeverEscapeTheBuffer();
    void framingRoundTrips();
    void roundTripSurvivesLossReorderAndDuplication();
};

void AudioStreamCodecTest::packUnpackRoundTrips()
{
    const QByteArray payload("opus frame, honest");
    char buffer[64];

    Rtp::Header sent;
    sent.ssrc = testSsrc;
    sent.timestamp = 96000;
    sent.sequence = 65535;
    sent.payloadType = opusPayloadType;
    sent.marker = true;

    const qsizetype size = Rtp::pack(sent, payload.constData(), payload.size(), buffer, sizeof(buffer));
    QCOMPARE(size, Rtp::headerSize + payload.size());

    Rtp::Header received;
    const char *body = nullptr;
    qsizetype bodySize = 0;
    QVERIFY(Rtp::unpack(buffer, size, &received, &body, &bodySize));
    QCOMPARE(received.ssrc, sent.ssrc);
    QCOMPARE(received.timestamp, sent.timestamp);
    QCOMPARE(received.sequence, sent.sequence);
    QCOMPARE(received.payloadType, sent.payloadType);
    QCOMPARE(received.marker, sent.marker);
    QCOMPARE(QByteArray(body, bodySize), payload);

    QCOMPARE(Rtp::pack(sent, payload.constData(), payload.size(), buffer, Rtp::headerSize), qsizetype(0));
}

void AudioStreamCodecTest::malformedPacketsAreDropped()
{
    Rtp::Header header;
    const char *payload = nullptr;
    qsizetype payloadSize = 0;

    const auto dropped = [&](const QByteArray &packet) {
        return !Rtp::unpack(packet.constData(), packet.size(), &header, &payload, &payloadSize);
    };

    QByteArray good(Rtp::headerSize + 4, '\0');
    good[0] = char(0x80);
    good[1] = char(opusPayloadType);
    QVERIFY(!dropped(good));

    QVERIFY(dropped(QByteArray()));
    QVERIFY(dropped(good.left(Rtp::headerSize - 1)));

    QByteArray wrongVersion = good;
    wrongVersion[0] = char(0x40);
    QVERIFY(dropped(wrongVersion));
    wrongVersion[0] = char(0xc0);
    QVERIFY(dropped(wrongVersion));

    QByteArray tooManyContributors = good;
    tooManyContributors[0] = char(0x8f);
    QVERIFY(dropped(tooManyContributors));

    QByteArray extensionMissing = good.left(Rtp::headerSize + 2);
    extensionMissing[0] = char(0x90);
    QVERIFY(dropped(extensionMissing));

    QByteArray absurdExtension = good;
    absurdExtension[0] = char(0x90);
    absurdExtension[Rtp::headerSize + 2] = char(0xff);
    absurdExtension[Rtp::headerSize + 3] = char(0xff);
    QVERIFY(dropped(absurdExtension));

    QByteArray zeroPadding = good;
    zeroPadding[0] = char(0xa0);
    zeroPadding[zeroPadding.size() - 1] = char(0x00);
    QVERIFY(dropped(zeroPadding));

    QByteArray lyingPadding = good;
    lyingPadding[0] = char(0xa0);
    lyingPadding[lyingPadding.size() - 1] = char(0x40);
    QVERIFY(dropped(lyingPadding));
}

void AudioStreamCodecTest::extensionsAndPaddingAreSkipped()
{
    const QByteArray body("payload");
    const int contributors = 2;
    const int extensionWords = 2;
    const int padding = 3;

    QByteArray packet(Rtp::headerSize + contributors * 4 + 4 + extensionWords * 4 + body.size() + padding, char(0xcc));
    packet[0] = char(0x80 | 0x20 | 0x10 | contributors);
    packet[1] = char(opusPayloadType);

    const int extensionAt = Rtp::headerSize + contributors * 4;
    packet[extensionAt + 2] = char(0x00);
    packet[extensionAt + 3] = char(extensionWords);
    const int bodyAt = extensionAt + 4 + extensionWords * 4;
    packet.replace(bodyAt, body.size(), body);
    packet[packet.size() - 1] = char(padding);

    Rtp::Header header;
    const char *payload = nullptr;
    qsizetype payloadSize = 0;
    QVERIFY(Rtp::unpack(packet.constData(), packet.size(), &header, &payload, &payloadSize));
    QCOMPARE(QByteArray(payload, payloadSize), body);
}

void AudioStreamCodecTest::randomBytesNeverEscapeTheBuffer()
{
    std::mt19937 random(20260831);
    std::uniform_int_distribution<int> byte(0, 255);
    std::uniform_int_distribution<int> length(0, 64);

    for (int attempt = 0; attempt < 20000; ++attempt) {
        QByteArray packet(length(random), char(0));
        for (char &value : packet) {
            value = char(byte(random));
        }

        Rtp::Header header;
        const char *payload = nullptr;
        qsizetype payloadSize = 0;
        if (Rtp::unpack(packet.constData(), packet.size(), &header, &payload, &payloadSize)) {
            QVERIFY(payload >= packet.constData());
            QVERIFY(payloadSize >= 0);
            QVERIFY(payload + payloadSize <= packet.constData() + packet.size());
        }
    }
}

void AudioStreamCodecTest::framingRoundTrips()
{
    const QByteArray first("first packet");
    const QByteArray second("second");

    QByteArray stream(64, char(0));
    qsizetype written = Rtp::frame(first.constData(), first.size(), stream.data(), stream.size());
    QCOMPARE(written, Rtp::frameHeaderSize + first.size());
    written += Rtp::frame(second.constData(), second.size(), stream.data() + written, stream.size() - written);

    const char *packet = nullptr;
    qsizetype packetSize = 0;
    QCOMPARE(Rtp::deframe(stream.constData(), 1, &packet, &packetSize), qsizetype(0));
    QCOMPARE(Rtp::deframe(stream.constData(), Rtp::frameHeaderSize + first.size() - 1, &packet, &packetSize), qsizetype(0));

    qsizetype consumed = Rtp::deframe(stream.constData(), written, &packet, &packetSize);
    QCOMPARE(QByteArray(packet, packetSize), first);
    consumed += Rtp::deframe(stream.constData() + consumed, written - consumed, &packet, &packetSize);
    QCOMPARE(QByteArray(packet, packetSize), second);
    QCOMPARE(consumed, written);

    QCOMPARE(Rtp::frame(first.constData(), first.size(), stream.data(), 2), qsizetype(0));
}

void AudioStreamCodecTest::roundTripSurvivesLossReorderAndDuplication()
{
    OpusCodec encoder;
    OpusCodec decoder;
    const OpusCodec::Parameters parameters = OpusCodec::parametersFor(QStringLiteral("low"), rate, channels, 160000);
    QVERIFY(encoder.startEncoder(parameters));
    QVERIFY(decoder.startDecoder(parameters));

    const int frameSize = encoder.frameSize();
    QCOMPARE(frameSize, 480);

    const QList<float> signal = makeSignal(packetCount * frameSize);

    QList<QByteArray> onWire;
    for (int index = 0; index < packetCount; ++index) {
        unsigned char opus[4000];
        const int bytes = encoder.encode(signal.constData() + qsizetype(index) * frameSize * channels, opus, sizeof(opus));
        QVERIFY(bytes > 0);

        Rtp::Header header;
        header.ssrc = testSsrc;
        header.sequence = quint16(index);
        header.timestamp = quint32(index * frameSize);
        header.payloadType = opusPayloadType;
        header.marker = index == 0;

        char packet[4096];
        const qsizetype size = Rtp::pack(header, reinterpret_cast<const char *>(opus), bytes, packet, sizeof(packet));
        QCOMPARE(size, Rtp::headerSize + bytes);
        onWire.append(QByteArray(packet, size));
    }

    // 5% loss, reordering by up to 3 places, and the occasional duplicate
    std::mt19937 random(20260831);
    std::uniform_real_distribution<double> chance(0.0, 1.0);
    QList<QByteArray> arrived;
    QList<QByteArray> inFlight;
    QList<bool> displaced;
    int lost = 0;
    int duplicated = 0;

    for (const QByteArray &packet : std::as_const(onWire)) {
        if (chance(random) < 0.05) {
            ++lost;
            continue;
        }
        inFlight.append(packet);
        displaced.append(false);

        if (inFlight.size() > 1 && chance(random) < 0.15) {
            const qsizetype back = qMin<qsizetype>(inFlight.size() - 1, 1 + qsizetype(chance(random) * 3));
            const qsizetype target = inFlight.size() - 1 - back;
            // Each packet is displaced at most once, or swaps compound into an arbitrary reorder
            if (!displaced[target]) {
                inFlight.swapItemsAt(inFlight.size() - 1, target);
                displaced[target] = true;
                displaced[inFlight.size() - 1] = true;
            }
        }
        if (chance(random) < 0.02) {
            inFlight.append(packet);
            displaced.append(true);
            ++duplicated;
        }
        while (inFlight.size() > 4) {
            arrived.append(inFlight.takeFirst());
            displaced.removeFirst();
        }
    }
    arrived += inFlight;
    QVERIFY(lost > 0);
    QVERIFY(duplicated > 0);

    // Not the Phase 4 jitter buffer: just enough ordering to prove the framing survives a real path
    std::map<quint16, QByteArray> pending;
    QList<float> output;
    output.reserve(qsizetype(packetCount) * frameSize * channels);
    int expected = 0;
    int decoded = 0;
    int concealed = 0;
    int dropped = 0;

    const auto take = [&](const QByteArray *payload) {
        QList<float> pcm(qsizetype(frameSize) * channels);
        const int frames = payload ? decoder.decode(reinterpret_cast<const unsigned char *>(payload->constData()), int(payload->size()), pcm.data(), frameSize)
                                   : decoder.decode(nullptr, 0, pcm.data(), frameSize);
        QCOMPARE(frames, frameSize);
        output += pcm;
        payload ? ++decoded : ++concealed;
        ++expected;
    };

    const auto advance = [&](qsizetype window) {
        while (!pending.empty() && (int(pending.begin()->first) == expected || qsizetype(pending.size()) > window)) {
            if (int(pending.begin()->first) == expected) {
                const QByteArray payload = pending.begin()->second;
                pending.erase(pending.begin());
                take(&payload);
            } else {
                take(nullptr);
            }
        }
    };

    for (const QByteArray &packet : std::as_const(arrived)) {
        Rtp::Header header;
        const char *payload = nullptr;
        qsizetype payloadSize = 0;
        QVERIFY(Rtp::unpack(packet.constData(), packet.size(), &header, &payload, &payloadSize));
        QCOMPARE(header.ssrc, testSsrc);
        QCOMPARE(header.payloadType, opusPayloadType);
        QCOMPARE(header.timestamp, quint32(header.sequence * frameSize));

        if (int(header.sequence) < expected || pending.count(header.sequence)) {
            ++dropped;
            continue;
        }
        pending[header.sequence] = QByteArray(payload, payloadSize);
        advance(4);
    }
    advance(0);
    while (expected < packetCount) {
        take(nullptr);
    }

    // Exact accounting: every frame the encoder produced comes out once, concealed or decoded
    QCOMPARE(decoded + concealed, packetCount);
    QCOMPARE(concealed, lost);
    QCOMPARE(dropped, duplicated);
    QCOMPARE(output.size(), qsizetype(packetCount) * frameSize * channels);

    const qsizetype offset = bestOffset(signal, output);
    const double snr = medianSegmentalSnr(signal, output, offset, 960);
    qDebug() << "median segmental SNR" << snr << "dB at offset" << offset / channels << "frames, lost" << lost << "duplicated" << duplicated;
    QVERIFY2(snr > 25.0, qPrintable(QStringLiteral("median segmental SNR %1 dB").arg(snr)));
}

QTEST_GUILESS_MAIN(AudioStreamCodecTest);

#include "audiostreamcodectest.moc"
