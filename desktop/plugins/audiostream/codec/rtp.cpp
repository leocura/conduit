/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "rtp.h"

#include <cstring>

namespace
{
constexpr quint8 version = 2;

quint16 readBe16(const quint8 *bytes)
{
    return quint16(bytes[0]) << 8 | quint16(bytes[1]);
}

quint32 readBe32(const quint8 *bytes)
{
    return quint32(bytes[0]) << 24 | quint32(bytes[1]) << 16 | quint32(bytes[2]) << 8 | quint32(bytes[3]);
}

void writeBe16(quint8 *bytes, quint16 value)
{
    bytes[0] = quint8(value >> 8);
    bytes[1] = quint8(value);
}

void writeBe32(quint8 *bytes, quint32 value)
{
    bytes[0] = quint8(value >> 24);
    bytes[1] = quint8(value >> 16);
    bytes[2] = quint8(value >> 8);
    bytes[3] = quint8(value);
}
}

qsizetype Rtp::pack(const Header &header, const char *payload, qsizetype payloadSize, char *out, qsizetype capacity)
{
    if (payloadSize < 0 || capacity < headerSize + payloadSize) {
        return 0;
    }

    quint8 *bytes = reinterpret_cast<quint8 *>(out);
    bytes[0] = version << 6;
    bytes[1] = quint8(header.payloadType & 0x7f) | (header.marker ? 0x80 : 0x00);
    writeBe16(bytes + 2, header.sequence);
    writeBe32(bytes + 4, header.timestamp);
    writeBe32(bytes + 8, header.ssrc);

    if (payloadSize > 0) {
        std::memcpy(out + headerSize, payload, size_t(payloadSize));
    }
    return headerSize + payloadSize;
}

bool Rtp::unpack(const char *packet, qsizetype size, Header *header, const char **payload, qsizetype *payloadSize)
{
    if (size < headerSize) {
        return false;
    }

    const quint8 *bytes = reinterpret_cast<const quint8 *>(packet);
    if ((bytes[0] >> 6) != version) {
        return false;
    }

    const bool padded = bytes[0] & 0x20;
    const bool extended = bytes[0] & 0x10;
    const qsizetype contributors = bytes[0] & 0x0f;

    header->marker = bytes[1] & 0x80;
    header->payloadType = bytes[1] & 0x7f;
    header->sequence = readBe16(bytes + 2);
    header->timestamp = readBe32(bytes + 4);
    header->ssrc = readBe32(bytes + 8);

    qsizetype start = headerSize + contributors * 4;
    if (start > size) {
        return false;
    }

    // We never send extensions, but a sender that does is still a valid sender
    if (extended) {
        if (start + 4 > size) {
            return false;
        }
        const qsizetype words = readBe16(bytes + start + 2);
        start += 4 + words * 4;
        if (start > size) {
            return false;
        }
    }

    qsizetype end = size;
    if (padded) {
        const qsizetype padding = bytes[size - 1];
        if (padding == 0 || padding > end - start) {
            return false;
        }
        end -= padding;
    }

    *payload = packet + start;
    *payloadSize = end - start;
    return true;
}

qsizetype Rtp::frame(const char *packet, qsizetype size, char *out, qsizetype capacity)
{
    if (size < 0 || size > 0xffff || capacity < frameHeaderSize + size) {
        return 0;
    }

    writeBe16(reinterpret_cast<quint8 *>(out), quint16(size));
    std::memcpy(out + frameHeaderSize, packet, size_t(size));
    return frameHeaderSize + size;
}

qsizetype Rtp::deframe(const char *buffer, qsizetype size, const char **packet, qsizetype *packetSize)
{
    if (size < frameHeaderSize) {
        return 0;
    }

    const qsizetype length = readBe16(reinterpret_cast<const quint8 *>(buffer));
    if (size < frameHeaderSize + length) {
        return 0;
    }

    *packet = buffer + frameHeaderSize;
    *packetSize = length;
    return frameHeaderSize + length;
}
