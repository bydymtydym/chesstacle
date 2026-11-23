#!/usr/bin/env python3
"""Drive the TUI over a pty and capture frames (headless smoke test)."""
import os, pty, select, sys, time

cmd = [".venv/bin/python", "ui/app.py", "--demo", "eve", "--depth", "6", "--delay", "0.1", "--no-sixel"]
pid, fd = pty.fork()
if pid == 0:
    os.environ["TERM"] = "xterm-256color"
    os.environ.pop("CHESS_NO_SIXEL", None)
    os.environ["CHESS_SIXEL"] = os.environ.get("SMOKE_SIXEL","0")
    os.execvp(cmd[0], cmd)

buf = b""
start = time.time()
sent = 0
while time.time() - start < 8:
    r, _, _ = select.select([fd], [], [], 0.2)
    if r:
        try:
            data = os.read(fd, 65536)
        except OSError:
            break
        if not data:
            break
        buf += data
    if time.time() - start > 5 and sent == 0:
        os.write(fd, b"q"); sent = 1
text = buf.decode("utf-8", "replace")
import re
clean = re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", text)
print("bytes:", len(buf))
print("has board border:", "┌" in clean)
print("has eval:", "eval" in clean)
print("last frame snippet:")
lines = [l for l in clean.splitlines() if l.strip()]
print("\n".join(lines[-40:]))
