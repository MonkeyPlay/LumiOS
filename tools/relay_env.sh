# Sourced by chat.sh and wifi.sh: PY is the relay's own Python, set up on first use.
export PYTHONDONTWRITEBYTECODE=1
PY=relay/.venv/bin/python
if ! "$PY" -c 'import anthropic, serial' 2>/dev/null; then
    echo "Setting up the relay's Python packages (once)..."
    "$(ls "$HOME"/.espressif/python_env/idf5.5_py*_env/bin/python3 | head -1)" -m venv relay/.venv
    "$PY" -m pip install -q -r relay/requirements.txt
fi
