#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
#
# SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""A second implementation of the repository root's docs/PROTOCOL.md, written from the document.

It exists to find out what the spec forgot to say. It shares no code with the plugin and does not
decode a single Opus frame itself: the media it receives goes to ffmpeg as plain RTP, and the media
it sends comes from ffmpeg the same way. If ffmpeg cannot play what the desktop sends, or the
desktop cannot play what ffmpeg produces, the wire format is wrong and the Kotlin client would have
found it the expensive way.

It answers offers and never makes them, which is all the coverage that is needed: which end sends
audio is the offerer's `direction`, so driving the desktop's `start("to-peer")` or
`start("from-peer")` exercises both media directions through one code path here.

Transport is `tls-tcp`. `dtls-udp` is not implemented - Python has no DTLS - and this peer does not
advertise it, so the desktop picks TCP with no re-offer. See interop/README for what covers DTLS.

Run `--help` for the flags. The peer has to be paired once, which needs someone to accept on the
desktop side; after that its certificate is pinned and the state directory can be reused.
"""

import argparse
import datetime
import json
import os
import secrets
import select
import socket
import ssl
import struct
import subprocess
import sys
import time

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

CONDUIT_PORT = 8805
PROTOCOL_VERSION = 8
AUDIOSTREAM_PROTOCOL = 1
PACKET_AUDIOSTREAM = "kdeconnect.audiostream"
PACKET_AUDIOSTREAM_REQUEST = "kdeconnect.audiostream.request"
CAPABILITIES = [PACKET_AUDIOSTREAM, PACKET_AUDIOSTREAM_REQUEST]
RTP_HEADER_SIZE = 12
OPUS_PAYLOAD_TYPE = 96
STATS_INTERVAL = 2.0


def log(*parts):
    print("[peer]", *parts, file=sys.stderr, flush=True)


# --------------------------------------------------------------------------------------------
# Identity: a KDE Connect device is a 32-character id and a self-signed certificate whose common
# name is that id. The desktop pins the certificate at pairing and checks the name against the id,
# so the two cannot be chosen independently.
# --------------------------------------------------------------------------------------------


def load_identity(state_dir):
    os.makedirs(state_dir, exist_ok=True)
    id_path = os.path.join(state_dir, "deviceid")
    cert_path = os.path.join(state_dir, "certificate.pem")
    key_path = os.path.join(state_dir, "privateKey.pem")

    if os.path.exists(id_path) and os.path.exists(cert_path) and os.path.exists(key_path):
        with open(id_path) as handle:
            return handle.read().strip(), cert_path, key_path

    device_id = secrets.token_hex(16)
    key = ec.generate_private_key(ec.SECP256R1())
    name = x509.Name([x509.NameAttribute(x509.oid.NameOID.COMMON_NAME, device_id)])
    now = datetime.datetime.now(datetime.timezone.utc)
    certificate = (
        x509.CertificateBuilder()
        .subject_name(name)
        .issuer_name(name)
        .public_key(key.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(now - datetime.timedelta(days=1))
        .not_valid_after(now + datetime.timedelta(days=3650))
        .add_extension(x509.SubjectAlternativeName([x509.DNSName(device_id)]), critical=False)
        .sign(key, hashes.SHA256())
    )

    with open(key_path, "wb") as handle:
        handle.write(
            key.private_bytes(
                serialization.Encoding.PEM,
                serialization.PrivateFormat.PKCS8,
                serialization.NoEncryption(),
            )
        )
    with open(cert_path, "wb") as handle:
        handle.write(certificate.public_bytes(serialization.Encoding.PEM))
    with open(id_path, "w") as handle:
        handle.write(device_id)
    log("generated identity", device_id)
    return device_id, cert_path, key_path


def fingerprint(der):
    digest = hashes.Hash(hashes.SHA256())
    digest.update(der)
    return "sha256:" + ":".join("%02X" % byte for byte in digest.finalize())


# --------------------------------------------------------------------------------------------
# Control plane
# --------------------------------------------------------------------------------------------


class Link:
    """The KDE Connect control socket: one JSON object per line, over TLS."""

    def __init__(self, sock):
        self.sock = sock
        self.buffer = b""

    def send(self, packet_type, body):
        packet = {"id": int(time.time() * 1000), "type": packet_type, "body": body}
        send_all(self.sock, json.dumps(packet).encode() + b"\n")

    def poll(self, timeout):
        """The next packet, or None when the timeout expired. Raises on a closed link.

        The socket is non-blocking on purpose. select() calls a TLS socket readable as soon as any
        byte of a record has arrived, and a blocking recv() on half a record then waits for the rest
        - which, on a link that speaks once every two seconds, stops the media pump dead.
        """
        deadline = time.time() + timeout
        while True:
            if b"\n" in self.buffer:
                line, self.buffer = self.buffer.split(b"\n", 1)
                return json.loads(line)
            try:
                chunk = self.sock.recv(65536)
                if not chunk:
                    raise ConnectionError("control link closed")
                self.buffer += chunk
                continue
            except (ssl.SSLWantReadError, BlockingIOError):
                pass
            if time.time() >= deadline:
                return None
            select.select([self.sock], [], [], min(0.05, max(0.0, deadline - time.time())))


def identity_body(device_id, name, tcp_port=None):
    body = {
        "deviceId": device_id,
        "deviceName": name,
        "deviceType": "phone",
        "protocolVersion": PROTOCOL_VERSION,
        "incomingCapabilities": CAPABILITIES,
        "outgoingCapabilities": CAPABILITIES,
    }
    if tcp_port is not None:
        body["tcpPort"] = tcp_port
    return body


def announce(device_id, name, tcp_port, broadcast):
    """The desktop connects out to whoever announces itself, so this is how the link starts."""
    packet = {
        "id": int(time.time() * 1000),
        "type": "kdeconnect.identity",
        "body": identity_body(device_id, name, tcp_port),
    }
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    sock.sendto(json.dumps(packet).encode() + b"\n", (broadcast, CONDUIT_PORT))
    sock.close()


def establish(args, device_id, cert_path, key_path):
    """Announce, accept the desktop's connection, and take the TLS client role it expects."""
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("0.0.0.0", args.tcp_port))
    listener.listen(1)

    deadline = time.time() + args.timeout
    plain = None
    while time.time() < deadline:
        announce(device_id, args.name, args.tcp_port, args.broadcast)
        ready, _, _ = select.select([listener], [], [], 2.0)
        if ready:
            plain, address = listener.accept()
            log("desktop connected from", address)
            break
    listener.close()
    if plain is None:
        raise SystemExit("no desktop answered the announcement")

    # The desktop sends its identity in the clear and then starts the TLS *server* handshake, so
    # the side that accepted the TCP connection is the TLS client. Reading the line first is not
    # optional: those bytes are before the handshake.
    plain.settimeout(args.timeout)
    greeting = b""
    while b"\n" not in greeting:
        chunk = plain.recv(4096)
        if not chunk:
            raise SystemExit("desktop closed before sending its identity")
        greeting += chunk
    peer_identity = json.loads(greeting.split(b"\n", 1)[0])
    peer_id = peer_identity["body"]["deviceId"]
    log("desktop identity", peer_id, peer_identity["body"].get("deviceName"))

    context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    context.load_cert_chain(cert_path, key_path)
    context.check_hostname = False
    # Verified by hand against the pinned copy below, which is what the protocol asks for and what
    # a certificate store cannot express: there is no CA, only this one certificate.
    context.verify_mode = ssl.CERT_NONE
    sock = context.wrap_socket(plain, server_side=False)

    peer_der = sock.getpeercert(binary_form=True)
    pinned_path = os.path.join(args.state_dir, "peer-%s.der" % peer_id)
    if os.path.exists(pinned_path):
        with open(pinned_path, "rb") as handle:
            if handle.read() != peer_der:
                raise SystemExit("desktop certificate is not the one pinned at pairing")
        log("desktop certificate matches the pinned one")
    else:
        log("no pinned certificate for", peer_id, "- this run has to pair")

    sock.setblocking(False)
    link = Link(sock)
    link.send("kdeconnect.identity", identity_body(device_id, args.name))
    secure = link.poll(args.timeout)
    if not secure or secure.get("type") != "kdeconnect.identity":
        raise SystemExit("desktop did not repeat its identity inside TLS")
    return link, peer_id, peer_der, pinned_path


