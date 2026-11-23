#!/usr/bin/env bash
# Launch the Chesstacle terminal UI with the project's Python environment.
set -euo pipefail
cd "$(dirname "$0")"

if [[ ! -x .venv/bin/python ]]; then
    echo "Creating virtualenv and installing dependencies…"
    python3 -m venv .venv
    .venv/bin/pip install --quiet --upgrade pip
    .venv/bin/pip install --quiet -r requirements.txt
fi

if [[ ! -x build/chesstacle ]]; then
    echo "Building the engine…"
    make -j"$(nproc)"
fi

exec .venv/bin/python ui/app.py "$@"
