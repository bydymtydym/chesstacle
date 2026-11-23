#!/usr/bin/env python3
"""Endgame conversion gate: KQK, KRK and KP-vs-K must be won from random starts."""
from __future__ import annotations

import os
import random
import sys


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



sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ui"))
from engine import Engine  # noqa: E402


def random_kqk(rng):
    squares = rng.sample(range(64), 3)
    board = chess.Board(None)
    board.set_piece_at(squares[0], chess.Piece(chess.KING, chess.WHITE))
    board.set_piece_at(squares[1], chess.Piece(chess.QUEEN, chess.WHITE))
    board.set_piece_at(squares[2], chess.Piece(chess.KING, chess.BLACK))
    board.turn = chess.WHITE
    return board


def random_krk(rng):
    squares = rng.sample(range(64), 3)
    board = chess.Board(None)
    board.set_piece_at(squares[0], chess.Piece(chess.KING, chess.WHITE))
    board.set_piece_at(squares[1], chess.Piece(chess.ROOK, chess.WHITE))
    board.set_piece_at(squares[2], chess.Piece(chess.KING, chess.BLACK))
    board.turn = chess.WHITE
    return board


def random_kpk(rng, white_pawn=True):
    squares = rng.sample([s for s in range(64) if chess.square_rank(s) not in (0, 7)], 3)
    board = chess.Board(None)
    board.set_piece_at(squares[0], chess.Piece(chess.KING, chess.WHITE))
    board.set_piece_at(squares[1], chess.Piece(chess.PAWN, chess.WHITE))
    board.set_piece_at(squares[2], chess.Piece(chess.KING, chess.BLACK))
    board.turn = chess.WHITE
    return board


def play(engine, board, movetime, max_plies=160):
    board = board.copy()
    start_fen = board.fen()
    while not board.is_game_over(claim_draw=True) and board.ply() < max_plies:
        engine.new_game()
        engine.position([m.uci() for m in board.move_stack], start_fen=start_fen)
        engine.go(movetime=movetime)
        bm = engine.wait_bestmove(timeout=movetime / 1000 + 10)
        if not bm:
            break
        try:
            move = chess.Move.from_uci(bm)
        except ValueError:
            break
        if move not in board.legal_moves:
            break
        board.push(move)
        if board.is_game_over(claim_draw=True):
            break
        # Defender plays the move that maximises survival distance: use a
        # simple heuristic (keep king away from edges, stay near the pawn).
        best = None
        best_score = -1e9
        for m in board.legal_moves:
            board.push(m)
            king = board.king(board.turn)
            edge = min(chess.square_file(king), 7 - chess.square_file(king),
                       chess.square_rank(king), 7 - chess.square_rank(king))
            score = edge * 2 + board.ply()
            board.pop()
            if score > best_score:
                best_score, best = score, m
        board.push(best)
    return board


def main() -> int:
    rng = random.Random(int(sys.argv[1]) if len(sys.argv) > 1 else 5)
    eng = Engine("build/chesstacle", options={"Book": "false"})
    eng.start()
    results = {}
    for name, maker, n in (("KQK", random_kqk, 6), ("KRK", random_krk, 6), ("KPK", random_kpk, 8)):
        wins = 0
        for i in range(n):
            board = maker(rng)
            if board.is_game_over():
                continue
            final = play(eng, board, 120)
            won = final.is_checkmate() and final.turn == chess.BLACK
            if name == "KPK" and final.is_checkmate():
                won = True
            wins += bool(won)
            print(f"{name} #{i}: {'WIN' if won else 'no'}  plies={final.ply()}  result={final.result()}")
        results[name] = (wins, n)
    eng.stop()
    print("\nENDGAME SUMMARY:", ", ".join(f"{k} {v[0]}/{v[1]}" for k, v in results.items()))
    ok = results["KQK"][0] >= 5 and results["KRK"][0] >= 4 and results["KPK"][0] >= 5
    print("ENDGAME TEST:", "PASSED" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
