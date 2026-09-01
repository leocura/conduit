/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

/**
 * Exercises the audio engine against a real PipeWire graph, with pw-play and pw-record as the
 * other end. Not a ctest: it needs a running sound server and takes minutes.
 *
 *   audiostream-selftest sink     applications play into our virtual sink, we must get the samples
 *   audiostream-selftest source   we feed our virtual source, applications must record the samples
 *   audiostream-selftest hold     just create both nodes and wait, for looking at them by hand
 */

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTextStream>
#include <QThread>

#include <cmath>

#include "audioengine.h"

namespace
{
constexpr int rate = 48000;
constexpr int channels = 2;
constexpr int frameMs = 10;

QTextStream out(stdout);

QList<float> makeSignal(int seconds)
{
    QList<float> signal;
    signal.resize(qsizetype(seconds) * rate * channels);

    // Two tones that never repeat within the run, so that a shifted comparison cannot pass
    for (int frame = 0; frame < seconds * rate; ++frame) {
        const double t = double(frame) / rate;
        const float left = float(0.4 * std::sin(2.0 * M_PI * 440.0 * t + 0.25 * M_PI) * (0.6 + 0.4 * std::sin(2.0 * M_PI * 0.37 * t)));
        const float right = float(0.4 * std::sin(2.0 * M_PI * 587.33 * t) * (0.6 + 0.4 * std::sin(2.0 * M_PI * 0.11 * t)));
        signal[frame * channels] = left;
        signal[frame * channels + 1] = right;
    }
    return signal;
}

void writeChunk(QDataStream &stream, const char *id, quint32 size)
{
    stream.writeRawData(id, 4);
    stream << size;
}

bool writeWav(const QString &path, const QList<float> &samples)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }

    const quint32 dataSize = quint32(samples.size() * sizeof(float));
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);

    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + dataSize);
    stream.writeRawData("WAVE", 4);
    writeChunk(stream, "fmt ", 16);
    stream << quint16(3) << quint16(channels) << quint32(rate);
    stream << quint32(rate * channels * sizeof(float)) << quint16(channels * sizeof(float)) << quint16(32);
    writeChunk(stream, "data", dataSize);
    stream.writeRawData(reinterpret_cast<const char *>(samples.constData()), int(dataSize));

    return true;
}

bool readWav(const QString &path, QList<float> &samples)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray content = file.readAll();
    if (content.size() < 44 || content.left(4) != "RIFF" || content.mid(8, 4) != "WAVE") {
        return false;
    }

    int position = 12;
    while (position + 8 <= content.size()) {
        const QByteArray id = content.mid(position, 4);
        quint32 size = 0;
        memcpy(&size, content.constData() + position + 4, 4);
        const int body = position + 8;

        if (id == "fmt ") {
            quint16 format = 0;
            quint16 wavChannels = 0;
            quint32 wavRate = 0;
            quint16 bits = 0;
            memcpy(&format, content.constData() + body, 2);
            memcpy(&wavChannels, content.constData() + body + 2, 2);
            memcpy(&wavRate, content.constData() + body + 4, 4);
            memcpy(&bits, content.constData() + body + 14, 2);
            if (format != 3 || wavChannels != channels || wavRate != rate || bits != 32) {
                out << "unexpected wav format: tag " << format << " channels " << wavChannels << " rate " << wavRate << " bits " << bits << Qt::endl;
                return false;
            }
        } else if (id == "data") {
            const int count = int(qMin<quint64>(size, quint64(content.size() - body))) / int(sizeof(float));
            samples.resize(count);
            memcpy(samples.data(), content.constData() + body, size_t(count) * sizeof(float));
            return true;
        }

        position = body + int(size) + (size & 1);
    }
    return false;
}

/// Where in @p haystack the recording of @p needle starts, in samples, or -1.
qsizetype findOffset(const QList<float> &haystack, const QList<float> &needle)
{
    const qsizetype probe = qsizetype(rate) * channels / 100; // 10 ms
    for (qsizetype i = 0; i + probe <= haystack.size(); i += channels) {
        if (memcmp(haystack.constData() + i, needle.constData(), size_t(probe) * sizeof(float)) == 0) {
            return i;
        }
    }
    return -1;
}

