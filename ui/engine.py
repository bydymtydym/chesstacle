"""UCI engine wrapper with a background reader thread."""
from __future__ import annotations

import queue
import subprocess
import threading
import time
from dataclasses import dataclass, field
from typing import Callable, Optional


@dataclass
class Info:
    depth: int = 0
    seldepth: int = 0
    score_cp: Optional[int] = None
    mate: Optional[int] = None
    nodes: int = 0
    nps: int = 0
    time_ms: int = 0
    pv: list[str] = field(default_factory=list)
    multipv: int = 1

    @property
    def score_text(self) -> str:
        if self.mate is not None:
            return f"#{self.mate:+d}"
        if self.score_cp is not None:
            return f"{self.score_cp / 100:+.2f}"
        return "?"


class Engine:
    """Minimal, robust UCI client."""

    def __init__(self, path: str, name: str = "engine", options: Optional[dict] = None):
        self.path = path
        self.name = name
        self.options = options or {}
        self.proc: Optional[subprocess.Popen] = None
        self._lines: "queue.Queue[str]" = queue.Queue()
        self._reader: Optional[threading.Thread] = None
        self._lock = threading.Lock()
        self.info: Info = Info()
        self.bestmove: Optional[str] = None
        self._bestmove_event = threading.Event()
        self.on_info: Optional[Callable[[Info], None]] = None
        self.pending: list[str] = []
        self.id_name = name

    # -- lifecycle -----------------------------------------------------
    def start(self) -> None:
        self.proc = subprocess.Popen(
            [self.path],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            bufsize=1,
        )
        self._reader = threading.Thread(target=self._read_loop, daemon=True)
        self._reader.start()
        self.send("uci")
        self.wait_for("uciok", timeout=5.0)
        for k, v in self.options.items():
            self.setoption(k, v)
        self.send("isready")
        self.wait_for("readyok", timeout=10.0)

    def stop(self) -> None:
        if not self.proc:
            return
        try:
            self.send("quit")
            self.proc.wait(timeout=1.0)
        except Exception:
            try:
                self.proc.kill()
            except Exception:
                pass
        self.proc = None

    def alive(self) -> bool:
        return self.proc is not None and self.proc.poll() is None

    # -- io ------------------------------------------------------------
    def send(self, cmd: str) -> None:
        with self._lock:
            if not self.proc or not self.proc.stdin:
                return
            try:
                self.proc.stdin.write(cmd + "\n")
                self.proc.stdin.flush()
            except Exception:
                pass

    def _read_loop(self) -> None:
        assert self.proc and self.proc.stdout
        for line in self.proc.stdout:
            line = line.strip()
            if not line:
                continue
            if line.startswith("info "):
                self._handle_info(line)
            elif line.startswith("bestmove"):
                parts = line.split()
                self.bestmove = parts[1] if len(parts) > 1 else None
                self._bestmove_event.set()
            elif line.startswith("id name "):
                self.id_name = line[8:]
            self._lines.put(line)

    def _handle_info(self, line: str) -> None:
        info = Info()
        toks = line.split()
        i = 1
        while i < len(toks):
            t = toks[i]
            try:
                if t == "depth":
                    info.depth = int(toks[i + 1]); i += 2
                elif t == "seldepth":
                    info.seldepth = int(toks[i + 1]); i += 2
                elif t == "multipv":
                    info.multipv = int(toks[i + 1]); i += 2
                elif t == "score":
                    kind, val = toks[i + 1], int(toks[i + 2])
                    if kind == "cp":
                        info.score_cp = val
                    elif kind == "mate":
                        info.mate = val
                    i += 3
                elif t == "nodes":
                    info.nodes = int(toks[i + 1]); i += 2
                elif t == "nps":
                    info.nps = int(toks[i + 1]); i += 2
                elif t == "time":
                    info.time_ms = int(toks[i + 1]); i += 2
                elif t == "pv":
                    info.pv = toks[i + 1:]
                    break
                else:
                    i += 1
            except (IndexError, ValueError):
                break
        if info.pv or info.depth:
            self.info = info
            if self.on_info:
                self.on_info(info)

    def wait_for(self, token: str, timeout: float = 5.0) -> bool:
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                line = self._lines.get(timeout=0.05)
            except queue.Empty:
                continue
            if line == token or line.endswith(token):
                return True
        return False

    def drain(self) -> None:
        while not self._lines.empty():
            try:
                self._lines.get_nowait()
            except queue.Empty:
                break

    # -- commands ------------------------------------------------------
    def setoption(self, name: str, value: str) -> None:
        self.send(f"setoption name {name} value {value}")

    def new_game(self) -> None:
        self.drain()
        self.bestmove = None
        self._bestmove_event.clear()
        self.info = Info()
        self.send("ucinewgame")
        self.send("isready")
        self.wait_for("readyok", timeout=10.0)

    def position(self, moves: list[str], start_fen: Optional[str] = None) -> None:
        if start_fen:
            self.send(f"position fen {start_fen} moves {' '.join(moves)}")
        else:
            self.send(f"position startpos moves {' '.join(moves)}")

    def go(self, **limits) -> None:
        self.bestmove = None
        self.info = Info()  # never let the panel show the previous move's score
        self._bestmove_event.clear()
        parts = ["go"]
        for k, v in limits.items():
            if v is None:
                continue
            if isinstance(v, bool):
                if v:
                    parts.append(k)
            else:
                parts += [k, str(v)]
        self.send(" ".join(parts))

    def wait_bestmove(self, timeout: Optional[float] = None) -> Optional[str]:
        if self._bestmove_event.wait(timeout):
            return self.bestmove
        return None

    def stop_search(self) -> Optional[str]:
        self.send("stop")
        return self.wait_bestmove(timeout=3.0)
