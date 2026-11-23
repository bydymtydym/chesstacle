#!/usr/bin/env python3
"""Match runner: play N games between two UCI engines and report Elo difference.

Each game is played in an isolated process/thread pair. Opening positions are
drawn from a Polyglot book (or a supplied PGN/EPD list) so games diverge.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import json
import math
import os
import random
import sys
import time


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


import chess.engine
import chess.pgn
import chess.polyglot

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ui"))
import render  # noqa: E402  (unused, keeps path convention)


def opening_positions(book_path: str, count: int, plies: int, seed: int) -> list[chess.Board]:
    rng = random.Random(seed)
    out: list[chess.Board] = []
    if book_path and os.path.exists(book_path):
        reader = chess.polyglot.open_reader(book_path)
        seen = set()
        attempts = 0
        while len(out) < count and attempts < count * 60:
            attempts += 1
            board = chess.Board()
            for _ in range(plies):
                entries = list(reader.find_all(board))
                if not entries:
                    break
                total = sum(e.weight for e in entries)
                pick = rng.uniform(0, total)
                acc = 0.0
                chosen = entries[-1]
                for e in entries:
                    acc += e.weight
                    if acc >= pick:
                        chosen = e
                        break
                board.push(chosen.move)
            key = board.fen()
            if key in seen:
                continue
            seen.add(key)
            out.append(board)
        reader.close()
    while len(out) < count:
        out.append(chess.Board())
    return out


def play_one(job: dict) -> dict:
    idx = job["idx"]
    fen = job["fen"]
    white_cmd = job["white"]
    black_cmd = job["black"]
    movetime = job["movetime"]
    nodes = job["nodes"]
    depth = job["depth"]
    max_moves = job["max_moves"]

    board = chess.Board(fen)
    engines: list[chess.engine.SimpleEngine] = []
    try:
        try:
            w = chess.engine.SimpleEngine.popen_uci(white_cmd, timeout=30.0, setpgrp=True)
            engines.append(w)
            b = chess.engine.SimpleEngine.popen_uci(black_cmd, timeout=30.0, setpgrp=True)
            engines.append(b)
        except Exception as exc:
            return {"idx": idx, "result": "*", "reason": f"spawn failed: {exc}",
                    "moves": 0, "elapsed": 0.0, "pgn": "",
                    "white": job["white_name"], "black": job["black_name"]}

        for eng, opts in ((w, job.get("white_opts", {})), (b, job.get("black_opts", {}))):
            try:
                eng.configure({"Hash": 128})
            except Exception:
                pass
            for k, v in opts.items():
                try:
                    eng.configure({k: v})
                except Exception:
                    pass

        if movetime:
            limit = chess.engine.Limit(time=movetime / 1000.0)
        elif depth:
            limit = chess.engine.Limit(depth=depth)
        else:
            limit = chess.engine.Limit(nodes=nodes)

        moves: list[str] = []
        result = "*"
        reason = ""
        t0 = time.time()
        while not board.is_game_over(claim_draw=False):
            if board.ply() >= max_moves:
                reason = "maxmoves"
                val = sum(
                    (len(board.pieces(pt, chess.WHITE)) - len(board.pieces(pt, chess.BLACK))) * v
                    for pt, v in ((chess.PAWN, 1), (chess.KNIGHT, 3), (chess.BISHOP, 3),
                                  (chess.ROOK, 5), (chess.QUEEN, 9))
                )
                result = "1-0" if val > 0 else "0-1" if val < 0 else "1/2-1/2"
                break
            eng = w if board.turn == chess.WHITE else b
            try:
                info = eng.play(board, limit)
                move = info.move
            except Exception as exc:
                reason = f"engine error: {exc}"
                result = "0-1" if board.turn == chess.WHITE else "1-0"
                break
            if move is None or move not in board.legal_moves:
                reason = "illegal move"
                result = "0-1" if board.turn == chess.WHITE else "1-0"
                break
            board.push(move)
            moves.append(move.uci())
            if board.is_fivefold_repetition() or board.is_seventyfive_moves():
                break

        if result == "*":
            if board.is_checkmate():
                result = "0-1" if board.turn == chess.WHITE else "1-0"
                reason = reason or "checkmate"
            elif board.is_game_over():
                result = "1/2-1/2"
                reason = reason or "draw"
            else:
                result = "1/2-1/2"
                reason = reason or "stopped"
        elapsed = time.time() - t0

        pgn = chess.pgn.Game()
        pgn.setup(chess.Board(fen))
        pgn.headers["White"] = job["white_name"]
        pgn.headers["Black"] = job["black_name"]
        pgn.headers["Result"] = result
        node = pgn
        for mv in board.move_stack:
            node = node.add_variation(mv)
        return {"idx": idx, "result": result, "reason": reason, "moves": len(moves),
                "elapsed": elapsed, "pgn": str(pgn),
                "white": job["white_name"], "black": job["black_name"]}
    finally:
        for eng in engines:
            try:
                eng.quit()
            except Exception:
                try:
                    eng.kill()
                except Exception:
                    pass


def elo_diff(wins: int, draws: int, losses: int) -> float:
    n = wins + draws + losses
    if n == 0:
        return 0.0
    score = (wins + 0.5 * draws) / n
    if score <= 0.0:
        return -800.0
    if score >= 1.0:
        return 800.0
    return -400.0 * math.log10(1.0 / score - 1.0)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default="build/chesstacle")
    ap.add_argument("--engine-name", default="Chesstacle")
    ap.add_argument("--engine-args", default="", help="extra UCI options as k=v,k=v")
    ap.add_argument("--opponent", default="/usr/games/stockfish")
    ap.add_argument("--opponent-name", default="Stockfish")
    ap.add_argument("--engine-option", action="append", default=[],
                    help="UCI option for our engine, KEY=VALUE")
    ap.add_argument("--opponent-option", action="append", default=[],
                    help="UCI option for the opponent, KEY=VALUE")
    ap.add_argument("--games", type=int, default=20)
    ap.add_argument("--concurrency", type=int, default=8)
    ap.add_argument("--movetime", type=int, default=0)
    ap.add_argument("--depth", type=int, default=0)
    ap.add_argument("--nodes", type=int, default=0)
    ap.add_argument("--book", default="book/gm2001.bin")
    ap.add_argument("--openings", type=int, default=16)
    ap.add_argument("--book-plies", type=int, default=6)
    ap.add_argument("--max-moves", type=int, default=180)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--pgn-out", default="")
    ap.add_argument("--json-out", default="")
    args = ap.parse_args()

    if not (args.movetime or args.depth or args.nodes):
        args.movetime = 200

    opens = opening_positions(args.book, args.openings, args.book_plies, args.seed)
    w_cmd = [args.engine]
    b_cmd = [args.opponent]
    opp_opts = {}
    for item in args.opponent_option:
        if "=" in item:
            k, v = item.split("=", 1)
            opp_opts[k] = v
    eng_opts = {}
    for item in args.engine_option:
        if "=" in item:
            k, v = item.split("=", 1)
            eng_opts[k] = v

    jobs = []
    for i in range(args.games):
        fen = opens[i % len(opens)].fen()
        swap = (i // len(opens)) % 2 == 1
        if swap:
            white, black = b_cmd, w_cmd
            wn, bn = args.opponent_name, args.engine_name
        else:
            white, black = w_cmd, b_cmd
            wn, bn = args.engine_name, args.opponent_name
        jobs.append({
            "idx": i, "fen": fen, "white": white, "black": black,
            "white_name": wn, "black_name": bn,
            "white_opts": opp_opts if wn == args.opponent_name else eng_opts,
            "black_opts": opp_opts if bn == args.opponent_name else eng_opts,
            "movetime": args.movetime, "nodes": args.nodes, "depth": args.depth,
            "max_moves": args.max_moves, "seed": args.seed,
        })

    wins = draws = losses = 0
    pgns = []
    t0 = time.time()
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.concurrency) as pool:
        futures = [pool.submit(play_one, j) for j in jobs]
        for fut in concurrent.futures.as_completed(futures):
            r = fut.result()
            pgns.append(r)
            if r["white"] == args.engine_name:
                res = r["result"]
                if res == "1-0":
                    wins += 1
                elif res == "0-1":
                    losses += 1
                else:
                    draws += 1
            else:
                res = r["result"]
                if res == "1-0":
                    losses += 1
                elif res == "0-1":
                    wins += 1
                else:
                    draws += 1
            done = len(pgns)
            print(
                f"[{done}/{args.games}] {r['white']} vs {r['black']}: {r['result']}"
                f" ({r['moves']} plies, {r['elapsed']:.1f}s) reason={r['reason']}"
                f"  W{wins}/D{draws}/L{losses}",
                flush=True,
            )

    total = wins + draws + losses
    ed = elo_diff(wins, draws, losses)
    print(f"\nRESULT {args.engine_name} vs {args.opponent_name}"
          f"  +{wins} ={draws} -{losses}   score {(wins + 0.5*draws)/max(1,total):.3f}"
          f"  Elo {ed:+.0f}   ({time.time()-t0:.0f}s)")

    if args.pgn_out:
        with open(args.pgn_out, "w") as f:
            for r in sorted(pgns, key=lambda x: x["idx"]):
                f.write(r["pgn"] + "\n\n")
    if args.json_out:
        summary = {"wins": wins, "draws": draws, "losses": losses, "elo": ed,
                   "games": args.games, "movetime": args.movetime, "depth": args.depth,
                   "opponent": args.opponent_name, "engine": args.engine_name}
        json.dump(summary, open(args.json_out, "w"), indent=1)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
