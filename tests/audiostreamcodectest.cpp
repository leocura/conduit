/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include <QTest>

#include <cmath>
#include <map>
#include <random>

#include "bitratecontroller.h"
#include "driftcompensator.h"
#include "jitterbuffer.h"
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
    void jitterBufferReordersAndDropsWhatItCannotUse();
    void jitterBufferOffersTheNextPacketForFec();
    void jitterBufferGrowsFastAndShrinksSlowly();
    void jitterBufferRetargetsWithoutOutgrowingItsSlots();
    void bitrateBacksOffOnLossAndRecoversSlowly();
    void bitrateStaysInsideTheNegotiatedRange();
    void driftCompensatorIsTransparentWhileTheClocksAgree();
    void driftCompensatorSlewsAndShortensTheOutput();
    void driftCompensatorConvergesOnAMismatchedClock();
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

namespace
{
constexpr int frameMs = 10;
constexpr int framesPerPacket = rate * frameMs / 1000;

bool put(JitterBuffer &buffer, int index, qint64 arrivalMs)
{
    const unsigned char payload[4] = {'p', 'k', 't', static_cast<unsigned char>(index & 0xff)};
    return buffer.insert(quint16(index), quint32(index * framesPerPacket), payload, int(sizeof(payload)), arrivalMs);
}

/// The index put() encoded, or -1 for a gap and -2 for nothing due yet.
int take(JitterBuffer &buffer, int *fecIndex = nullptr)
{
    const unsigned char *payload = nullptr;
    const unsigned char *fec = nullptr;
    int size = 0;
    int fecSize = 0;

    const JitterBuffer::Next next = buffer.pop(&payload, &size, &fec, &fecSize);
    if (fecIndex) {
        *fecIndex = (fec && fecSize == 4) ? int(fec[3]) : -1;
    }
    switch (next) {
    case JitterBuffer::Next::Packet:
        return size == 4 ? int(payload[3]) : -3;
    case JitterBuffer::Next::Gap:
        return -1;
    case JitterBuffer::Next::Nothing:
        return -2;
    }
    return -3;
}
}

void AudioStreamCodecTest::jitterBufferReordersAndDropsWhatItCannotUse()
{
    JitterBuffer buffer;
    buffer.start(rate, frameMs, 20);

    // Nothing is due while the buffer is still filling to its 20 ms target
    QCOMPARE(take(buffer), -2);
    QVERIFY(put(buffer, 0, 0));
    QVERIFY(put(buffer, 1, 10));
    QCOMPARE(take(buffer), -2);

    // Arriving behind its neighbour is the ordinary case a jitter buffer exists for
    QVERIFY(put(buffer, 3, 30));
    QVERIFY(put(buffer, 2, 32));
    QVERIFY(put(buffer, 4, 40));
    QCOMPARE(take(buffer), 0);
    QCOMPARE(take(buffer), 1);
    QCOMPARE(take(buffer), 2);
    QCOMPARE(take(buffer), -2);

    // Behind the play head there is nowhere left to put it
    QVERIFY(!put(buffer, 1, 50));
    QCOMPARE(buffer.late(), quint64(1));

    QVERIFY(put(buffer, 5, 50));
    QVERIFY(!put(buffer, 5, 51));
    QCOMPARE(buffer.duplicated(), quint64(1));

    QCOMPARE(buffer.received(), quint64(6));
    QCOMPARE(buffer.lost(), quint64(0));
}

void AudioStreamCodecTest::jitterBufferOffersTheNextPacketForFec()
{
    JitterBuffer buffer;
    buffer.start(rate, frameMs, 20);

    for (const int index : {0, 1, 3, 4, 5}) {
        QVERIFY(put(buffer, index, index * 10));
    }

    int fec = 0;
    QCOMPARE(take(buffer, &fec), 0);
    QCOMPARE(take(buffer, &fec), 1);

    // Packet 2 never arrived; Opus recovers it from the inband FEC carried in packet 3
    QCOMPARE(take(buffer, &fec), -1);
    QCOMPARE(fec, 3);
    QCOMPARE(buffer.lost(), quint64(1));

    QCOMPARE(take(buffer, &fec), 3);
}

void AudioStreamCodecTest::jitterBufferGrowsFastAndShrinksSlowly()
{
    JitterBuffer buffer;
    buffer.start(rate, frameMs, 20);
    QCOMPARE(buffer.targetMs(), 20);

    // Draining as we go, or the play head never moves and every insert looks like a restarted stream
    const auto feed = [&buffer](int from, int count, bool bursty) {
        for (int index = from; index < from + count; ++index) {
            QVERIFY(put(buffer, index, index * frameMs + (bursty && index % 2 ? 25 : 0)));
            while (take(buffer) != -2) { }
        }
    };

    // A link that delivers in bursts: every other packet is 25 ms late
    feed(0, 200, true);
    const int grown = buffer.targetMs();
    QVERIFY2(grown > 20, qPrintable(QStringLiteral("target stayed at %1 ms").arg(grown)));

    // A calm link gets the headroom back, but one frame at a time and never faster
    feed(200, 100, false);
    QCOMPARE(buffer.targetMs(), grown);

    feed(300, 500, false);
    QCOMPARE(buffer.targetMs(), grown - frameMs);

    feed(800, 6000, false);
    QCOMPARE(buffer.targetMs(), 20);
}