bool compare(const QList<float> &recorded, const QList<float> &signal)
{
    const qsizetype offset = findOffset(recorded, signal);
    if (offset < 0) {
        out << "FAIL: the signal does not appear in the " << recorded.size() / channels << " frames that came back" << Qt::endl;
        return false;
    }

    const qsizetype length = qMin(signal.size(), recorded.size() - offset);
    if (length < signal.size()) {
        out << "FAIL: only " << length / channels << " of " << signal.size() / channels << " frames came back" << Qt::endl;
        return false;
    }

    for (qsizetype i = 0; i < length; ++i) {
        if (recorded[offset + i] != signal[i]) {
            out << "FAIL: sample " << i << " differs: got " << recorded[offset + i] << " want " << signal[i] << Qt::endl;
            return false;
        }
    }

    out << "bit-identical over " << length / channels << " frames, starting at frame " << offset / channels << Qt::endl;
    return true;
}

void drain(RingBuffer *buffer, QList<float> &into)
{
    float scratch[4096 * channels];
    while (const std::uint32_t got = buffer->read(scratch, 4096)) {
        const qsizetype end = into.size();
        into.resize(end + qsizetype(got) * channels);
        memcpy(into.data() + end, scratch, size_t(got) * channels * sizeof(float));
    }
}

int testSink(int seconds)
{
    auto engine = AudioEngine::create();
    if (!engine
        || !engine->start(AudioEngine::Role::Capture,
                          {rate, channels, frameMs},
                          QStringLiteral("kdeconnect_selftest_sink"),
                          QStringLiteral("KDE Connect: selftest"))) {
        out << "FAIL: could not create the virtual sink" << Qt::endl;
        return 1;
    }
    QThread::msleep(1000);
    engine->resetStats();

    const QList<float> signal = makeSignal(seconds);
    const QString source = QDir::tempPath() + QStringLiteral("/audiostream-selftest-in.wav");
    if (!writeWav(source, signal)) {
        out << "FAIL: could not write " << source << Qt::endl;
        return 1;
    }

    out << "playing " << seconds << "s into the virtual sink" << Qt::endl;
    QProcess player;
    player.start(QStringLiteral("pw-play"), {QStringLiteral("--target"), QStringLiteral("kdeconnect_selftest_sink"), source});

    QList<float> captured;
    captured.reserve(qsizetype(seconds + 2) * rate * channels);
    QElapsedTimer elapsed;
    elapsed.start();
    qint64 reported = 0;
    while (!player.waitForFinished(5)) {
        drain(engine->buffer(), captured);
        if (elapsed.elapsed() / 1000 > reported) {
            reported = elapsed.elapsed() / 1000;
            out << "  " << reported << "s: engine frames " << engine->frames() << " xruns " << engine->xruns() << " captured " << captured.size() / channels
                << Qt::endl;
        }
    }
    // Keep draining while the graph winds down, or the ring overflows and reports xruns we caused
    QElapsedTimer tail;
    tail.start();
    while (tail.elapsed() < 200) {
        drain(engine->buffer(), captured);
        QThread::msleep(2);
    }

    const quint64 xruns = engine->xruns();
    engine->stop();

    if (player.exitCode() != 0) {
        out << "FAIL: pw-play exited " << player.exitCode() << ": " << QString::fromUtf8(player.readAllStandardError()) << Qt::endl;
        return 1;
    }

    out << "captured " << captured.size() / channels << " frames, xruns " << xruns << Qt::endl;
    return (compare(captured, signal) && xruns == 0) ? 0 : 1;
}

