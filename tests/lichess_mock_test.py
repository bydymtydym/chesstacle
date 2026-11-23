#!/usr/bin/env python3
"""Offline mock of the Lichess Bot API to verify the bot wiring end-to-end.

Starts a local HTTP server that speaks just enough of the Lichess protocol to
play one game, runs LichessBot against it, and asserts that our engine replied
with legal moves over the whole game.
"""
from __future__ import annotations

import json
import os
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def _ensure_project_python() -> None:
    """Re-exec under .venv when this interpreter lacks the project dependencies.

    The machine's `python3` does not have python-chess installed; the project
    keeps its dependencies in .venv. Running `python3 ui/app.py` therefore
    silently re-launches itself with the virtualenv interpreter.
    """
    import os as _os
    import sys as _sys
    root = _os.path.dirname(_os.path.dirname(_os.path.abspath(__file__)))
    venv_py = _os.path.join(root, ".venv", "bin", "python")
    venv_dir = _os.path.join(root, ".venv")
    in_venv = _os.path.realpath(_sys.prefix) == _os.path.realpath(venv_dir)
    if _os.path.exists(venv_py) and not in_venv:
        _os.execv(venv_py, [venv_py, _os.path.abspath(__file__), *_sys.argv[1:]])
    _sys.exit(
        "python-chess is not installed for this interpreter.\n"
        "Run ./run.sh instead, or create the environment:\n"
        "  python3 -m venv .venv && .venv/bin/pip install -r requirements.txt"
    )

try:
    import chess
except ModuleNotFoundError:
    _ensure_project_python()



sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
from lichess_bot import LichessBot  # noqa: E402

GAME_ID = "mock1234"
STATE = {"moves": [], "ply": 0, "done": None, "wtime": 60000, "btime": 60000}
MOVE_EVENTS: list[chess.Move] = []
COND = threading.Condition()


def state_payload() -> dict:
    status = "started"
    if STATE["done"]:
        status = STATE["done"]
    return {
        "type": "gameState",
        "moves": " ".join(STATE["moves"]),
        "wtime": STATE["wtime"],
        "btime": STATE["btime"],
        "winc": 2,
        "binc": 2,
        "status": status,
    }


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):  # silence
        pass

    def _send_json(self, obj, status=200):
        body = (json.dumps(obj) + "\n").encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/x-ndjson")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
        self.wfile.flush()

    def do_GET(self):
        if self.path == "/api/account":
            self._send_json({"username": "mockbot", "title": "BOT"})
        elif self.path == "/api/stream/event":
            self.send_response(200)
            self.send_header("Content-Type", "application/x-ndjson")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()

            def chunk(obj):
                data = (json.dumps(obj) + "\n").encode()
                self.wfile.write(b"%x\r\n%s\r\n" % (len(data), data))
                self.wfile.flush()

            try:
                chunk({"type": "gameStart", "game": {"id": GAME_ID}})
                # Wait for the game to finish.
                deadline = time.time() + 90
                while not STATE["done"] and time.time() < deadline:
                    time.sleep(0.1)
                chunk({"type": "gameFinish", "game": {"id": GAME_ID}})
                self.wfile.write(b"0\r\n\r\n")
                self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                pass
        elif self.path.startswith(f"/api/bot/game/stream/{GAME_ID}"):
            self.send_response(200)
            self.send_header("Content-Type", "application/x-ndjson")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()

            def chunk(obj):
                data = (json.dumps(obj) + "\n").encode()
                self.wfile.write(b"%x\r\n%s\r\n" % (len(data), data))
                self.wfile.flush()

            try:
                chunk({
                    "type": "gameFull",
                    "id": GAME_ID,
                    "speed": "rapid",
                    "white": {"id": "mockbot", "name": "mockbot"},
                    "black": {"id": "opponent", "name": "opponent"},
                    "state": state_payload(),
                })
                # Opponent answers with a random legal move until the game ends.
                board = chess.Board()
                for uci in STATE["moves"]:
                    board.push_uci(uci)
                while not STATE["done"]:
                    with COND:
                        COND.wait(timeout=10)
                    if STATE["done"]:
                        break
                    board = chess.Board()
                    for uci in STATE["moves"]:
                        board.push_uci(uci)
                    if board.is_game_over(claim_draw=True):
                        STATE["done"] = "mate" if board.is_checkmate() else "draw"
                        chunk(state_payload())
                        break
                    if board.turn == chess.BLACK:
                        move = next(iter(board.legal_moves))
                        board.push(move)
                        STATE["moves"].append(move.uci())
                        MOVE_EVENTS.append(move)
                        chunk(state_payload())
                chunk(state_payload())
                self.wfile.write(b"0\r\n\r\n")
                self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                pass
        else:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        if length:
            self.rfile.read(length)
        if self.path.startswith(f"/api/bot/game/{GAME_ID}/move/"):
            uci = self.path.rsplit("/", 1)[-1]
            with COND:
                board = chess.Board()
                for mv in STATE["moves"]:
                    board.push_uci(mv)
                try:
                    move = chess.Move.from_uci(uci)
                except ValueError:
                    self._send_json({"error": "bad move"}, 400)
                    return
                if board.turn != chess.WHITE or move not in board.legal_moves:
                    self._send_json({"error": "illegal"}, 400)
                    return
                board.push(move)
                STATE["moves"].append(uci)
                STATE["ply"] = len(STATE["moves"])
                if board.is_game_over(claim_draw=True):
                    STATE["done"] = "mate" if board.is_checkmate() else "draw"
                COND.notify_all()
            self._send_json({"ok": True})
        else:
            self._send_json({"ok": True})


def main() -> int:
    server = ThreadingHTTPServer(("127.0.0.1", 8766), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()

    bot = LichessBot("dummy-token", "build/chesstacle", {"Book": "false"},
                     movetime_min_ms=30, movetime_max_ms=120, verbose=True,
                     api="http://127.0.0.1:8766")
    bot.username = "mockbot"

    worker = threading.Thread(target=bot.stream_events, daemon=True)
    worker.start()

    deadline = time.time() + 120
    while not STATE["done"] and time.time() < deadline:
        time.sleep(0.5)
    bot.running = False
    time.sleep(0.5)
    server.shutdown()

    print("\nmoves played:", len(STATE["moves"]), "status:", STATE["done"])
    ok = STATE["done"] is not None and len(STATE["moves"]) >= 2
    print("MOCK LICHESS TEST:", "PASSED" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