void AudioStreamCodecTest::jitterBufferRetargetsWithoutOutgrowingItsSlots()
{
    JitterBuffer buffer;
    buffer.start(rate, frameMs, 20);

    // `update` moving the profile up: the target follows at once, because the extra delay is the
    // whole point of asking for it
    buffer.setFloorMs(200);
    QCOMPARE(buffer.targetMs(), 200);

    // And back down: the floor moves, but the target still gives its headroom back one frame at a
    // time rather than dropping 180 ms of buffered audio on the floor
    buffer.setFloorMs(20);
    QCOMPARE(buffer.targetMs(), 200);

    // The slots were sized once, at start(). No profile can ask for more of them than exist.
    buffer.setFloorMs(100000);
    QVERIFY2(buffer.targetMs() <= 400, qPrintable(QStringLiteral("target reached %1 ms").arg(buffer.targetMs())));

    for (int index = 0; index < 4000; ++index) {
        QVERIFY(put(buffer, index, index * frameMs));
        while (take(buffer) != -2) { }
    }
    QCOMPARE(buffer.lost(), quint64(0));
}

void AudioStreamCodecTest::bitrateBacksOffOnLossAndRecoversSlowly()
{
    BitrateController rate;
    rate.start(96000, 160000, 160000);

    // Clean reports do not move it immediately: recovery is deliberately slower than back-off
    QCOMPARE(rate.report(0), 160000);
    QCOMPARE(rate.report(0), 160000);

    QCOMPARE(rate.report(8), 120000);
    QCOMPARE(rate.report(20), 96000);
    // Already at the floor, and there is nowhere further down to go
    QCOMPARE(rate.report(50), 96000);

    // Loss too shallow to be congestion still holds the rate where it is
    for (int report = 0; report < 20; ++report) {
        QCOMPARE(rate.report(2), 96000);
    }

    // Five calm reports, about ten seconds, buy one step of eight
    for (int report = 0; report < 4; ++report) {
        QCOMPARE(rate.report(0), 96000);
    }
    QCOMPARE(rate.report(0), 104000);

    // A single lossy report in the middle of a climb resets the count, so the next step is not
    // one clean report away
    QCOMPARE(rate.report(0), 104000);
    QCOMPARE(rate.report(3), 104000);
    for (int report = 0; report < 4; ++report) {
        QCOMPARE(rate.report(0), 104000);
    }
    QCOMPARE(rate.report(0), 112000);

    // It gets all the way back, and stops at the ceiling
    for (int report = 0; report < 200; ++report) {
        rate.report(0);
    }
    QCOMPARE(rate.bitrate(), 160000);
}

void AudioStreamCodecTest::bitrateStaysInsideTheNegotiatedRange()
{
    BitrateController rate;
    // A peer whose `maxBitrate` is below the profile's floor gets the ceiling it asked for, not an
    // inverted range
    rate.start(96000, 64000, 64000);
    QCOMPARE(rate.report(30), 64000);
    for (int report = 0; report < 100; ++report) {
        rate.report(0);
    }
    QCOMPARE(rate.bitrate(), 64000);

    // An `update` lowering the ceiling mid-session pulls the current rate down with it
    BitrateController lowered;
    lowered.start(96000, 160000, 160000);
    lowered.setCeiling(120000);
    QCOMPARE(lowered.bitrate(), 120000);
    lowered.setCeiling(160000);
    QCOMPARE(lowered.bitrate(), 120000);
}

