#!/bin/bash
# ESP-IDF build of Oriel (ESP-IDF v4.4.7 + Arduino 2.0.17 as a component): build, check the
# size, flash, then capture the boot log. First run tools/idf_setup.sh once.
# Usage: tools/idf_flash.sh [cyd_ili9341|cyd_st7789|e32r28t_ili9341|e32r28t_st7789] [build]
#        ("build": build only)
cd "$(dirname "$0")/.." || exit 1
BOARD="${1:-cyd_ili9341}"
case "$BOARD" in cyd_ili9341|cyd_st7789|e32r28t_ili9341|e32r28t_st7789) ;; *) echo "Unknown board: $BOARD"; exit 2;; esac
export IDF_PATH="${IDF_PATH:-$HOME/esp/esp-idf-v4.4.7}"
[ -f "$IDF_PATH/export.sh" ] || { echo "== ESP-IDF not found at $IDF_PATH: run tools/idf_setup.sh =="; exit 1; }
# shellcheck disable=SC1091
. tools/idf_python.sh || exit 1
. "$IDF_PATH/export.sh" > /dev/null || { echo "== ESP-IDF environment failed; run tools/idf_setup.sh =="; exit 1; }
B="idf/build-$BOARD"
IDF=(idf.py -B "$B" -DSDKCONFIG="$PWD/$B/sdkconfig" -DORIEL_BOARD="$BOARD")
# sdkconfig.defaults only seeds a new sdkconfig: start over when it changed.
if [ -f "$B/sdkconfig" ] && [ sdkconfig.defaults -nt "$B/sdkconfig" ]; then
  echo "== sdkconfig.defaults changed: regenerating $B/sdkconfig =="
  rm -f "$B/sdkconfig"
fi
echo "== Building $BOARD with ESP-IDF (log: build.log) =="
"${IDF[@]}" build 2>&1 | tee build.log
status=${PIPESTATUS[0]}
if [ "$status" -ne 0 ]; then echo "== FAILED ($status); see build.log =="; exit "$status"; fi
python "$IDF_PATH/tools/idf_size.py" "$B/oriel.map" 2>/dev/null | head -9 | tee -a build.log
[ "$2" = "build" ] && exit 0
# The board's CH340 port (override: PORT=/dev/cu.xxx tools/idf_flash.sh ...).
PORT="${PORT:-/dev/cu.wchusbserial2120}"
if [ ! -e "$PORT" ]; then
  echo "== $PORT not found. Serial ports now: $(ls /dev/cu.usbserial* /dev/cu.wchusbserial* 2>/dev/null | tr '\n' ' ')=="
  echo "== Plug the board in, or run with PORT=/dev/cu.<name> =="
  exit 4
fi
export PORT
# Another program holding the port (a serial monitor left open) makes esptool fail with
# "Resource busy": name it instead.
BUSY=$(lsof -n "$PORT" 2>/dev/null | awk 'NR>1 {print $1" (pid "$2")"}' | sort -u)
if [ -n "$BUSY" ]; then
  echo "== $PORT is in use by: $BUSY =="
  echo "== Close that program (or: kill <pid>) and run again =="
  exit 5
fi
echo "== Flashing $BOARD on $PORT (settings in NVS and the file system are kept) =="
# Highest rate the CH340 takes (2 Mbit/s); a board or cable that cannot keep up is
# flashed again at 921600 (override: BAUD=460800 tools/idf_flash.sh ...).
BAUD="${BAUD:-2000000}"
"${IDF[@]}" -p "$PORT" -b "$BAUD" flash 2>&1 | tee -a build.log
status=${PIPESTATUS[0]}
if [ "$status" -ne 0 ] && [ "$BAUD" -gt 921600 ]; then
  echo "== Flashing at $BAUD failed: trying 921600 =="
  "${IDF[@]}" -p "$PORT" -b 921600 flash 2>&1 | tee -a build.log
  status=${PIPESTATUS[0]}
fi
if [ "$status" -ne 0 ]; then echo "== FAILED ($status); see build.log =="; exit "$status"; fi
echo "== Capturing boot log (boot.log, 120 s) =="
PY="$(command -v python)" exec ./tools/monitor.sh
