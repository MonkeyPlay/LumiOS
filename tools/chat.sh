#!/bin/bash
# Let Pip answer with DeepSeek over the USB cable (developer build).
#   tools/chat.sh PORT              practice mode: canned answers, nothing leaves the Mac
#   tools/chat.sh PORT --deepseek   real answers; the words Pip hears go to DeepSeek as text
# Store the DeepSeek key once in the Mac's keychain. It asks for the key without showing it:
#   security add-generic-password -a lumios -s lumios-deepseek -w
set -e
cd "$(dirname "$0")/.."
PY="$(ls "$HOME"/.espressif/python_env/idf5.5_py*_env/bin/python3 | head -1)"
export SSL_CERT_FILE=/etc/ssl/cert.pem PYTHONDONTWRITEBYTECODE=1
case " $* " in *" --deepseek "*)
    if [ -z "$DEEPSEEK_API_KEY" ]; then
        DEEPSEEK_API_KEY="$(security find-generic-password -s lumios-deepseek -w 2>/dev/null)" || {
            echo "No DeepSeek key stored yet. Run this once, then paste the key when asked:"
            echo "  security add-generic-password -a lumios -s lumios-deepseek -w"
            exit 1
        }
        export DEEPSEEK_API_KEY
    fi ;;
esac
exec "$PY" relay/usb.py "$@"
