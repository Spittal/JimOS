# JimOS images for the OP-1's processor. An image reaches a unit only as a released package (tools/mkpkg.py), or run
# from RAM by `jimos run`, which checks it the same way (SAFETY.md S2, S5).
# panel.c and twi.c are the guarded drivers of SAFETY.md S8 and S4.
add_library(jim_platform_op1 OBJECT src/mem.c src/crt0.S src/isolate.c src/isolate_entry.S src/clocks.c src/op1_display.c src/usb.c src/restart.c src/codec.c src/ramrun.c src/cache.c panel.c twi.c)
target_include_directories(jim_platform_op1 PUBLIC include)

# jim_op1_image(name source... [LIBS lib...]): an image linked with the platform and
# converted to name.ldr by tools/mkldr.py. To hardware only through mkpkg.py or
# jimos run (SAFETY.md S2, S5).
function(jim_op1_image name)
    cmake_parse_arguments(IMG "" "" "SOURCES;LIBS" ${ARGN})
    add_executable(${name} ${IMG_SOURCES} $<TARGET_OBJECTS:jim_platform_op1>)
    target_include_directories(${name} PRIVATE include src)
    target_link_libraries(${name} PRIVATE ${IMG_LIBS} jim_gfx gcc)
    target_link_options(${name} PRIVATE -T ${CMAKE_CURRENT_SOURCE_DIR}/op1.ld -Wl,--no-warn-rwx-segments)
    set_target_properties(${name} PROPERTIES SUFFIX ".elf" LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/op1.ld)
    add_custom_command(TARGET ${name} POST_BUILD
        COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkldr.py build
                $<TARGET_FILE:${name}> ${CMAKE_CURRENT_BINARY_DIR}/${name}.ldr
        VERBATIM)
endfunction()

# ADR 0018: no jimos-os image links a module (the owner, 2026-12-08: "ZERO built-in modules"). The core and the names
# module files may import (core/os/exports.def); the modules are files, the image's bundled set a payload (below).
set(JIM_OS_IMAGE_LIBS jim_os jim_exports)
# ADR 0019: the core's isolation ops on the unit (module files without privileges run isolated)
add_library(jim_op1_isolate_ops STATIC src/isolate_ops.c)
target_link_libraries(jim_op1_isolate_ops PUBLIC jim_os jim_exports)
target_include_directories(jim_op1_isolate_ops PRIVATE include)
list(APPEND JIM_OS_IMAGE_LIBS jim_op1_isolate_ops)

# ADR 0011: the storage, JimOS's filesystem on the NAND's blocks 132-4095, in every jimos-os image (SAFETY.md S3).
set(JIM_OS_NAND_SOURCES src/nand_read.c src/nand_write.c src/yaffs_format.c src/yaffs_fs.c src/store_nand.c
    src/store_usb.c src/disk.c src/disk_scsi.c src/disk_mode.c)
# What every jimos-os image is built from, besides the platform and the storage.
set(JIM_OS_SOURCES src/os_main.c src/radio.c src/hal_op1.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c
    src/gauge.c src/accel.c src/rtc.c src/leds.c src/bulk.c src/crash.c src/crash_entry.S src/audio_op1.c)

# jim_os_image(name [NO_SEED | PAYLOAD lib] [SOURCES source...] [DEFINES definition...]): a jimos-os image: the core
# behind the OP-1's jim/hal.h, the storage, and the bundled modules' payload (below), or PAYLOAD's, or none (NO_SEED).
function(jim_os_image name)
    cmake_parse_arguments(OS "NO_SEED" "PAYLOAD" "SOURCES;DEFINES" ${ARGN})
    set(seed $<TARGET_OBJECTS:jim_os_seed_payload>)
    if(OS_PAYLOAD)
        set(seed $<TARGET_OBJECTS:${OS_PAYLOAD}>)
    endif()
    if(OS_NO_SEED)
        set(seed)
    endif()
    jim_op1_image(${name} SOURCES ${JIM_OS_SOURCES} ${OS_SOURCES} ${JIM_OS_NAND_SOURCES} ${seed} LIBS ${JIM_OS_IMAGE_LIBS})
    if(OS_DEFINES)
        target_compile_definitions(${name} PRIVATE ${OS_DEFINES})
    endif()
