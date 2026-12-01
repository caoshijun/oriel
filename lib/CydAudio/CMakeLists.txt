# ESP-IDF component.
file(GLOB_RECURSE CYD_AUDIO_SOURCES ${CMAKE_CURRENT_LIST_DIR}/src/*.c ${CMAKE_CURRENT_LIST_DIR}/src/*.cpp)
idf_component_register(SRCS ${CYD_AUDIO_SOURCES} INCLUDE_DIRS src REQUIRES arduino-esp32)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error -Wno-unused-function -Wno-unused-variable
                       -Wno-maybe-uninitialized -Wno-implicit-fallthrough)
# The MP3 (libmad) and AAC (Helix) decoders run for every frame of audio: built for speed
# (-O2) rather than size like the rest of the firmware (CONFIG_COMPILER_OPTIMIZATION_SIZE).
file(GLOB_RECURSE CYD_AUDIO_DECODERS ${CMAKE_CURRENT_LIST_DIR}/src/libmad/*.c ${CMAKE_CURRENT_LIST_DIR}/src/libhelix-aac/*.c)
set_source_files_properties(${CYD_AUDIO_DECODERS} PROPERTIES COMPILE_OPTIONS "-O2")
