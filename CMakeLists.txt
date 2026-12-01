# ESP-IDF v4.4.7 build with the Arduino 2.0.17 core as a component (tools/idf_setup.sh, then
# tools/idf_flash.sh).
cmake_minimum_required(VERSION 3.16)
if(DEFINED ENV{ORIEL_COMPONENTS})
  set(ORIEL_COMPONENTS $ENV{ORIEL_COMPONENTS})
else()
  set(ORIEL_COMPONENTS $ENV{HOME}/esp/oriel-components)
endif()
set(EXTRA_COMPONENT_DIRS ${ORIEL_COMPONENTS} ${CMAKE_CURRENT_LIST_DIR}/lib/CydAudio)
# Only what the firmware uses (the Arduino core pulls in the rest it needs).
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(oriel)
# Third-party components: their own warnings (Arduino core, LovyanGFX, littlefs) are not ours
# to fix, and they buried the firmware's warnings in the build log.
foreach(component arduino-esp32 LovyanGFX esp_littlefs)
  idf_component_get_property(library ${component} COMPONENT_LIB)
  target_compile_options(${library} PRIVATE -w)
endforeach()