endfunction()

# jimos-os-empty (ADR 0018): jimos-os carrying no module files: it seeds nothing and starts with what the storage's
# modules folder holds (none on a fresh unit: "no modules installed"). Built first: mkjmod measures every module's stack
# against it (the same core as every jimos-os image). A normal image otherwise, to package and install as any.
jim_os_image(jimos-os-empty NO_SEED)

# ADR 0018: the bundled set (JIM_BUNDLED_MODULES, the root CMakeLists.txt), each a .jmod made by tools/mkjmod.py from
# its library (build/bfin-sim/jmod/<id>.jmod: `jimos module install` or `push` one), then one payload (tools/mkseed.py:
# jmod/jim_os_seed_payload.bin) that its .S puts in every jimos-os image but jimos-os-empty, as data in SDRAM (op1.ld's
# .sdram_rodata): written into the storage's modules folder on the first start of a new set (core/os/src/modules.c).
# jim_os_payload(name module...): the module files of the modules named (each made once) and their payload, an object
# library `name` that an image links in place of the bundled set's (jim_os_image's PAYLOAD).
function(jim_os_payload name)
    set(files)
    foreach(m IN LISTS ARGN)
        file(READ ${PROJECT_SOURCE_DIR}/modules/${m}/module.json m_json)
        string(JSON m_id GET "${m_json}" id)
        set(out ${CMAKE_BINARY_DIR}/jmod/${m_id}.jmod)
        if(NOT TARGET jmod_${m})
            add_custom_command(OUTPUT ${out}
                COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py build ${PROJECT_SOURCE_DIR}/modules/${m}
                        --build ${CMAKE_BINARY_DIR} --image $<TARGET_FILE:jimos-os-empty> --out ${out}
                DEPENDS jimos-os-empty jim_engine_${m} ${PROJECT_SOURCE_DIR}/modules/${m}/module.json
                        ${PROJECT_SOURCE_DIR}/tools/mkjmod.py ${PROJECT_SOURCE_DIR}/core/os/exports.def
                        ${PROJECT_SOURCE_DIR}/tools/check_stack.py ${PROJECT_SOURCE_DIR}/tools/stack_calls.json
                VERBATIM)
            add_custom_target(jmod_${m} DEPENDS ${out})
            set(JIM_JMOD_${m} ${out} CACHE INTERNAL "the module file of ${m} (ADR 0018)")
        endif()
        list(APPEND files ${out})
    endforeach()
    set(bin ${CMAKE_BINARY_DIR}/jmod/${name}.bin)
    set(asm ${CMAKE_BINARY_DIR}/jmod/${name}.S)
    add_custom_command(OUTPUT ${bin} ${asm}
        COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkseed.py build ${bin} ${files} --asm ${asm}
        DEPENDS ${files} ${PROJECT_SOURCE_DIR}/tools/mkseed.py VERBATIM)
    add_custom_target(${name}_files ALL DEPENDS ${bin} ${asm})
    set_source_files_properties(${asm} PROPERTIES GENERATED TRUE OBJECT_DEPENDS ${bin})
    add_library(${name} OBJECT ${asm})
    add_dependencies(${name} ${name}_files)
endfunction()
jim_os_payload(jim_os_seed_payload ${JIM_BUNDLED_MODULES})
# Every jimos-os image below carries it (the test images too: jimos-os-load, without storage, runs from it), but
# jimos-os-isolatetest (E250, NO_SEED): no payload, no storage.

# jimos-os: the JimOS core (core/os) behind the OP-1's jim/hal.h (src/hal_op1.c): the simulator's shell on the unit.
jim_os_image(jimos-os)
# jimos-os-nostore: jimos-os that never mounts the storage (no setup restored, no library): an installed image to come
# back to when something on the drive stops start-up, and from which a RAM run's crash record can be read.
jim_os_image(jimos-os-nostore DEFINES JIM_DIAG_NO_STORE=1)
# jimos-os-base: jimos-os carrying a bare minimum set, for testing modules one by one (the owner, 2026-12-12): the
# tempo, the synth expression, the tape, the mixer, the recorder, one synth (gears), one modulator (value, the owner,
# 2026-12-14) and status. No drum, no effect, no input. Its payload adds to the storage's modules folder, never removes: a unit given it holds only these once the
# folder's other files are removed (`jimos module remove ID --target device`). Never its own: a seeded file removed is
# never written back (ADR 0018, E419); `jimos module install modules/NAME --target device` puts one back.
jim_os_payload(jim_os_base_payload metronome playstyle tape mixer recorder gears value status)
jim_os_image(jimos-os-base PAYLOAD jim_os_base_payload)