void AudioStreamCodecTest::driftCompensatorIsTransparentWhileTheClocksAgree()
{
    DriftCompensator drift;
    QVERIFY2(drift.start(rate, channels, frameMs, framesPerPacket), "soxr rejected a variable-rate resampler");
    QCOMPARE(drift.driftPpm(), 0.0);

    const int packets = 200;
    const QList<float> signal = makeSignal(packets * framesPerPacket);

    QList<float> output;
    QList<float> scratch(qsizetype(framesPerPacket + 64) * channels);
    for (int index = 0; index < packets; ++index) {
        drift.observe(framesPerPacket);
        const int produced =
            drift.process(signal.constData() + qsizetype(index) * framesPerPacket * channels, framesPerPacket, scratch.data(), framesPerPacket + 64);
        output += scratch.mid(0, qsizetype(produced) * channels);
    }

    // At the target fill the ratio never leaves 1, so no sample is invented or thrown away
    QCOMPARE(drift.driftPpm(), 0.0);
    QVERIFY2(qAbs(output.size() - signal.size()) < qsizetype(framesPerPacket) * channels,
             qPrintable(QStringLiteral("%1 samples out for %2 in").arg(output.size()).arg(signal.size())));

    const qsizetype offset = bestOffset(signal, output);
    const double snr = medianSegmentalSnr(signal, output, offset, 960);
    qDebug() << "drift compensator median segmental SNR" << snr << "dB at offset" << offset / channels << "frames";
    QVERIFY2(snr > 60.0, qPrintable(QStringLiteral("median segmental SNR %1 dB").arg(snr)));
}

void AudioStreamCodecTest::driftCompensatorSlewsAndShortensTheOutput()
{
    DriftCompensator drift;
    QVERIFY(drift.start(rate, channels, frameMs, framesPerPacket));

    // 100 ms too full: the sender's clock is fast and the buffer has been growing
    const std::uint32_t tooFull = std::uint32_t(framesPerPacket) + std::uint32_t(rate / 10);

    // An error this large asks for thousands of ppm. One second of it may move the ratio by the
    // one second of slew it is allowed and not a part per million more.
    for (int index = 0; index < 100; ++index) {
        drift.observe(tooFull);
    }
    QVERIFY2(drift.driftPpm() > 0.0 && drift.driftPpm() <= 20.0, qPrintable(QStringLiteral("stepped to %1 ppm in one second").arg(drift.driftPpm())));

    for (int index = 0; index < 5000; ++index) {
        drift.observe(tooFull);
    }
    const double correcting = drift.driftPpm();
    QVERIFY2(correcting > 150.0 && correcting <= 200.0, qPrintable(QStringLiteral("correction reached %1 ppm").arg(correcting)));

    // Fewer frames come out than went in, which is how the buffer gives the 100 ms back
    QList<float> in(qsizetype(framesPerPacket) * channels, 0.0f);
    QList<float> out(qsizetype(framesPerPacket + 64) * channels);
    qsizetype produced = 0;
    for (int index = 0; index < 500; ++index) {
        produced += drift.process(in.constData(), framesPerPacket, out.data(), framesPerPacket + 64);
    }
    QVERIFY2(produced < qsizetype(framesPerPacket) * 500, qPrintable(QStringLiteral("%1 frames out for %2 in").arg(produced).arg(framesPerPacket * 500)));

    // What it settles on is deliberately not asserted here: a fill held constant by force is not
    // something the real loop can produce, and the trend that implies is an artefact of the
    // harness. driftCompensatorConvergesOnAMismatchedClock closes the loop and asserts the
    // resting point.
}

void AudioStreamCodecTest::driftCompensatorConvergesOnAMismatchedClock()
{
    // Closed loop, without soxr in it: the buffer is fed at the sender's rate and drained at ours,
    // and the ratio the compensator asks for decides how much of that feed survives. Equilibrium is
    // only reached when the ratio equals the clock mismatch, so this is the whole job in one test.
    for (const double mismatchPpm : {60.0, -45.0}) {
        DriftCompensator drift;
        QVERIFY(drift.start(rate, channels, frameMs, framesPerPacket));

        const double sender = 1.0 + mismatchPpm * 1e-6;
        double fill = framesPerPacket;
        double worstFill = fill;

        // Two hours of ten millisecond frames
        for (int index = 0; index < 720000; ++index) {
            drift.observe(std::uint32_t(std::max(0.0, fill)));
            const double ratio = 1.0 + drift.driftPpm() * 1e-6;
            fill += double(framesPerPacket) / ratio - double(framesPerPacket) / sender;
            if (index > 60000) {
                worstFill = std::max(worstFill, std::abs(fill - framesPerPacket));
            }
        }

        QVERIFY2(qAbs(drift.driftPpm() - mismatchPpm) < 5.0,
                 qPrintable(QStringLiteral("settled at %1 ppm for a %2 ppm mismatch").arg(drift.driftPpm()).arg(mismatchPpm)));
        // The whole point: no underrun, so the level must never wander far from where it was primed
        QVERIFY2(worstFill < rate * 0.03, qPrintable(QStringLiteral("the buffer wandered %1 ms from target").arg(worstFill * 1000.0 / rate)));
        qDebug() << "mismatch" << mismatchPpm << "ppm: settled at" << drift.driftPpm() << "ppm, worst excursion" << worstFill * 1000.0 / rate << "ms";
    }
}

QTEST_GUILESS_MAIN(AudioStreamCodecTest);

#include "audiostreamcodectest.moc"
