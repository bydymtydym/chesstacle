"""Reassembly of terminal escape sequences into logical keys.

A terminal does not guarantee that the bytes of an escape sequence arrive in
one read.  Under load, pressing Up can deliver ``ESC``, then ``[``, then ``A``
in three separate reads.  A naive reader sees three garbage characters instead
of one arrow key, which is exactly the "arrows do nothing" symptom.

This module buffers incoming bytes and only hands out a key when it is
unambiguous.  A lone ``ESC`` is held for a short grace period in case its
sequence is still in flight.
"""
from __future__ import annotations

KEY_UP = "\x1b[A"
KEY_DOWN = "\x1b[B"
KEY_RIGHT = "\x1b[C"
KEY_LEFT = "\x1b[D"

ARROWS = {b"A": KEY_UP, b"B": KEY_DOWN, b"C": KEY_RIGHT, b"D": KEY_LEFT}

ESC = 0x1B


class KeyParser:
    """Incremental parser for terminal input."""

    def __init__(self, esc_hold: float = 0.10):
        self.buf = b""
        self.esc_hold = esc_hold
        self._esc_deadline = 0.0

    def feed(self, data: bytes, now: float) -> None:
        if not data:
            return
        self.buf += data
        if self.buf[:1] == bytes([ESC]):
            self._esc_deadline = now + self.esc_hold

    def next_key(self, now: float) -> str | None:
        """Return the next complete key, or None if more bytes are needed."""
        buf = self.buf
        if not buf:
            return None

        if buf[0] == ESC:
            if len(buf) == 1:
                if now < self._esc_deadline:
                    return None
                self.buf = b""
                return "\x1b"
            if buf[1] in (ord("["), ord("O")):
                # CSI ("ESC [") or SS3 ("ESC O"): the sequence ends with a
                # byte in the range 0x40..0x7E.
                for i in range(2, len(buf)):
                    if 0x40 <= buf[i] <= 0x7E:
                        seq = buf[: i + 1]
                        self.buf = buf[i + 1:]
                        return self._normalise(seq)
                if now < self._esc_deadline:
                    return None  # still incomplete
                self.buf = b""
                return "\x1b"
            # ESC followed by something else: emit ESC, keep the rest.
            self.buf = buf[1:]
            return "\x1b"

        # A regular UTF-8 character.
        for n in (1, 2, 3, 4):
            if len(buf) < n:
                break
            try:
                ch = buf[:n].decode("utf-8")
            except UnicodeDecodeError:
                continue
            if len(ch) == 1:
                self.buf = buf[n:]
                return ch
        if len(buf) >= 4:
            self.buf = buf[1:]
        return None

    def pending_escape(self, now: float) -> bool:
        """True when a bare ESC is still inside its grace period."""
        return self.buf == bytes([ESC]) and now < self._esc_deadline

    @staticmethod
    def _normalise(seq: bytes) -> str:
        """Map CSI/SS3 to the KEY_* constants; modifiers are ignored."""
        final = seq[-1:]
        return ARROWS.get(final, "")
