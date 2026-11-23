#!/usr/bin/env python3
"""Arrow-key navigation test for the terminal UI.

Runs the UI in a pty (no X needed), sends arrow keys — including deliberately
fragmented escape sequences, which is what a loaded terminal delivers — and
checks from the rendered frame that the highlighted cursor square moved exactly
as expected.
"""
from __future__ import annotations

import os
import pty
import re
import select
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

FILES = "abcdefgh"


def pump(fd: int, seconds: float) -> bytes:
    buf = b""
    end = time.time() + seconds
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.05)
        if not r:
            continue
        try:
            data = os.read(fd, 65536)
        except OSError:
            break
        if not data:
            break
        buf += data
    return buf


def cursor_square(frame: bytes, flipped: bool = False):
    """Find the cursor cell in an ANSI frame.

    The UI positions every line with "ESC[row;colH" and never emits newlines,
    so the frame is parsed by those positioning sequences.  The cursor cell is
    drawn with a background 35 levels brighter than its square colour.
    """
    text = frame.decode("utf-8", "replace")
    # Only the last full repaint matters.
    last_clear = text.rfind("\x1b[2J")
    if last_clear >= 0:
        text = text[last_clear:]

    targets = {(255, 252, 216), (216, 171, 134)}
    rows: dict[int, list[tuple[int, int, int]]] = {}
    pos = 0
    current_row = None
    for m in re.finditer(r"\x1b\[(\d+);(\d+)H", text):
        if current_row is not None:
            segment = text[pos:m.start()]
            cells = [tuple(int(v) for v in c) for c in
                     re.findall(r"48;2;(\d+);(\d+);(\d+)m", segment)]
            rows.setdefault(current_row, []).extend(cells)
        current_row = int(m.group(1))
        pos = m.end()
    if current_row is not None:
        segment = text[pos:]
        cells = [tuple(int(v) for v in c) for c in
                 re.findall(r"48;2;(\d+);(\d+);(\d+)m", segment)]
        rows.setdefault(current_row, []).extend(cells)

    board_rows = sorted(r for r, cells in rows.items() if len(cells) >= 8)
    if not board_rows:
        return None
    # The board is the topmost block of rows that each contain 8+ cells.
    board_rows = [r for r in board_rows if r <= board_rows[0] + 7]
    for idx, r in enumerate(board_rows):
        for col, rgb in enumerate(rows[r][:8]):
            if rgb in targets:
                # Convert screen coordinates back to board coordinates.
                return (7 - col, idx) if flipped else (col, 7 - idx)
    return None


def main() -> int:
    env = dict(os.environ, TERM="xterm-256color", CHESS_NO_SIXEL="1")
    env.pop("CHESS_KEYLOG", None)
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(ROOT)
        os.execvpe("python3", ["python3", "ui/app.py", "--demo", "pve", "--depth", "3"], env)

    failures = 0

    def check(name: str, got, want) -> None:
        nonlocal failures
        if got != want:
            failures += 1
            print(f"FAIL {name}: cursor at {got}, expected {want}")
        else:
            print(f"ok   {name}: {FILES[want[0]]}{want[1] + 1}")

    try:
        frame = pump(fd, 4.0)
        start = cursor_square(frame)
        print(f"start cursor: {FILES[start[0]]}{start[1] + 1}" if start else "start cursor: not found")
        if start != (4, 1):
            print("FAIL start: expected e2")
            failures += 1

        # single arrow, whole sequence
        os.write(fd, b"\x1b[A")
        frame = pump(fd, 0.8)
        check("up", cursor_square(frame), (4, 2))

        # fragmented delivery: the real-world failure mode
        for chunk in (b"\x1b", b"[", b"C"):
            os.write(fd, chunk)
            time.sleep(0.01)
        frame = pump(fd, 0.8)
        check("right (fragmented)", cursor_square(frame), (5, 2))

        for chunk in (b"\x1b", b"[", b"B"):
            os.write(fd, chunk)
            time.sleep(0.01)
        frame = pump(fd, 0.8)
        check("down (fragmented)", cursor_square(frame), (5, 1))

        os.write(fd, b"\x1b[D")
        frame = pump(fd, 0.8)
        check("left", cursor_square(frame), (4, 1))

        # several keys in one read must all be applied
        os.write(fd, b"\x1b[A\x1b[A\x1b[C")
        frame = pump(fd, 0.9)
        check("up up right", cursor_square(frame), (5, 3))

        # edges clamp instead of wrapping
        os.write(fd, b"\x1b[D" * 10)
        frame = pump(fd, 0.9)
        check("left clamps", cursor_square(frame), (0, 3))

        os.write(fd, b"\x1b[A" * 10)
        frame = pump(fd, 0.9)
        check("up clamps", cursor_square(frame), (0, 7))

        # 'f' flips the board: the cursor stays on the same square
        os.write(fd, b"f")
        frame = pump(fd, 0.9)
        check("flip keeps square", cursor_square(frame, flipped=True), (0, 7))

        # ... and navigating after a flip must still follow the screen.
        # On a8 with the board flipped, screen-up is the only way inwards.
        os.write(fd, b"\x1b[A")
        frame = pump(fd, 0.9)
        check("flipped up", cursor_square(frame, flipped=True), (0, 6))

        # Play a move with the keyboard: select e2, walk to e4, press Enter.
        os.write(fd, b"f")            # unflip, back to white's view
        pump(fd, 0.6)
        os.write(fd, b"n")            # new game -> cursor back on e2
        frame = pump(fd, 1.0)
        check("new game resets cursor", cursor_square(frame), (4, 1))

        os.write(fd, b"\r")           # select the pawn on e2
        pump(fd, 0.4)
        os.write(fd, b"\x1b[A\x1b[A")  # e2 -> e4
        frame = pump(fd, 0.9)
        check("walk to e4", cursor_square(frame), (4, 3))
        os.write(fd, b"\r")           # commit the move
        frame = pump(fd, 1.2)
        text = frame.decode("utf-8", "replace")
        moved = "e4" in text or "e2e4" in text
        if moved:
            print("ok   move played: e2-e4")
        else:
            failures += 1
            print("FAIL move: e2e4 not seen in the frame")

        os.write(fd, b"q")
        pump(fd, 0.5)
    finally:
        try:
            os.close(fd)
        except OSError:
            pass

    print()
    print("ARROW TEST:", "PASSED" if failures == 0 else f"FAILED ({failures})")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
