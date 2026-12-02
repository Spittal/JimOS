# JimOS images for the OP-1's processor. EMULATOR ONLY until the emulator gate
# exists (SAFETY.md S5): no tool in this repository writes an image to a device.
# panel.c and twi.c are the guarded drivers of SAFETY.md S8 and S4.
add_library(jim_platform_op1 OBJECT src/mem.c src/crt0.S src/clocks.c src/op1_display.c src/usb.c src/restart.c src/codec.c src/ramrun.c src/cache.c panel.c twi.c)
target_include_directories(jim_platform_op1 PUBLIC include)

add_library(jim_op1_screen OBJECT src/screen_text.c)
target_include_directories(jim_op1_screen PRIVATE include)
target_link_libraries(jim_op1_screen PRIVATE jim_gfx)

# jim_op1_image(name source... [LIBS lib...]): an image linked with the platform and
# converted to name.ldr by tools/mkldr.py. To hardware only through mkpkg.py and
# scripts/emu-gate.sh (SAFETY.md S2, S5).
function(jim_op1_image name)
    cmake_parse_arguments(IMG "" "" "SOURCES;LIBS" ${ARGN})
    add_executable(${name} ${IMG_SOURCES} $<TARGET_OBJECTS:jim_platform_op1> $<TARGET_OBJECTS:jim_op1_screen>)
    target_include_directories(${name} PRIVATE include src)
    target_link_libraries(${name} PRIVATE ${IMG_LIBS} jim_gfx gcc)
    target_link_options(${name} PRIVATE -T ${CMAKE_CURRENT_SOURCE_DIR}/op1.ld -Wl,--no-warn-rwx-segments)
    set_target_properties(${name} PROPERTIES SUFFIX ".elf" LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/op1.ld)
    add_custom_command(TARGET ${name} POST_BUILD
        COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkldr.py build
                $<TARGET_FILE:${name}> ${CMAKE_CURRENT_BINARY_DIR}/${name}.ldr
        VERBATIM)
endfunction()

# jimos-emu-hello (E14): boots, draws, and renders the sub engine.
jim_op1_image(jimos-emu-hello SOURCES src/hello.c LIBS jim_engine_sub jim_runtime jim_scenarios)

# jimos-os: the JimOS core (core/os) behind the OP-1's jim/hal.h (src/hal_op1.c): the simulator's shell on the unit.
jim_op1_image(jimos-os SOURCES src/os_main.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c
              LIBS jim_os jim_engine_sub jim_engine_tape jim_engine_drive jim_engine_eq)

# jimos-os-hangtest (E45, E95): jimos-os that hangs after start-up: the watchdog's NMI must restart it into the
# installed image. A release check. Never installed.
jim_op1_image(jimos-os-hangtest SOURCES src/os_main.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S
              src/audio_op1.c LIBS jim_os jim_engine_sub jim_engine_tape jim_engine_drive jim_engine_eq)
target_compile_definitions(jimos-os-hangtest PRIVATE JIM_TEST_HANG=1)

# jimos-os-nmitest (E95): jimos-os that stops feeding the watchdog; its first three NMIs are counted (logged), the fourth
# restarts the unit through the cache-off path. A release check (docs/experiments E95). Never installed.
jim_op1_image(jimos-os-nmitest SOURCES src/os_main.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S
              src/audio_op1.c LIBS jim_os jim_engine_sub jim_engine_tape jim_engine_drive jim_engine_eq)
target_compile_definitions(jimos-os-nmitest PRIVATE JIM_TEST_NMI=1)

# jimos-os-crashtest (E69): jimos-os that makes a misaligned read 5 s after start, to test the crash report. Never
# installed.
jim_op1_image(jimos-os-crashtest SOURCES src/os_main.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c LIBS jim_os jim_engine_sub jim_engine_tape jim_engine_drive jim_engine_eq)
target_compile_definitions(jimos-os-crashtest PRIVATE JIM_TEST_CRASH=1)
# jimos-os-stalltest (E69): masks the audio interrupt 5 s after start, to test the "audio stopped" report.
jim_op1_image(jimos-os-stalltest SOURCES src/os_main.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c LIBS jim_os jim_engine_sub jim_engine_tape jim_engine_drive jim_engine_eq)
target_compile_definitions(jimos-os-stalltest PRIVATE JIM_TEST_CRASH=2)