def pair(link, args, peer_der, pinned_path):
    log("requesting pairing - accept it on the desktop")
    link.send("kdeconnect.pair", {"pair": True, "timestamp": int(time.time())})
    deadline = time.time() + args.timeout
    while time.time() < deadline:
        packet = link.poll(1.0)
        if packet and packet.get("type") == "kdeconnect.pair":
            if not packet["body"].get("pair"):
                raise SystemExit("pairing refused")
            with open(pinned_path, "wb") as handle:
                handle.write(peer_der)
            log("paired, desktop certificate pinned")
            return
    raise SystemExit("pairing was not accepted in time")


# --------------------------------------------------------------------------------------------
# Media plane: RFC 4571 framing over TLS, and RTP straight through to ffmpeg
# --------------------------------------------------------------------------------------------


def media_connect(args, host, port, peer_der):
    """The answerer reaches out. PROTOCOL.md makes that the rule for both transports."""
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    context.load_cert_chain(args.cert_path, args.key_path)
    context.check_hostname = False
    context.verify_mode = ssl.CERT_NONE
    sock = context.wrap_socket(socket.create_connection((host, port), timeout=10.0))
    if sock.getpeercert(binary_form=True) != peer_der:
        raise SystemExit("media certificate is not the control link's certificate")
    # Non-blocking for the same reason as the control link, and one more: TLS 1.3 sends a session
    # ticket straight after the handshake, so the socket reads as readable with no application data
    # behind it. A blocking recv() on that waits for audio that, in the direction where we are the
    # sender, never comes.
    sock.setblocking(False)
    log("media connected to", host, port)
    return sock


