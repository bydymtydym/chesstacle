#!/usr/bin/env python3
"""Compare engine perft divide against python-chess for a FEN/depth."""
import subprocess, sys, chess

fen = sys.argv[1]
depth = int(sys.argv[2])
engine = sys.argv[3] if len(sys.argv) > 3 else "build/perft"

out = subprocess.run([engine, "-divide", fen, str(depth)], capture_output=True, text=True)
if out.returncode != 0:
    print(out.stdout, out.stderr); sys.exit(2)
mine = {}
for line in out.stdout.splitlines():
    parts = line.split()
    if len(parts) == 2 and parts[0] != "total":
        mine[parts[0]] = int(parts[1])
total_mine = int([l for l in out.stdout.splitlines() if l.startswith("total")][0].split()[1])

board = chess.Board(fen)
theirs = {}
for m in board.legal_moves:
    board.push(m)
    if depth == 1:
        cnt = 1
    else:
        cnt = 0
        for m2 in board.legal_moves:
            board.push(m2)
            if depth == 2:
                cnt += 1
            else:
                cnt += board.legal_moves.count()
            board.pop()
    board.pop()
    theirs[m.uci()] = cnt
total_theirs = sum(theirs.values())

print(f"mine total   {total_mine}")
print(f"theirs total {total_theirs}")
print(f"extra moves: {sorted(set(mine)-set(theirs))}")
print(f"missing:     {sorted(set(theirs)-set(mine))}")
diffs = [(m, mine.get(m), theirs.get(m)) for m in sorted(set(mine)|set(theirs)) if mine.get(m)!=theirs.get(m)]
for m, a, b in diffs[:40]:
    print(f"  {m}: mine={a} theirs={b}")
print(f"{len(diffs)} differing moves")
