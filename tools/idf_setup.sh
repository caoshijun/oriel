#!/bin/bash
# One-time setup for the ESP-IDF build: ESP-IDF v4.4.7 (the IDF the Arduino 2.0.17 core is built
# on) and the components the firmware uses, at the versions the earlier PlatformIO build used.
#   ESP-IDF        -> $IDF_PATH (default ~/esp/esp-idf-v4.4.7), with its xtensa toolchain
#   components     -> $ORIEL_COMPONENTS (default ~/esp/oriel-components), outside the project
# Run it again after changing a version below; it skips what is already there.
set -e
cd "$(dirname "$0")/.."
IDF_PATH="${IDF_PATH:-$HOME/esp/esp-idf-v4.4.7}"
IDF_VERSION=v4.4.7
COMPONENTS="${ORIEL_COMPONENTS:-$HOME/esp/oriel-components}"
if [ ! -f "$IDF_PATH/tools/idf.py" ]; then
  echo "== Cloning ESP-IDF $IDF_VERSION into $IDF_PATH =="
  mkdir -p "$(dirname "$IDF_PATH")"
  git clone -q --depth 1 -b "$IDF_VERSION" https://github.com/espressif/esp-idf.git "$IDF_PATH"
  git -C "$IDF_PATH" submodule update -q --init --recursive --depth 1 --jobs 8
fi
# ESP-IDF 4.4 runs on Python 3.8-3.11 (Homebrew's default is newer). tools/idf_python.sh
# finds one, installing Homebrew's python@3.11 if needed, and puts it first as "python".
. tools/idf_python.sh
if [ -z "$SKIP_IDF_INSTALL" ]; then
  echo "== Installing the ESP32 toolchain (Python $PY_VERSION) =="
  export IDF_PATH
  python "$IDF_PATH/tools/idf_tools.py" install --targets esp32
  # On macOS ESP-IDF 4.4 lists CMake and Ninja as optional: install them too.
  python "$IDF_PATH/tools/idf_tools.py" install cmake ninja
  # The Python environment, made with venv: install.sh would pip-install virtualenv into
  # Homebrew's Python, which refuses (PEP 668). Same place and name, so export.sh finds it.
  ENV_DIR="${IDF_TOOLS_PATH:-$HOME/.espressif}/python_env/idf4.4_py${PY_VERSION}_env"
  if [ ! -x "$ENV_DIR/bin/python" ]; then
    echo "== Python environment $ENV_DIR =="
    python -m venv "$ENV_DIR"
  fi
  "$ENV_DIR/bin/python" -m pip install -q --upgrade pip "setuptools<70"
  "$ENV_DIR/bin/python" -m pip install -q -r "$IDF_PATH/requirements.txt" \
    --extra-index-url https://dl.espressif.com/pypi
  "$ENV_DIR/bin/python" "$IDF_PATH/tools/check_python_dependencies.py" -r "$IDF_PATH/requirements.txt"
fi
fetch() {  # fetch <dir> <repo> <tag>
  local dir="$COMPONENTS/$1"
  if [ -d "$dir/.git" ] && [ "$(git -C "$dir" describe --tags --exact-match 2>/dev/null)" = "$3" ]; then return; fi
  rm -rf "$dir"
  echo "== $1 $3 =="
  git clone -q --depth 1 -b "$3" "$2" "$dir"
}
mkdir -p "$COMPONENTS"
fetch arduino-esp32 https://github.com/espressif/arduino-esp32.git 2.0.17
fetch esp_littlefs https://github.com/joltwallet/esp_littlefs.git v1.14.8
fetch LovyanGFX    https://github.com/lovyan03/LovyanGFX.git      1.2.7
fetch ArduinoJson  https://github.com/bblanchon/ArduinoJson.git   v6.21.5
git -C "$COMPONENTS/esp_littlefs" submodule update -q --init --depth 1
# LovyanGFX must see the Arduino core (it builds its Arduino code paths, like the firmware).
sed -i.bak 's|^# list(APPEND COMPONENT_REQUIRES arduino-esp32)|list(APPEND COMPONENT_REQUIRES arduino-esp32)|' \
  "$COMPONENTS/LovyanGFX/boards.cmake/esp-idf.cmake"
# With 512-byte FATFS sectors (sdkconfig.defaults) FatFs has no per-volume sector size field:
# the SD libraries read it for the card's total / used bytes.
sed -i.bak 's/(fsinfo->ssize)/(FF_MAX_SS)/' "$COMPONENTS/arduino-esp32/libraries/SD/src/SD.cpp" \
  "$COMPONENTS/arduino-esp32/libraries/SD_MMC/src/SD_MMC.cpp"
# Arduino 2.0.17 bug: sdcard_uninit() frees the card while its SPI lock is still held, and
# the lock's destructor then reads the freed card (crash at boot when no card is inserted).
# The lock gets its own scope. Safe to run again.
sed -i.bak '/^uint8_t sdcard_uninit/,/^}/{s/^    AcquireSPI lock(card);$/    { AcquireSPI lock(card);/;s/^    sdTransaction(pdrv, GO_IDLE_STATE, 0, NULL);$/    sdTransaction(pdrv, GO_IDLE_STATE, 0, NULL); }/;}' \
  "$COMPONENTS/arduino-esp32/libraries/SD/src/sd_diskio.cpp"
# The precompiled Arduino libraries (tools/sdk, ~900 MB) are only for Arduino-only builds.
rm -rf "$COMPONENTS/arduino-esp32/tools/sdk"
echo "== Ready. Build and flash with: tools/idf_flash.sh cyd_ili9341 (or cyd_st7789) =="
