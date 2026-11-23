#!/usr/bin/env python3
"""Emit Polyglot's 781-entry random array as a C++ include (data table)."""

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

.polyglot as pg

arr = pg.POLYGLOT_RANDOM_ARRAY
assert len(arr) == 781
with open("src/polyglot_keys.inc", "w") as f:
    f.write("// Polyglot random array (781 x uint64), generated from python-chess data.\n")
    f.write("// Polyglot (c) Fabien Letouzey, GPL. Data table only.\n")
    for i in range(0, 781, 4):
        vals = ", ".join(f"0x{v:016X}ULL" for v in arr[i:i+4])
        f.write("    " + vals + ",\n")
print("wrote src/polyglot_keys.inc", len(arr))
