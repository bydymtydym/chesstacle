#!/usr/bin/env python3
"""Generate a verified tactical suite: random playout positions checked by Stockfish."""

def _ensure_project_python() -> None:
    """Re-exec under .venv when this interpreter lacks the project dependencies."""
    import os as _os
    import sys as _sys
    root = _os.path.dirname(_os.path.dirname(_os.path.abspath(__file__)))
    venv_py = _os.path.join(root, ".venv", "bin", "python")
    in_venv = _os.path.realpath(_sys.prefix) == _os.path.realpath(_os.path.join(root, ".venv"))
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

, chess.engine, random, sys, json

random.seed(7)
sf = chess.engine.SimpleEngine.popen_uci("/usr/games/stockfish")
sf.configure({"Threads": 4, "Hash": 256})

mates = []
tactics = []
tries = 0
while len(mates) < 24 and tries < 4000:
    tries += 1
    b = chess.Board()
    for _ in range(random.randint(10, 70)):
        moves = list(b.legal_moves)
        if not moves: break
        b.push(random.choice(moves))
    if b.is_game_over() or b.is_check(): continue
    info = sf.analyse(b, chess.engine.Limit(depth=14), multipv=1)
    if not info: continue
    score = info[0]["score"].pov(b.turn)
    if score.is_mate() and 1 <= abs(score.mate()) <= 3:
        mates.append({"fen": b.fen(), "mate": abs(score.mate())})
    elif not score.is_mate():
        cp = score.score()
        if cp is not None and abs(cp) > 150:
            info2 = sf.analyse(b, chess.engine.Limit(depth=16), multipv=2)
            if len(info2) >= 2:
                s1 = info2[0]["score"].pov(b.turn)
                s2 = info2[1]["score"].pov(b.turn)
                g1 = s1.score(mate_score=10000)
                g2 = s2.score(mate_score=10000)
                if g1 is not None and g2 is not None and g1 - g2 >= 150:
                    tactics.append({"fen": b.fen(), "best": info2[0]["pv"][0].uci(), "gap": g1-g2})

sf.quit()
print("mates", len(mates), "tactics", len(tactics), "tries", tries)
json.dump({"mates": mates[:24], "tactics": tactics[:30]}, open("tests/tactics.json","w"), indent=1)
