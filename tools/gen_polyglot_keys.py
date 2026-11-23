#!/usr/bin/env python3
"""Emit Polyglot's 781-entry random array as a C++ include (data table)."""
import chess.polyglot as pg

arr = pg.POLYGLOT_RANDOM_ARRAY
assert len(arr) == 781
with open("src/polyglot_keys.inc", "w") as f:
    f.write("// Polyglot random array (781 x uint64), generated from python-chess data.\n")
    f.write("// Polyglot (c) Fabien Letouzey, GPL. Data table only.\n")
    for i in range(0, 781, 4):
        vals = ", ".join(f"0x{v:016X}ULL" for v in arr[i:i+4])
        f.write("    " + vals + ",\n")
print("wrote src/polyglot_keys.inc", len(arr))