def send_all(sock, payload):
    """sendall() for a non-blocking TLS socket."""
    while payload:
        try:
            payload = payload[sock.send(payload):]
        except (ssl.SSLWantWriteError, BlockingIOError):
            select.select([], [sock], [], 1.0)


def stop_ffmpeg(process):
    """SIGINT, then SIGKILL. ffmpeg finishes the file it is writing on the first and not the second."""
    process.send_signal(2)
    try:
        process.wait(timeout=15)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


def write_sdp(path, port, channels):
    with open(path, "w") as handle:
        handle.write(
            "v=0\r\n"
            "o=- 0 0 IN IP4 127.0.0.1\r\n"
            "s=kdeconnect audiostream\r\n"
            "c=IN IP4 127.0.0.1\r\n"
            "t=0 0\r\n"
            "m=audio %d RTP/AVP %d\r\n"
            "a=rtpmap:%d opus/48000/%d\r\n" % (port, OPUS_PAYLOAD_TYPE, OPUS_PAYLOAD_TYPE, channels)
        )


class Receiver:
    """RTP off the wire, into ffmpeg, and the sequence accounting that `stats` is made of."""

    def __init__(self, args, session):
        self.args = args
        self.loss = args.loss / 100.0
        self.received = 0
        self.lost = 0
        self.late = 0
        self.dropped = 0
        self.highest = None
        self.first = None
        self.payload_types = set()
        self.marker_packets = 0

        self.sink = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.rtp_port = args.rtp_port
        write_sdp(args.sdp_path, self.rtp_port, session["channels"])
        self.ffmpeg = None
        if args.output:
            self.ffmpeg = subprocess.Popen(
                [
                    "ffmpeg", "-hide_banner", "-loglevel", "warning", "-protocol_whitelist",
                    "file,udp,rtp", "-i", args.sdp_path, "-y", args.output,
                ]
            )
            time.sleep(0.5)

    def handle(self, packet):
        if len(packet) < RTP_HEADER_SIZE:
            return
        header = struct.unpack("!BBHII", packet[:RTP_HEADER_SIZE])
        if header[0] >> 6 != 2:
            return
        self.payload_types.add(header[1] & 0x7F)
        if header[1] & 0x80:
            self.marker_packets += 1
        sequence = header[2]

        if self.loss and secrets.randbelow(10000) < self.loss * 10000:
            self.dropped += 1
            return

        self.received += 1
        if self.highest is None:
            self.first = sequence
            self.highest = sequence
        else:
            ahead = (sequence - self.highest) & 0xFFFF
            if ahead == 0 or ahead > 0x8000:
                self.late += 1
            else:
                self.lost += ahead - 1
                self.highest = sequence
        self.sink.sendto(packet, ("127.0.0.1", self.rtp_port))

    def stats(self):
        return {"packetsReceived": self.received, "packetsLost": self.lost + self.dropped, "packetsLate": self.late}

    def close(self):
        # ffmpeg has to be asked to stop rather than killed, or it never writes the header of the
        # file it has been filling
        if self.ffmpeg:
            stop_ffmpeg(self.ffmpeg)
        self.sink.close()


