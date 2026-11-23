"""Re-exec the calling script under the project virtualenv when needed."""
from __future__ import annotations

import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VENV_PY = os.path.join(ROOT, ".venv", "bin", "python")


def ensure(script: str | None = None) -> None:
    """Re-exec `script` (default: the caller's __file__) with .venv/bin/python."""
    target = os.path.abspath(script or sys.argv[0])
    in_venv = os.path.realpath(sys.prefix) == os.path.realpath(os.path.join(ROOT, ".venv"))
    if os.path.exists(VENV_PY) and not in_venv:
        os.execv(VENV_PY, [VENV_PY, target, *sys.argv[1:]])
    sys.exit(
        "python-chess is not installed for this interpreter.\n"
        "Run ./run.sh, or: python3 -m venv .venv && .venv/bin/pip install -r requirements.txt"
    )


def ensure_project_python(script: str | None = None) -> None:  # backwards name
    ensure(script)
