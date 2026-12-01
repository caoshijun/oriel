# The firmware sources are in src/.
file(GLOB ORIEL_SOURCES ${CMAKE_CURRENT_LIST_DIR}/../src/*.cpp)
idf_component_register(
  SRCS ${ORIEL_SOURCES}
  INCLUDE_DIRS ../src
  REQUIRES arduino-esp32 LovyanGFX ArduinoJson CydAudio esp_littlefs
           # The Arduino core compiles all its libraries; these are what HTTPUpdate needs.
           esp_https_ota esp_http_client
  # The CA bundle under its own name: mbedtls already embeds a file called x509_crt_bundle.
  EMBED_FILES ${CMAKE_BINARY_DIR}/oriel_crt_bundle)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
  configure_file(${CMAKE_CURRENT_LIST_DIR}/../certs/x509_crt_bundle ${CMAKE_BINARY_DIR}/oriel_crt_bundle COPYONLY)
endif()
# Board and screen: idf.py -DORIEL_BOARD=<board>_<screen>, one of cyd_ili9341, cyd_st7789,
# e32r28t_ili9341, e32r28t_st7789 (tools/idf_flash.sh passes it).
set(ORIEL_BOARD "cyd_ili9341" CACHE STRING "cyd_ili9341, cyd_st7789, e32r28t_ili9341 or e32r28t_st7789")
if(NOT ORIEL_BOARD MATCHES "^(cyd|e32r28t)_(ili9341|st7789)$")
  message(FATAL_ERROR "Unknown ORIEL_BOARD ${ORIEL_BOARD}")
endif()
if(ORIEL_BOARD MATCHES "^e32r28t_")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE ORIEL_BOARD_E32R28T=1)
endif()
if(ORIEL_BOARD MATCHES "_st7789$")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE ORIEL_PANEL_ST7789=1)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE ORIEL_IDF=1 ARDUINO_ESP32_DEV=1)
# main.cpp is one large translation unit: with the literal pools gathered apart from the code,
# functions ended up more than 256 KB from their constants ("l32r: literal target out of
# range"). Each function keeps its literals next to it instead.
target_compile_options(${COMPONENT_LIB} PRIVATE -mtext-section-literals)
# ESP-IDF turns -Wall warnings into errors; keep them warnings.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error=all -Wno-error=extra -Wno-unused-variable
  -Wno-unused-function -Wno-error=misleading-indentation -Wno-format-truncation
  -Wno-error=maybe-uninitialized -Wno-error=unused-but-set-variable -Wno-error=deprecated-declarations
  -Wno-error=class-memaccess -Wno-error=stringop-truncation -Wno-error=parentheses -Wno-error=switch
  -Wno-error=sign-compare -Wno-error=narrowing -Wno-error=reorder -Wno-error=return-type
  -Wno-error=address -Wno-error=char-subscripts -Wno-error=format)