class Sender:
    """ffmpeg's RTP, framed per RFC 4571 and put on the media socket."""

    def __init__(self, args, session):
        self.args = args
        self.loss = args.loss / 100.0
        self.sent = 0
        self.dropped = 0
        self.source = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.source.bind(("127.0.0.1", args.rtp_port))
        self.source.setblocking(False)

        frame_ms = session["frameMs"]
        self.ffmpeg = subprocess.Popen(
            [
                "ffmpeg", "-hide_banner", "-loglevel", "warning", "-re", "-f", "lavfi",
                "-i", args.input,
                "-c:a", "libopus", "-b:a", str(session.get("maxBitrate") or 128000),
                "-ac", str(session["channels"]), "-ar", "48000",
                "-frame_duration", str(frame_ms),
                "-payload_type", str(OPUS_PAYLOAD_TYPE),
                "-f", "rtp", "rtp://127.0.0.1:%d" % args.rtp_port,
            ]
        )

    def fileno(self):
        return self.source.fileno()

    def pump(self, media):
        while True:
            try:
                packet = self.source.recv(65536)
            except BlockingIOError:
                return
            if self.loss and secrets.randbelow(10000) < self.loss * 10000:
                self.dropped += 1
                continue
            send_all(media, struct.pack("!H", len(packet)) + packet)
            self.sent += 1

    def close(self):
        stop_ffmpeg(self.ffmpeg)
        self.source.close()


# --------------------------------------------------------------------------------------------


