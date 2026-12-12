# JimOS images for the OP-1's processor. EMULATOR ONLY until the emulator gate
# exists (SAFETY.md S5): no tool in this repository writes an image to a device.
# panel.c and twi.c are the guarded drivers of SAFETY.md S8 and S4.
add_library(jim_platform_op1 OBJECT src/mem.c src/crt0.S src/isolate.c src/isolate_entry.S src/clocks.c src/op1_display.c src/usb.c src/restart.c src/codec.c src/ramrun.c src/cache.c panel.c twi.c)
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

# jimos-emu-hello (E14): boots, draws, and renders the gears engine (Sub's, until E154).
jim_op1_image(jimos-emu-hello SOURCES src/hello.c LIBS jim_engine_gears jim_runtime jim_scenarios)

# ADR 0018: no jimos-os image links a module (the owner, 2026-12-08: "ZERO built-in modules"). The core and the names
# module files may import (core/os/exports.def); the modules are files, the image's default set a payload (below).
set(JIM_OS_IMAGE_LIBS jim_os jim_exports)
# ADR 0019: the core's isolation ops on the unit (module files without privileges run isolated)
add_library(jim_op1_isolate_ops STATIC src/isolate_ops.c)
target_link_libraries(jim_op1_isolate_ops PUBLIC jim_os jim_exports)
target_include_directories(jim_op1_isolate_ops PRIVATE include)
list(APPEND JIM_OS_IMAGE_LIBS jim_op1_isolate_ops)

# ADR 0011: the storage, JimOS's filesystem on the NAND's blocks 132-4095, in every jimos-os image (SAFETY.md S3).
set(JIM_OS_NAND_SOURCES src/nand_read.c src/nand_write.c src/yaffs_format.c src/yaffs_fs.c src/store_nand.c
    src/store_usb.c src/disk.c src/disk_scsi.c src/disk_mode.c)

# jimos-os-empty (ADR 0018): jimos-os carrying no module files: it seeds nothing and starts with what the storage's
# modules folder holds (none on a fresh unit: "no modules installed"). Built first: mkjmod measures every module's stack
# against it (the same core as every jimos-os image). A normal image otherwise, to package and install as any.
jim_op1_image(jimos-os-empty SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES}
              LIBS ${JIM_OS_IMAGE_LIBS})

# ADR 0018: the default set (JIM_DEFAULT_MODULES, the root CMakeLists.txt), each a .jmod made by tools/mkjmod.py from
# its library (build/bfin-sim/jmod/<id>.jmod: `jimos module install` or `push` one), then one payload (tools/mkseed.py:
# jmod/seed.bin) that seed.S puts in every jimos-os image but jimos-os-empty, as data in SDRAM (op1.ld's
# .sdram_rodata): written into the storage's modules folder on the first start of a new set (core/os/src/modules.c).
set(JIM_OS_SEED_FILES)
foreach(m IN LISTS JIM_DEFAULT_MODULES)
    file(READ ${PROJECT_SOURCE_DIR}/modules/${m}/module.json m_json)
    string(JSON m_id GET "${m_json}" id)
    set(out ${CMAKE_BINARY_DIR}/jmod/${m_id}.jmod)
    add_custom_command(OUTPUT ${out}
        COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py build ${PROJECT_SOURCE_DIR}/modules/${m}
                --build ${CMAKE_BINARY_DIR} --image $<TARGET_FILE:jimos-os-empty> --out ${out}
        DEPENDS jimos-os-empty jim_engine_${m} ${PROJECT_SOURCE_DIR}/modules/${m}/module.json
                ${PROJECT_SOURCE_DIR}/tools/mkjmod.py ${PROJECT_SOURCE_DIR}/core/os/exports.def
                ${PROJECT_SOURCE_DIR}/tools/check_stack.py ${PROJECT_SOURCE_DIR}/tools/stack_calls.json
        VERBATIM)
    add_custom_target(jmod_${m} DEPENDS ${out})
    set(JIM_JMOD_${m} ${out} CACHE INTERNAL "the module file of ${m} (ADR 0018)")
    list(APPEND JIM_OS_SEED_FILES ${out})
endforeach()
set(JIM_OS_SEED ${CMAKE_BINARY_DIR}/jmod/seed.bin)
set(JIM_OS_SEED_ASM ${CMAKE_BINARY_DIR}/jmod/seed.S)
add_custom_command(OUTPUT ${JIM_OS_SEED} ${JIM_OS_SEED_ASM}
    COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkseed.py build ${JIM_OS_SEED} ${JIM_OS_SEED_FILES} --asm ${JIM_OS_SEED_ASM}
    DEPENDS ${JIM_OS_SEED_FILES} ${PROJECT_SOURCE_DIR}/tools/mkseed.py VERBATIM)
