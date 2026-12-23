#!/bin/bash
# Let Pip answer over the USB cable (developer build).
#   tools/chat.sh PORT              practice mode: canned answers, nothing leaves the Mac
#   tools/chat.sh PORT --claude     real answers from Claude
#   tools/chat.sh PORT --deepseek   real answers from DeepSeek
# With real answers, the words Pip hears are sent to that service as text.
# Store a key once in the Mac's keychain. It asks for the key without showing it:
#   security add-generic-password -a lumios -s lumios-claude -w      (or lumios-deepseek)
# LUMIOS_MODEL picks another model.
set -e
cd "$(dirname "$0")/.."
export PYTHONDONTWRITEBYTECODE=1
PY=relay/.venv/bin/python
if ! "$PY" -c 'import anthropic, serial' 2>/dev/null; then
    echo "Setting up the relay's Python packages (once)..."
    "$(ls "$HOME"/.espressif/python_env/idf5.5_py*_env/bin/python3 | head -1)" -m venv relay/.venv
    "$PY" -m pip install -q -r relay/requirements.txt
fi
case " $* " in
    *" --claude "*) SERVICE=lumios-claude ;;
    *" --deepseek "*) SERVICE=lumios-deepseek; export SSL_CERT_FILE=/etc/ssl/cert.pem ;;
esac
if [ -n "$SERVICE" ]; then
    LUMIOS_KEY="$(security find-generic-password -s "$SERVICE" -w 2>/dev/null)" || {
        echo "No key stored yet. Run this once, then paste the key when asked:"
        echo "  security add-generic-password -a lumios -s $SERVICE -w"
        exit 1
    }
    export LUMIOS_KEY
fi
exec "$PY" relay/usb.py "$@"