def run(args):
    device_id, cert_path, key_path = load_identity(args.state_dir)
    args.cert_path, args.key_path = cert_path, key_path
    with open(cert_path, "rb") as handle:
        own_fingerprint = fingerprint(
            x509.load_pem_x509_certificate(handle.read()).public_bytes(serialization.Encoding.DER)
        )
    link, peer_id, peer_der, pinned_path = establish(args, device_id, cert_path, key_path)

    if not os.path.exists(pinned_path):
        pair(link, args, peer_der, pinned_path)

    link.send(
        PACKET_AUDIOSTREAM,
        {
            "event": "capabilities",
            "protocol": AUDIOSTREAM_PROTOCOL,
            "codecs": ["opus"],
            "directions": ["send", "receive"],
            "transports": ["tls-tcp"],
            "sampleRates": [48000],
            "maxChannels": 2,
            "role": "phone",
        },
    )
    log("capabilities sent, waiting for an offer - start one from the desktop now")

    media = None
    receiver = None
    sender = None
    session = None
    session_id = None
    incoming = b""
    stopping = False
    last_stats = time.time()
    deadline = time.time() + args.timeout + args.seconds
    findings = []

    try:
        while time.time() < deadline and not stopping:
            sources = [link.sock]
            if media:
                sources.append(media)
            if sender:
                sources.append(sender)
            ready, _, _ = select.select(sources, [], [], 0.2)

            if sender:
                sender.pump(media)

            if media in ready:
                try:
                    chunk = media.recv(65536)
                except (ssl.SSLWantReadError, BlockingIOError):
                    chunk = b""
                else:
                    if not chunk:
                        log("media socket closed by the desktop")
                        break
                incoming += chunk
                while len(incoming) >= 2:
                    length = struct.unpack("!H", incoming[:2])[0]
                    if len(incoming) < 2 + length:
                        break
                    if receiver:
                        receiver.handle(incoming[2:2 + length])
                    incoming = incoming[2 + length:]

            while True:
                packet = link.poll(0.0)
                if not packet:
                    break
                body = packet.get("body", {})
                event = body.get("event")
                if event == "offer":
                    session = body
                    session_id = body["sessionId"]
                    log("offer", json.dumps(body))
                    if body.get("certFingerprint") != fingerprint(peer_der):
                        findings.append("offer certFingerprint does not match the pinned certificate")
                    answer = {
                        "event": "answer",
                        "sessionId": session_id,
                        "accepted": True,
                        "codec": body["codec"],
                        "sampleRate": body["sampleRate"],
                        "channels": body["channels"],
                        "frameMs": body["frameMs"],
                        "transport": body["transport"],
                        "port": 0,
                        "certFingerprint": own_fingerprint,
                        "reason": "",
                    }
                    link.send(PACKET_AUDIOSTREAM, answer)
                    media = media_connect(args, args.host, body["port"], peer_der)
                    # `direction` is the offerer's point of view, so to-peer means we play it
                    if body["direction"] == "to-peer":
                        receiver = Receiver(args, session)
                    else:
                        sender = Sender(args, session)
                    deadline = time.time() + args.seconds
                elif event == "bye":
                    log("bye", json.dumps(body))
                    stopping = True
                    break
                elif event in ("update", "capabilities", "stats"):
                    log(event, json.dumps(body))

            if session_id and time.time() - last_stats >= STATS_INTERVAL:
                last_stats = time.time()
                if receiver:
                    report = receiver.stats()
                    report.update({"event": "stats", "sessionId": session_id, "jitterMs": 0.0,
                                   "bufferMs": 0.0, "concealedMs": 0.0, "clockDriftPpm": 0.0})
                    link.send(PACKET_AUDIOSTREAM, report)
                    log("stats", json.dumps(receiver.stats()))
                else:
                    log("sent", sender.sent, "dropped", sender.dropped)
    finally:
        if session_id:
            try:
                link.send(PACKET_AUDIOSTREAM_REQUEST,
                          {"event": "bye", "sessionId": session_id, "reason": "user-stopped"})
            except OSError:
                pass
        if receiver:
            log("payload types seen:", sorted(receiver.payload_types),
                "marker packets:", receiver.marker_packets)
            log("final", json.dumps(receiver.stats()))
            receiver.close()
        if sender:
            log("sent", sender.sent, "dropped", sender.dropped)
            sender.close()
        if media:
            media.close()
        link.sock.close()

    for finding in findings:
        log("FINDING:", finding)
    return 1 if findings else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--state-dir", default=os.path.expanduser("~/.cache/audiostream-interop"))
    parser.add_argument("--name", default="interop peer")
    parser.add_argument("--host", required=True, help="address of the desktop, for the media socket")
    parser.add_argument("--broadcast", default="255.255.255.255")
    parser.add_argument("--tcp-port", type=int, default=CONDUIT_PORT)
    parser.add_argument("--rtp-port", type=int, default=5004, help="local UDP port shared with ffmpeg")
    parser.add_argument("--sdp-path", default="/tmp/audiostream-interop.sdp")
    parser.add_argument("--output", help="what ffmpeg writes the received audio to")
    parser.add_argument("--input", default="sine=frequency=440:sample_rate=48000",
                        help="lavfi source ffmpeg encodes when the desktop asks to receive")
    parser.add_argument("--loss", type=float, default=0.0, help="percent of RTP packets to drop")
    parser.add_argument("--seconds", type=float, default=30.0)
    parser.add_argument("--timeout", type=float, default=60.0)
    sys.exit(run(parser.parse_args()))


if __name__ == "__main__":
    main()