# The safety nets (docs/first-flash.md): release checks, run from RAM, never installed.
# jimos-os-hangtest (E45, E95): hangs after start-up: the watchdog's NMI must restart it into the installed image.
jim_os_image(jimos-os-hangtest DEFINES JIM_TEST_HANG=1)
# jimos-os-nmitest (E95): stops feeding the watchdog; its first three NMIs are counted (logged), the fourth restarts
# the unit through the cache-off path.
jim_os_image(jimos-os-nmitest DEFINES JIM_TEST_NMI=1)
# jimos-os-crashtest (E69): makes a misaligned read 5 s after start, to test the crash report.
jim_os_image(jimos-os-crashtest DEFINES JIM_TEST_CRASH=1)
# jimos-os-stalltest (E69): masks the audio interrupt 5 s after start, to test the "audio stopped" report.
jim_os_image(jimos-os-stalltest DEFINES JIM_TEST_CRASH=2)
# jimos-os-bursttest (E103): its main loop hammers SDRAM with scattered core accesses: with the bus giving DMA
# priority, the panel's video must still never underrun.
jim_os_image(jimos-os-bursttest DEFINES JIM_TEST_BURST=1)

# Measuring and test images, run from RAM only, never installed.
# jimos-os-isolatetest (E220, ADR 0019): isolated calls measured on the unit, and bad modules (an MMR read, a write
# outside, an endless loop from the audio path and the main loop, CYCLES moved, a bus error) stopped while the rest
# plays on. E250: it carries no module files and never mounts the storage (JIM_DIAG_NO_STORE), so a run leaves the
# unit's files as they were (E237's runs seeded them); modules are pushed into it (`jimos module push`: isolated, or
# privileged if its manifest says so).
jim_os_image(jimos-os-isolatetest NO_SEED SOURCES src/isolate_test.c DEFINES JIM_TEST_ISOLATE=1 JIM_DIAG_NO_STORE=1)
# jimos-os-load: jimos-os-nostore with the heaviest setup put at start (effects on every channel and the master, LFOs,
# the drum's arpeggiator holding): the audio's worst case, measured with notes from `jimos do` (docs/memory.md).
jim_os_image(jimos-os-load DEFINES JIM_DIAG_NO_STORE=1 JIM_DIAG_LOAD=1)
# jimos-os-nandread (M6 stage 4, E119): jimos-os that also logs the NAND's ID and the application area's blocks, and
# answers request 13 with raw pages of the storage area (tools/nand_dump.py: a copy before a first run).
jim_os_image(jimos-os-nandread DEFINES JIM_TEST_NAND=1)

# L1 instruction memory is full (M4.2: 47.3 of 48 KB at -O3). The code off the audio and drawing paths is compiled
# for size: start-up (clocks, the panel's script, the codec's set-up), USB, the I2C driver and what it polls every
# few ms, the crash handler and the log. audio_op1.c (the audio interrupt), hal_op1.c (drawing in tiles) and
# op1_display.c (the video) keep -O3.
set_source_files_properties(
    src/clocks.c src/usb.c src/restart.c src/codec.c src/ramrun.c panel.c twi.c
    src/os_main.c src/radio.c src/log_ring.c src/keys.c src/keys_decode.c src/volume.c src/gauge.c src/accel.c src/rtc.c
    src/leds.c src/crash.c
    PROPERTIES COMPILE_OPTIONS -Os)
# E375: memcpy and memset are on the drawing path and the audio path's: for speed, and never turned into calls to
# themselves (GCC's loop-pattern pass would).
set_source_files_properties(src/mem.c PROPERTIES COMPILE_OPTIONS "-O2;-fno-tree-loop-distribute-patterns")