int testSource(int seconds)
{
    auto engine = AudioEngine::create();
    if (!engine
        || !engine->start(AudioEngine::Role::Playback,
                          {rate, channels, frameMs},
                          QStringLiteral("kdeconnect_selftest_source"),
                          QStringLiteral("KDE Connect: selftest (mic)"))) {
        out << "FAIL: could not create the virtual source" << Qt::endl;
        return 1;
    }
    QThread::msleep(1000);

    const QList<float> signal = makeSignal(seconds);
    RingBuffer *buffer = engine->buffer();
    qsizetype written = qsizetype(buffer->write(signal.constData(), std::uint32_t(buffer->capacity()))) * channels;
    engine->resetStats();

    const QString recording = QDir::tempPath() + QStringLiteral("/audiostream-selftest-out.wav");
    out << "recording " << seconds << "s from the virtual source" << Qt::endl;
    QProcess recorder;
    recorder.start(QStringLiteral("pw-record"),
                   {QStringLiteral("--target"),
                    QStringLiteral("kdeconnect_selftest_source"),
                    QStringLiteral("--rate"),
                    QStringLiteral("48000"),
                    QStringLiteral("--channels"),
                    QStringLiteral("2"),
                    QStringLiteral("--format"),
                    QStringLiteral("f32"),
                    recording});

    while (written < signal.size()) {
        const std::uint32_t room = buffer->writable();
        if (room) {
            const qsizetype frames = qMin(qsizetype(room), (signal.size() - written) / channels);
            written += qsizetype(buffer->write(signal.constData() + written, std::uint32_t(frames))) * channels;
        }
        QThread::msleep(2);
    }
    // Taken before the ring runs dry: the underrun that follows the last frame is us stopping,
    // not the engine failing to keep up
    const quint64 xruns = engine->xruns();

    while (buffer->readable()) {
        QThread::msleep(2);
    }
    QThread::msleep(200);
    recorder.terminate();
    recorder.waitForFinished(5000);
    engine->stop();

    QList<float> recorded;
    if (!readWav(recording, recorded)) {
        out << "FAIL: could not read back " << recording << Qt::endl;
        return 1;
    }

    out << "recorded " << recorded.size() / channels << " frames, xruns " << xruns << Qt::endl;
    return (compare(recorded, signal) && xruns == 0) ? 0 : 1;
}

int hold(int seconds)
{
    auto sink = AudioEngine::create();
    auto source = AudioEngine::create();
    if (!sink->start(AudioEngine::Role::Capture, {rate, channels, frameMs}, QStringLiteral("kdeconnect_selftest_sink"), QStringLiteral("KDE Connect: selftest"))
        || !source->start(AudioEngine::Role::Playback,
                          {rate, channels, frameMs},
                          QStringLiteral("kdeconnect_selftest_source"),
                          QStringLiteral("KDE Connect: selftest (mic)"))) {
        out << "FAIL: could not create the nodes" << Qt::endl;
        return 1;
    }

    out << "nodes up for " << seconds << "s" << Qt::endl;
    for (int i = 0; i < seconds; ++i) {
        QThread::sleep(1);
        QList<float> discarded;
        drain(sink->buffer(), discarded);
        out << "sink frames " << sink->frames() << " xruns " << sink->xruns() << ", source frames " << source->frames() << " xruns " << source->xruns()
            << Qt::endl;
    }
    return 0;
}
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addPositionalArgument(QStringLiteral("mode"), QStringLiteral("sink, source or hold"));
    QCommandLineOption secondsOption(QStringLiteral("seconds"), QStringLiteral("How long to run"), QStringLiteral("n"), QStringLiteral("60"));
    parser.addOption(secondsOption);
    parser.addHelpOption();
    parser.process(app);

    const QStringList arguments = parser.positionalArguments();
    const QString mode = arguments.isEmpty() ? QStringLiteral("sink") : arguments.first();
    const int seconds = parser.value(secondsOption).toInt();

    if (mode == QLatin1String("sink")) {
        return testSink(seconds);
    }
    if (mode == QLatin1String("source")) {
        return testSource(seconds);
    }
    if (mode == QLatin1String("hold")) {
        return hold(seconds);
    }

    out << "unknown mode " << mode << Qt::endl;
    return 2;
}
