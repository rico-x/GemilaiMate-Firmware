#!/usr/bin/env python3
"""Reference sender and receiver for docs/voice-satellite-protocol.md (GEA1 audio, GES1 state). Standard library only."""
import argparse
import random
import socket
import struct
import time
import wave

AUDIO = struct.Struct("<4sIII")  # magic, device_id, stream_id, sequence; 640 bytes of PCM16 follow
STATE = struct.Struct("<4sIIIB3xII")  # ..., sequence, state, dropped, uptime_ms
PCM_BYTES = 640
BLOCK_S = 0.02
MAX_FILL = 10  # blocks of silence for a gap; a longer one is a break
OFF, STREAMING, PAUSED_BREW = 0, 1, 2


def audio_packet(device, stream, sequence, pcm):
    return AUDIO.pack(b"GEA1", device, stream, sequence) + pcm


def state_packet(device, stream, sequence, state, dropped, uptime_ms):
    return STATE.pack(b"GES1", device, stream, sequence, state, dropped, uptime_ms & 0xFFFFFFFF)


def parse(packet):
    """("audio", device, stream, sequence, pcm), ("state", device, stream, sequence, state, dropped, uptime) or None."""
    if len(packet) == AUDIO.size + PCM_BYTES and packet[:4] == b"GEA1":
        return ("audio", *AUDIO.unpack_from(packet)[1:], packet[AUDIO.size :])
    if len(packet) == STATE.size and packet[:4] == b"GES1":
        return ("state", *STATE.unpack(packet)[1:])
    return None


def send(args):
    with wave.open(args.wav, "rb") as source:
        if (source.getnchannels(), source.getsampwidth(), source.getframerate()) != (1, 2, 16000):
            raise SystemExit("The WAV must be 16 kHz, 16 bit, mono")
        pcm = source.readframes(source.getnframes())
    blocks = [pcm[i : i + PCM_BYTES].ljust(PCM_BYTES, b"\0") for i in range(0, len(pcm), PCM_BYTES)]
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    target = (args.host, args.port)
    rng = random.Random(args.seed)
    started = time.monotonic()
    stream, sequence, lost = random.randrange(1, 1 << 32), 0, 0

    def report(state):
        sock.sendto(state_packet(args.device, stream, sequence, state, 0, int((time.monotonic() - started) * 1000)), target)

    due = started
    report(STREAMING)
    for index, block in enumerate(blocks):
        if args.pause_at is not None and index == int(args.pause_at / BLOCK_S):
            for _ in range(2):
                report(PAUSED_BREW)
                time.sleep(1)
            due += 2
            stream, sequence = random.randrange(1, 1 << 32), 0
            report(STREAMING)
        if index and index % 50 == 0:
            report(STREAMING)
        time.sleep(max(0, due - time.monotonic()))
        if rng.random() * 100 < args.loss:
            lost += 1
        else:
            sock.sendto(audio_packet(args.device, stream, sequence, block), target)
        sequence += 1
        due += BLOCK_S
    report(OFF)
    print(f"sent {len(blocks) - lost} blocks, lost on purpose {lost}")


def receive(args):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind((args.bind, args.port))
    sock.settimeout(3)
    stream, expected = None, 0
    old_streams = set()
    stats = dict(blocks=0, filled=0, breaks=0, late=0, invalid=0, streams=0)
    last_state = None
    with wave.open(args.out, "wb") as out:
        out.setparams((1, 2, 16000, 0, "NONE", ""))
        while True:
            try:
                packet = sock.recv(2048)
            except socket.timeout:
                if stream is None and last_state is None:
                    continue
                print("no packets for 3 s: microphone offline")
                break
            message = parse(packet)
            if message is None or message[1] != args.device:
                stats["invalid"] += 1
                continue
            if message[0] == "state":
                if message[4] != last_state:
                    last_state = message[4]
                    print(f"state {last_state}, stream {message[2]:08x}, next block {message[3]}")
                if last_state == OFF:
                    break
                continue
            _, _, incoming, sequence, pcm = message
            if incoming != stream:
                if incoming in old_streams:
                    stats["late"] += 1
                    continue
                if stream is not None:
                    old_streams.add(stream)
                stream, expected = incoming, sequence
                stats["streams"] += 1
            # No jitter buffer here: a reordered packet counts as late. The server needs one of 60-100 ms.
            if sequence < expected:
                stats["late"] += 1
                continue
            gap = sequence - expected
            if gap > MAX_FILL:
                stats["breaks"] += 1
            elif gap:
                out.writeframes(bytes(PCM_BYTES * gap))
                stats["filled"] += gap
            out.writeframes(pcm)
            stats["blocks"] += 1
            expected = sequence + 1
    print(", ".join(f"{key} {value}" for key, value in stats.items()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    sender = commands.add_parser("send", help="stream a WAV as the display would")
    sender.add_argument("wav")
    sender.add_argument("--host", required=True)
    sender.add_argument("--loss", type=float, default=0, help="percent of audio packets to drop")
    sender.add_argument("--pause-at", type=float, help="second at which to pause for 2 s, as for a brew")
    sender.add_argument("--seed", type=int, default=1, help="of the packet loss")
    sender.set_defaults(run=send)
    receiver = commands.add_parser("receive", help="write one microphone to a WAV until it stops")
    receiver.add_argument("--out", required=True)
    receiver.add_argument("--bind", default="0.0.0.0")
    receiver.set_defaults(run=receive)
    for command in (sender, receiver):
        command.add_argument("--port", type=int, default=10700)
        command.add_argument("--device", type=int, default=1)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
