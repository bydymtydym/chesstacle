#!/usr/bin/env python3
"""Unit tests for the terminal key parser (arrow keys, split reads, UTF-8)."""
from __future__ import annotations

import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ui"))

from keymap import KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_UP, KeyParser  # noqa: E402

T = 1000.0  # arbitrary monotonic timestamp


def parse_one(chunks: list[bytes], advance: float = 0.0) -> list[str]:
    """Feed chunks one by one, return every key produced."""
    p = KeyParser()
    out: list[str] = []
    now = T
    for c in chunks:
        p.feed(c, now)
        while True:
            k = p.next_key(now)
            if k is None:
                break
            out.append(k)
        now += advance
    # After the grace period, a lone ESC must surface.
    now += 1.0
    while True:
        k = p.next_key(now)
        if k is None:
            break
        out.append(k)
    return out


def main() -> int:
    failures = 0

    def check(name: str, got, want) -> None:
        nonlocal failures
        if got != want:
            failures += 1
            print(f"FAIL {name}: got {got!r}, want {want!r}")
        else:
            print(f"ok   {name}")

    # Whole sequences in one read (the easy case).
    check("up whole", parse_one([b"\x1b[A"]), [KEY_UP])
    check("down whole", parse_one([b"\x1b[B"]), [KEY_DOWN])
    check("right whole", parse_one([b"\x1b[C"]), [KEY_RIGHT])
    check("left whole", parse_one([b"\x1b[D"]), [KEY_LEFT])

    # The real bug: the terminal delivers the sequence in pieces.
    check("up split 3", parse_one([b"\x1b", b"[", b"A"]), [KEY_UP])
    check("left split 2+1", parse_one([b"\x1b[", b"D"]), [KEY_LEFT])
    check("down split 1+2", parse_one([b"\x1b", b"[B"]), [KEY_DOWN])
    check("up split with delay", parse_one([b"\x1b", b"[", b"A"], advance=0.02), [KEY_UP])
    check("up split slow", parse_one([b"\x1b", b"[", b"A"], advance=0.09), [KEY_UP])

    # Application cursor mode (some terminals send ESC O A when in that mode).
    check("SS3 up", parse_one([b"\x1bOA"]), [KEY_UP])
    check("SS3 left split", parse_one([b"\x1b", b"O", b"D"]), [KEY_LEFT])

    # Modified arrows: shift/ctrl variants still act as plain arrows.
    check("ctrl-up", parse_one([b"\x1b[1;5A"]), [KEY_UP])
    check("shift-right", parse_one([b"\x1b[1;2C"]), [KEY_RIGHT])

    # Several keys in one read.
    check("two arrows", parse_one([b"\x1b[A\x1b[B"]), [KEY_UP, KEY_DOWN])
    check("letters", parse_one([b"nqu"]), ["n", "q", "u"])
    check("arrow then letter", parse_one([b"\x1b[Cq"]), [KEY_RIGHT, "q"])

    # A genuine ESC press must still come through after the grace period.
    check("lone esc", parse_one([b"\x1b"]), ["\x1b"])

    # UTF-8 input must not be shredded.
    check("cyrillic", parse_one(["ш".encode()]), ["ш"])
    check("cyrillic then arrow", parse_one(["ш".encode() + b"\x1b[A"]), ["ш", KEY_UP])

    print()
    print("KEYPARSER TEST:", "PASSED" if failures == 0 else f"FAILED ({failures})")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