# jimos-os-pinwatch (E73): built only with -DJIM_BUILD_PINWATCH=ON since its job (finding the power switch) is done
# and L1 code is full (E86).
if(JIM_BUILD_PINWATCH)
# jimos-os-pinwatch (E73): jimos-os that turns on the GPIO inputs' buffers and logs their levels, to find the power
    # switch (SAFETY.md S8, the owner's approval, 2026-12-01). Gated with --diagnostic-inputs: run from RAM, never released.
    add_library(jim_platform_op1_pinwatch OBJECT src/mem.c src/crt0.S src/clocks.c src/op1_display.c src/usb.c src/restart.c src/codec.c
                src/ramrun.c src/cache.c panel.c twi.c)
    target_include_directories(jim_platform_op1_pinwatch PUBLIC include)
    target_compile_definitions(jim_platform_op1_pinwatch PRIVATE JIM_DIAG_INPUTS=1)
    add_executable(jimos-os-pinwatch src/os_main.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c
                   src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c
                   $<TARGET_OBJECTS:jim_platform_op1_pinwatch> $<TARGET_OBJECTS:jim_op1_screen>)
    target_include_directories(jimos-os-pinwatch PRIVATE include src)
    target_compile_definitions(jimos-os-pinwatch PRIVATE JIM_DIAG_INPUTS=1)
    target_link_libraries(jimos-os-pinwatch PRIVATE jim_os jim_engine_sub jim_engine_tape jim_engine_drive jim_engine_eq jim_gfx gcc)
    target_link_options(jimos-os-pinwatch PRIVATE -T ${CMAKE_CURRENT_SOURCE_DIR}/op1.ld -Wl,--no-warn-rwx-segments)
    set_target_properties(jimos-os-pinwatch PROPERTIES SUFFIX ".elf" LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/op1.ld)
    add_custom_command(TARGET jimos-os-pinwatch POST_BUILD
        COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkldr.py build
                $<TARGET_FILE:jimos-os-pinwatch> ${CMAKE_CURRENT_BINARY_DIR}/jimos-os-pinwatch.ldr
        VERBATIM)
endif()

# jimos-os-slavetest (E50): the codec as slave, the SPORT driving the clocks, outputs on at -24 dB, c4 held.
jim_op1_image(jimos-os-slavetest SOURCES src/os_main.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S
              src/audio_op1.c LIBS jim_os jim_engine_sub jim_engine_tape jim_engine_drive jim_engine_eq)
target_compile_definitions(jimos-os-slavetest PRIVATE JIM_AUDIO_SLAVE_TEST=1)

# Diagnostic images (docs/first-flash.md): each shows what one part of the hardware did.
# jimos-diag-panel (E20): the panel probes' answers, for an owner-confirmed variant A unit.
jim_op1_image(jimos-diag-panel SOURCES src/diag_panel.c)
# jimos-diag-slow (E28): the same in slow motion, 8 s more at every pause: which step changes the screen?
jim_op1_image(jimos-diag-slow SOURCES src/diag_panel.c)
target_compile_definitions(jimos-diag-slow PRIVATE JIM_DIAG_SLOW_MS=8000)
# jimos-diag-codec (E29): the codec's answer, told by when the panel lights (10 s, 30 s, or never).
jim_op1_image(jimos-diag-codec SOURCES src/diag_panel.c)
target_compile_definitions(jimos-diag-codec PRIVATE JIM_DIAG_CODEC_SIGNAL=1)
# jimos-diag-usb (E30): the same, then everything it found as USB string descriptors.
jim_op1_image(jimos-diag-usb SOURCES src/diag_panel.c)
target_compile_definitions(jimos-diag-usb PRIVATE JIM_DIAG_USB=1)
# jimos-diag-ruler (E31): the same, drawing a ruler over the whole video frame: which part does the panel show?
jim_op1_image(jimos-diag-ruler SOURCES src/diag_panel.c)
target_compile_definitions(jimos-diag-ruler PRIVATE JIM_DIAG_USB=1 JIM_DIAG_RULER=1)

# L1 instruction memory is full (M4.2: 47.3 of 48 KB at -O3). The code off the audio and drawing paths is compiled
# for size: start-up (clocks, the panel's script, the codec's set-up), USB, the I2C driver and what it polls every
# few ms, the crash handler and the log. audio_op1.c (the audio interrupt), hal_op1.c (drawing in tiles) and
# op1_display.c (the video) keep -O3.
set_source_files_properties(
    src/clocks.c src/usb.c src/restart.c src/codec.c src/ramrun.c panel.c twi.c
    src/os_main.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c
    src/leds.c src/crash.c src/screen_text.c src/mem.c
    PROPERTIES COMPILE_OPTIONS -Os)
