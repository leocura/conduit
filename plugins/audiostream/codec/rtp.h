/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#pragma once

#include <QtGlobal>

/**
 * RFC 3550 packing, and the RFC 4571 length framing the TCP fallback needs.
 *
 * Everything works on caller-owned buffers: nothing here allocates, and nothing here trusts the
 * bytes it is given. A packet that is malformed in any way is dropped, never repaired.
 */
namespace Rtp
{
constexpr qsizetype headerSize = 12;
constexpr qsizetype frameHeaderSize = 2;
/// Dynamic, per RFC 7587. The static types 10 and 11 belong to the L16 fallback.
constexpr quint8 opusPayloadType = 96;

struct Header {
    quint32 ssrc = 0;
    quint32 timestamp = 0;
    quint16 sequence = 0;
    quint8 payloadType = 0;
    bool marker = false;
};

/// Bytes written to @p out, or 0 when it does not fit.
qsizetype pack(const Header &header, const char *payload, qsizetype payloadSize, char *out, qsizetype capacity);

/// False for anything malformed. On success @p payload points into @p packet.
bool unpack(const char *packet, qsizetype size, Header *header, const char **payload, qsizetype *payloadSize);

/// Bytes written to @p out, or 0 when it does not fit or @p size does not fit a 16 bit length.
qsizetype frame(const char *packet, qsizetype size, char *out, qsizetype capacity);

/// Bytes consumed from @p buffer, or 0 while it does not yet hold a whole packet.
qsizetype deframe(const char *buffer, qsizetype size, const char **packet, qsizetype *packetSize);
}
