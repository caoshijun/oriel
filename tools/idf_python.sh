# Sourced by tools/idf_setup.sh and tools/idf_flash.sh: a Python ESP-IDF 4.4 supports
# (3.8-3.11), first in PATH as python / python3 through ~/esp/python-shim. Sets PY_VERSION.
pick_python() {
  local c
  for c in "$ORIEL_PYTHON" python3.11 python3.10 python3.9 /opt/homebrew/opt/python@3.11/bin/python3.11 \
           /usr/local/opt/python@3.11/bin/python3.11 python3; do
    [ -n "$c" ] || continue
    c="$(command -v "$c" 2>/dev/null)" || continue
    if "$c" -c 'import sys; sys.exit(0 if (3, 8) <= sys.version_info[:2] <= (3, 11) else 1)' 2>/dev/null; then
      echo "$c"; return 0
    fi
  done
  return 1
}
IDF_PY="$(pick_python)" || {
  if command -v brew >/dev/null; then
    echo "== ESP-IDF 4.4 needs Python 3.8-3.11: brew install python@3.11 ==" >&2
    brew install python@3.11 >&2 && IDF_PY="$(pick_python)"
  fi
}
[ -n "$IDF_PY" ] || { echo "== No Python 3.8-3.11 found (set ORIEL_PYTHON=/path/to/python3.11) ==" >&2; return 1 2>/dev/null || exit 1; }
mkdir -p "$HOME/esp/python-shim"
ln -sf "$IDF_PY" "$HOME/esp/python-shim/python"
ln -sf "$IDF_PY" "$HOME/esp/python-shim/python3"
export PATH="$HOME/esp/python-shim:$PATH"
PY_VERSION="$("$IDF_PY" -c 'import sys; print("%d.%d" % sys.version_info[:2])')"
