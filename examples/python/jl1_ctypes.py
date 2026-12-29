# SPDX-License-Identifier: GPL-3.0-or-later
"""Python ctypes binding for libjl1 (example, not a packaged module).

Part of libjl1 by DX Jungle (https://dxjungle.nl).

Powered by JungleLink JL1 — DX Jungle
https://dxjungle.nl
Attribution term: GPLv3 section 7(b), see NOTICE. Show the line
above visibly in your About/credits screen.

Usage:
    from jl1_ctypes import Jl1
    tx = Jl1("PD1ABC", grid="JO22NC", speed="normal")
    pcm = tx.encode("PD1XYZ", "Hello Jungle")   # list[float], 12 kHz
    rx = Jl1("PD1XYZ")
    for msg in rx.decode(pcm):
        print(msg["src"], msg["grid"], msg["text"], msg["snr_db"])

The shared library is found via $LIBJL1_PATH, next to this file, or in
../../build. Build it first: cmake -S . -B build && cmake --build build
"""
import ctypes
import os
import sys

ATTRIBUTION = ("Powered by JungleLink JL1 \u2014 DX Jungle\n"
               "https://dxjungle.nl")

SPEEDS = {"robust": 0, "normal": 1, "fast": 2}
TYPES = {"hello": 1, "connect": 2, "connect_ack": 3, "chat": 4,
         "cq": 5, "ack": 6, "bye": 7, "ping": 8, "pong": 9}
TYPE_NAMES = {v: k.upper() for k, v in TYPES.items()}


def _load_library():
    candidates = []
    if os.environ.get("LIBJL1_PATH"):
        candidates.append(os.environ["LIBJL1_PATH"])
    here = os.path.dirname(os.path.abspath(__file__))
    for name in ("libjl1.so", "libjl1.dylib", "jl1.dll"):
        candidates.append(os.path.join(here, name))
        candidates.append(os.path.join(here, "..", "..", "build", name))
    candidates += ["libjl1.so", "libjl1.dylib", "jl1.dll"]
    for candidate in candidates:
        try:
            return ctypes.CDLL(candidate)
        except OSError:
            continue
    raise OSError("libjl1 shared library not found; build it or set "
                  "LIBJL1_PATH")


_lib = _load_library()


class _Relay(ctypes.Structure):
    _fields_ = [
        ("hop_count", ctypes.c_int), ("hop_limit", ctypes.c_int),
        ("origin", ctypes.c_char * 33), ("last_relay", ctypes.c_char * 33),
        ("path", (ctypes.c_char * 33) * 4), ("path_count", ctypes.c_int),
        ("origin_msg", ctypes.c_int), ("gateway", ctypes.c_char * 33),
        ("has_rx_snr", ctypes.c_int), ("rx_snr_db", ctypes.c_int),
        ("freq_hz", ctypes.c_int64), ("timestamp", ctypes.c_int64),
        ("role", ctypes.c_int),
        ("session_binding", ctypes.c_uint8 * 64),
        ("session_binding_len", ctypes.c_size_t),
        ("unknown_tlvs", ctypes.c_uint8 * 128),
        ("unknown_tlvs_len", ctypes.c_size_t),
    ]


class _Message(ctypes.Structure):
    _fields_ = [
        ("type", ctypes.c_int), ("flags", ctypes.c_int),
        ("src", ctypes.c_char * 33), ("dst", ctypes.c_char * 33),
        ("grid", ctypes.c_char * 7),
        ("text", ctypes.c_char * 4097), ("raw_text", ctypes.c_char * 4097),
        ("session_id", ctypes.c_uint16), ("msg_id", ctypes.c_uint16),
        ("frag_index", ctypes.c_int), ("frag_count", ctypes.c_int),
        ("broadcast", ctypes.c_int), ("is_beacon", ctypes.c_int),
        ("encrypted", ctypes.c_int), ("decrypted", ctypes.c_int),
        ("enc_prefix", ctypes.c_char * 64),
        ("ack_msg_id", ctypes.c_uint16), ("ack_bitmap", ctypes.c_uint32),
        ("ack_snr_db", ctypes.c_int), ("ack_has_snr", ctypes.c_int),
        ("ack_suggested_speed", ctypes.c_int),
        ("speed", ctypes.c_int), ("snr_db", ctypes.c_double),
        ("freq_offset_hz", ctypes.c_double),
        ("sync_quality", ctypes.c_double),
        ("has_relay", ctypes.c_int), ("relay", _Relay),
    ]


class _Config(ctypes.Structure):
    _fields_ = [
        ("callsign", ctypes.c_char_p), ("grid", ctypes.c_char_p),
        ("speed", ctypes.c_int), ("passphrase", ctypes.c_char_p),
        ("key", ctypes.c_void_p), ("encryption_enabled", ctypes.c_int),
        ("on_message", ctypes.c_void_p), ("user_data", ctypes.c_void_p),
    ]


class _TxOptions(ctypes.Structure):
    _fields_ = [
        ("type", ctypes.c_int), ("src", ctypes.c_char_p),
        ("dst", ctypes.c_char_p), ("text", ctypes.c_char_p),
        ("grid", ctypes.c_char_p), ("speed", ctypes.c_int),
        ("session_id", ctypes.c_uint16), ("msg_id", ctypes.c_uint16),
        ("ack_requested", ctypes.c_int), ("encrypt", ctypes.c_int),
        ("nonce", ctypes.c_void_p),
        ("ack_msg_id", ctypes.c_uint16), ("ack_bitmap", ctypes.c_uint32),
        ("ack_snr_db", ctypes.c_int), ("ack_has_snr", ctypes.c_int),
        ("ack_suggested_speed", ctypes.c_int),
        ("relay", ctypes.c_void_p),
    ]


