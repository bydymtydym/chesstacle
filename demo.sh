#!/usr/bin/env bash
# Launch the terminal UI in demo mode (engine vs engine).
set -euo pipefail
cd "$(dirname "$0")"
exec .venv/bin/python ui/app.py --demo eve --depth "${DEPTH:-8}" --delay "${DELAY:-0.5}" "$@"