add_custom_target(jim_os_seed ALL DEPENDS ${JIM_OS_SEED} ${JIM_OS_SEED_ASM})
set_source_files_properties(${JIM_OS_SEED_ASM} PROPERTIES GENERATED TRUE OBJECT_DEPENDS ${JIM_OS_SEED})
add_library(jim_os_seed_payload OBJECT ${JIM_OS_SEED_ASM})
add_dependencies(jim_os_seed_payload jim_os_seed)
# Every jimos-os image below carries it (the test images too: jimos-os-load, without storage, runs from it), but
# jimos-os-isolatetest (E250): no payload, no storage.
set(JIM_OS_NAND_SOURCES_NO_PAYLOAD ${JIM_OS_NAND_SOURCES})
list(APPEND JIM_OS_NAND_SOURCES $<TARGET_OBJECTS:jim_os_seed_payload>)

# jimos-os: the JimOS core (core/os) behind the OP-1's jim/hal.h (src/hal_op1.c): the simulator's shell on the unit.
jim_op1_image(jimos-os SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES}
              LIBS ${JIM_OS_IMAGE_LIBS})

# jimos-os-hangtest (E45, E95): jimos-os that hangs after start-up: the watchdog's NMI must restart it into the
# installed image. A release check. Never installed.
jim_op1_image(jimos-os-hangtest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S
              src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-hangtest PRIVATE JIM_TEST_HANG=1)

# jimos-os-nmitest (E95): jimos-os that stops feeding the watchdog; its first three NMIs are counted (logged), the fourth
# restarts the unit through the cache-off path. A release check (docs/experiments E95). Never installed.
jim_op1_image(jimos-os-nmitest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S
              src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-nmitest PRIVATE JIM_TEST_NMI=1)

# jimos-os-crashtest (E69): jimos-os that makes a misaligned read 5 s after start, to test the crash report. Never
# installed.
jim_op1_image(jimos-os-crashtest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-crashtest PRIVATE JIM_TEST_CRASH=1)
# jimos-os-isolatetest (E220, ADR 0019): isolated calls measured on the unit, and bad modules (an MMR read, a write
# outside, an endless loop from the audio path and the main loop, CYCLES moved, a bus error) stopped while the rest
# plays on. Run from RAM only, never installed. E250: it carries no module files and never mounts the storage
# (JIM_DIAG_NO_STORE), so a run leaves the unit's files as they were (E237's runs seeded them); modules are pushed
# into it (`jimos module push`: isolated, or privileged if its manifest says so: the tape, the mixer and the kinds that need it).
jim_op1_image(jimos-os-isolatetest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c src/isolate_test.c ${JIM_OS_NAND_SOURCES_NO_PAYLOAD} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-isolatetest PRIVATE JIM_TEST_ISOLATE=1 JIM_DIAG_NO_STORE=1)
# jimos-os-nostore: jimos-os that never mounts the storage (no setup restored, no library): an installed image to come
# back to when something on the drive stops start-up, and from which a RAM run's crash record can be read.
jim_op1_image(jimos-os-nostore SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-nostore PRIVATE JIM_DIAG_NO_STORE=1)
# jimos-os-unmark (E383; SAFETY.md S3's one exception, the owner's): jimos-os-nostore that erases, once, the 41 blocks
# JimOS marked bad through E380's fault (their numbers are in the write driver). Run from RAM only, never installed.
jim_op1_image(jimos-os-unmark SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-unmark PRIVATE JIM_DIAG_NO_STORE=1 JIM_NAND_UNMARK_SET=1)
# jimos-os-standbytest: jimos-os whose power switch reads off from 10 s (standby with USB in), saying each second that
# its main loop runs: a hang in standby (2026-12-06) shows as a watchdog restart. Never installed.
jim_op1_image(jimos-os-standbytest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-standbytest PRIVATE JIM_TEST_STANDBY=1)
# jimos-os-idletest: jimos-os that idles between interrupts with a USB host there too (E203: measured over USB). Never
# installed.
jim_op1_image(jimos-os-idletest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-idletest PRIVATE JIM_TEST_IDLE_ALWAYS=1)
# jimos-os-idleab: jimos-os idling in even 2-minute windows only (on battery, as jimos-os), the gauge's count logged
# at each window: the current with and without idle in one stretch on battery (E207). Never installed.
jim_op1_image(jimos-os-idleab SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-idleab PRIVATE JIM_TEST_IDLE_AB=1)
# jimos-os-radiotest: jimos-os that powers up the FM receiver (an Si47xx at 0x11, E208-E210) with TE-BOOT's commands,
# scans the band by seeking and tunes the strongest station, logging each. Never installed.
jim_op1_image(jimos-os-radiotest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-radiotest PRIVATE JIM_TEST_RADIO=1)
# jimos-os-nodcache: jimos-os with the data cache off (E156's comparison; the layout the same). Never installed.
jim_op1_image(jimos-os-nodcache SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-nodcache PRIVATE JIM_DIAG_NO_DCACHE=1)
jim_op1_image(jimos-os-load-nodcache SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-load-nodcache PRIVATE JIM_DIAG_NO_STORE=1 JIM_DIAG_LOAD=1 JIM_DIAG_NO_DCACHE=1)
# jimos-os-load: jimos-os-nostore with the heaviest setup put at start (effects on every channel and the master, LFOs,
# the drum's arpeggiator holding): the audio's worst case, measured from RAM with notes from `jimos do` (docs/memory.md).
jim_op1_image(jimos-os-load SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-load PRIVATE JIM_DIAG_NO_STORE=1 JIM_DIAG_LOAD=1)
# jimos-os-synths (E398): jimos-os-nostore that plays every synth engine in turn, as the simulator's bench_instruments
# has it (at rest, one note, the chord of eight), each phase said in the log: the engines' cost on the unit, the same
# way every time (tools/synths_report.py reads it out). Run from RAM only.
jim_op1_image(jimos-os-synths SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-synths PRIVATE JIM_DIAG_NO_STORE=1 JIM_DIAG_SYNTHS=1)
set(JIM_SYNTHS_ONLY "" CACHE STRING "jimos-os-synths: one engine's id only (a quick run), or empty: all of them")
if(JIM_SYNTHS_ONLY)
  target_compile_definitions(jimos-os-synths PRIVATE JIM_DIAG_SYNTHS_ONLY="${JIM_SYNTHS_ONLY}")