_lib.jl1_create.restype = ctypes.c_void_p
_lib.jl1_configure.argtypes = [ctypes.c_void_p, ctypes.POINTER(_Config)]
_lib.jl1_encode.argtypes = [ctypes.c_void_p, ctypes.POINTER(_TxOptions),
                            ctypes.POINTER(ctypes.c_float), ctypes.c_size_t,
                            ctypes.POINTER(ctypes.c_size_t),
                            ctypes.POINTER(ctypes.c_uint16)]
_lib.jl1_decode.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float),
                            ctypes.c_size_t]
_lib.jl1_process_audio.argtypes = _lib.jl1_decode.argtypes
_lib.jl1_flush.argtypes = [ctypes.c_void_p]
_lib.jl1_poll.argtypes = [ctypes.c_void_p, ctypes.POINTER(_Message)]
_lib.jl1_reset.argtypes = [ctypes.c_void_p]
_lib.jl1_destroy.argtypes = [ctypes.c_void_p]
_lib.jl1_version.restype = ctypes.c_char_p
_lib.jl1_get_snr.argtypes = [ctypes.c_void_p]
_lib.jl1_get_snr.restype = ctypes.c_double


def version():
    return _lib.jl1_version().decode()


class Jl1:
    """One JL1 station/decoder instance. Multiple instances are
    independent."""

    def __init__(self, callsign=None, grid=None, speed="normal",
                 passphrase=None, encryption=False):
        self._ctx = _lib.jl1_create()
        if not self._ctx:
            raise MemoryError("jl1_create failed")
        config = _Config()
        config.callsign = callsign.encode() if callsign else None
        config.grid = grid.encode() if grid else None
        config.speed = SPEEDS[speed]
        config.passphrase = passphrase.encode() if passphrase else None
        config.encryption_enabled = 1 if encryption else 0
        if _lib.jl1_configure(self._ctx, ctypes.byref(config)) != 0:
            _lib.jl1_destroy(self._ctx)
            raise ValueError("invalid callsign or grid")

    def close(self):
        if self._ctx:
            _lib.jl1_destroy(self._ctx)
            self._ctx = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def encode(self, dst, text, msg_type="chat", speed=None, msg_id=0):
        """Encode a message to a list of float PCM samples at 12 kHz."""
        options = _TxOptions()
        options.type = TYPES[msg_type]
        options.dst = dst.encode() if dst else None
        options.text = text.encode()
        options.speed = SPEEDS[speed] if speed else -1
        options.encrypt = -1
        options.msg_id = msg_id
        options.ack_requested = 1 if dst and dst != "*" else 0
        count = ctypes.c_size_t(0)
        rc = _lib.jl1_encode(self._ctx, ctypes.byref(options), None, 0,
                             ctypes.byref(count), None)
        if rc != -3:  # JL1_ERR_NO_SPACE carries the required size
            raise ValueError(f"jl1_encode failed ({rc})")
        buffer = (ctypes.c_float * count.value)()
        rc = _lib.jl1_encode(self._ctx, ctypes.byref(options), buffer,
                             count.value, ctypes.byref(count), None)
        if rc != 0:
            raise ValueError(f"jl1_encode failed ({rc})")
        return list(buffer[:count.value])

    def _drain(self):
        messages = []
        msg = _Message()
        while _lib.jl1_poll(self._ctx, ctypes.byref(msg)) == 1:
            messages.append({
                "type": TYPE_NAMES.get(msg.type, "UNKNOWN"),
                "src": msg.src.decode(), "dst": msg.dst.decode(),
                "grid": msg.grid.decode(),
                "text": msg.text.decode(errors="replace"),
                "raw_text": msg.raw_text.decode(errors="replace"),
                "msg_id": msg.msg_id, "broadcast": bool(msg.broadcast),
                "is_beacon": bool(msg.is_beacon),
                "encrypted": bool(msg.encrypted),
                "decrypted": bool(msg.decrypted),
                "speed": msg.speed, "snr_db": msg.snr_db,
                "freq_offset_hz": msg.freq_offset_hz,
                "has_relay": bool(msg.has_relay),
                "relay_hop_count": msg.relay.hop_count,
                "relay_last_relay": msg.relay.last_relay.decode(),
            })
        return messages

    def decode(self, samples):
        """Decode a complete PCM buffer; returns a list of dicts."""
        buffer = (ctypes.c_float * len(samples))(*samples)
        _lib.jl1_decode(self._ctx, buffer, len(samples))
        return self._drain()

    def process_audio(self, samples):
        """Feed streaming PCM; returns newly decoded messages."""
        buffer = (ctypes.c_float * len(samples))(*samples)
        _lib.jl1_process_audio(self._ctx, buffer, len(samples))
        return self._drain()

    def flush(self):
        _lib.jl1_flush(self._ctx)
        return self._drain()

    @property
    def snr_db(self):
        return _lib.jl1_get_snr(self._ctx)


if __name__ == "__main__":
    print("libjl1", version())
    with Jl1("PD1ABC", grid="JO22NC", speed="normal") as tx, \
            Jl1("PD1XYZ") as rx:
        pcm = tx.encode("PD1XYZ", "Hello Jungle")
        print(f"TX {len(pcm)} samples ({len(pcm) / 12000:.2f} s)")
        for message in rx.decode(pcm):
            print("RX", message)
    sys.exit(0)