endif()
# jimos-os-stalltest (E69): masks the audio interrupt 5 s after start, to test the "audio stopped" report.
jim_op1_image(jimos-os-stalltest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-stalltest PRIVATE JIM_TEST_CRASH=2)
# jimos-os-miditest (M7, E128): jimos-os that restarts into the installed image after 4 minutes, whatever happens:
# the first USB MIDI run on a unit with no one there to switch it off (if the host's MIDI driver kept the developer
# commands out, the restart request couldn't reach it). Run from RAM only.
jim_op1_image(jimos-os-miditest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-miditest PRIVATE JIM_TEST_RESTART_MS=240000)
# jimos-os-usbtest (the USB plan's step 2, E184): jimos-os whose audio stream to the computer carries a frame count,
# so a recording shows every frame lost or repeated (tools/usb_audio_check.py). Run from RAM only.
jim_op1_image(jimos-os-usbtest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-usbtest PRIVATE JIM_USB_AUDIO_TEST=1)

set(JIM_TEST_BURST_MODE 1 CACHE STRING "jimos-os-bursttest: 1 with E103's bus priority, 2 without (the A/B run)")
# jimos-os-bursttest (E103): jimos-os whose main loop hammers SDRAM with scattered core accesses: with the bus giving
# DMA priority, the panel's video must still never underrun. A release check. Never installed.
jim_op1_image(jimos-os-bursttest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c
              src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-bursttest PRIVATE JIM_TEST_BURST=${JIM_TEST_BURST_MODE})

# jimos-emu-nandread (M6 stage 4): the read-only NAND driver in op1emu, before a unit: booted from the emulated NAND
# (scripts/emu-e6.sh --boot-rom), the results on screen. Never installed.
jim_op1_image(jimos-emu-nandread SOURCES src/nand_emu.c src/nand_read.c)

# jimos-emu-nandwrite (E134): the NAND driver's suite in op1emu (scripts/emu-nand-write.sh): its refusals, its writes
# read back. Never run on a unit, never installed.
jim_op1_image(jimos-emu-nandwrite SOURCES src/nand_emu_write.c src/nand_read.c src/nand_write.c src/yaffs_format.c
              LIBS jim_engine_api)
target_compile_definitions(jimos-emu-nandwrite PRIVATE JIM_NAND_UNMARK_SET=2) # E383: the suite's own blocks

# jimos-os-nandread (M6 stage 4, E119): jimos-os that also logs the NAND's ID and the application area's blocks, and
# answers request 13 with raw pages of the storage area (tools/nand_dump.py: a copy before a first run). Run from RAM.
jim_op1_image(jimos-os-nandread SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c
              src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES}
              LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-nandread PRIVATE JIM_TEST_NAND=1)
# jimos-os-nanddma (E136): jimos-os that also reads 256 pages of the storage area both ways, by the core and by the
# NFC's page mode (DMA2), and logs whether bytes and ECC agree and the time each took ("nanddma:"). Read only. Run from
# RAM.
jim_op1_image(jimos-os-nanddma SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c
              src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c ${JIM_OS_NAND_SOURCES}
              LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-nanddma PRIVATE JIM_TEST_NAND_DMA=1)

# jimos-os-tapetest (E301; docs/plans/tape.md): jimos-os that also measures what the storage gives a tape kept on it:
# files of 64 to 256 KB written and read back through jim/hal.h's storage calls while the audio and the screen run,
# in a folder of its own ("tape6"), removed at the end. Run from RAM; never installed.
jim_op1_image(jimos-os-tapetest SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c
              src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c src/tapestore_test.c
              ${JIM_OS_NAND_SOURCES} LIBS ${JIM_OS_IMAGE_LIBS})
target_compile_definitions(jimos-os-tapetest PRIVATE JIM_TEST_TAPESTORE=1)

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
    src/os_main.c src/radio.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c
    src/leds.c src/crash.c src/screen_text.c
    PROPERTIES COMPILE_OPTIONS -Os)
# E375: memcpy and memset are on the drawing path and the audio path's: for speed, and never turned into calls to
# themselves (GCC's loop-pattern pass would).
set_source_files_properties(src/mem.c PROPERTIES COMPILE_OPTIONS "-O2;-fno-tree-loop-distribute-patterns")
