# Every test builds for the current target: natively on the host, or for
# Blackfin, where CTest runs it in bfin-elf-run. Same source both ways.
set(JIM_TESTS
    test_fixed:jim_dsp
    test_mem:jim_dsp
    test_audio_out:jim_dsp
    test_osc_sine:jim_dsp
    test_osc:jim_dsp
    test_math:jim_dsp
    test_noise:jim_dsp
    test_smooth:jim_dsp
    test_svf:jim_dsp
    test_voice:jim_dsp
    test_curve:jim_dsp
    test_fft:jim_dsp
    test_sample:jim_dsp
    test_ring:jim_dsp
    test_groove:jim_dsp
    test_scope:jim_dsp
    test_test_signal:jim_dsp
    test_ui:jim_ui
    test_anim:jim_ui
    test_gfx_blend:jim_gfx
    test_gfx_path:jim_gfx
    test_gfx_text:jim_gfx
    test_os_tiles:jim_os
    test_graph:jim_os
    test_storage_page:jim_os
    test_sound_format:jim_os,jim_test_tone,jim_test_hit
    test_clock:jim_os
    test_state:jim_os
    test_signal:jim_os
    test_drum_env:jim_dsp
    test_modfile:jim_os
    test_isolate:jim_os
    test_log_service:jim_gfx,jim_dsp
    test_services:jim_os
    test_mpe:jim_os
    test_history:jim_os
    test_modstore:jim_os
)

# Shards in the Blackfin simulator: test:K builds K programs, test_s0 .. test_s(K-1), each running every K-th RUN
# (tests/support/test.h), so `ctest -j` spreads a long test over K cores. Host builds are not sharded (they are fast).
# K is chosen from each function's simulator time so a long function shares its shard with short ones only; one
# function can't be split, so the longest (a module's golden render) sets the floor. A module's own tests give
# theirs in its folder (jim_module_test's SHARDS_BFIN, cmake/jim_module.cmake).
set(JIM_TEST_SHARDS_BFIN
    test_clock:4
)

# What each module's module.json declares, for a test that links a module in (it has no file whose header says it):
# jim/manifest.h, JIM_MANIFEST_<FOLDER> (tools/mkjmod.py manifests), given to the core with jim_os_module_declare.
file(GLOB jim_module_manifests CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/modules/*/module.json)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/manifest/jim/manifest.h
    COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py manifests ${PROJECT_SOURCE_DIR}/modules
            ${CMAKE_CURRENT_BINARY_DIR}/manifest/jim/manifest.h
    DEPENDS ${jim_module_manifests} ${PROJECT_SOURCE_DIR}/tools/mkjmod.py VERBATIM)
add_custom_target(jim_manifest_h DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/manifest/jim/manifest.h)

# One test (its shards on Blackfin): NAME from SOURCE, linking DEPS (a list), with LABELS (a list) beside `unit`.
# Then, by name: SOURCES more files compiled in (plain C from platform/op1, a support file), INCLUDES more include
# directories, HOST_ONLY for a test that can't run in the Blackfin simulator (megabytes of NAND in memory, libc),
# TIMEOUT seconds (300). MODULE: a module folder's own test: what the SDK's `jimos module test` gives one, it gets
# here ("jim/manifest.h"; on the host the folder of installed module files, for the module host's jim_host_install).
function(jim_make_test name source deps shards labels)
    cmake_parse_arguments(PARSE_ARGV 5 arg "HOST_ONLY;MODULE" "TIMEOUT" "SOURCES;INCLUDES")
    if(NOT arg_TIMEOUT)
        set(arg_TIMEOUT 300)
    endif()
    if(JIM_TARGET STREQUAL "host")
        set(shards 1)
    elseif(arg_HOST_ONLY)
        return()
    endif()
    foreach(shard RANGE 1 ${shards})
        math(EXPR shard "${shard} - 1")
        if(shards EQUAL 1)
            set(target ${name})
        else()
            set(target ${name}_s${shard})
        endif()
        if(JIM_TARGET STREQUAL "host")
            add_executable(${target} ${source} ${arg_SOURCES} support/test.c support/test_io_host.c)
            target_compile_definitions(${target} PRIVATE JIM_TEST_HOST)
            target_link_libraries(${target} PRIVATE m)
        else()
            jim_add_sim_executable(${target} ${source} ${arg_SOURCES} support/test.c support/test_io_sim.c)
        endif()
        if(NOT shards EQUAL 1)
            target_compile_definitions(${target} PRIVATE JIM_TEST_SHARDS=${shards} JIM_TEST_SHARD=${shard})
        endif()
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${arg_INCLUDES})
        target_link_libraries(${target} PRIVATE ${deps})
        add_test(NAME ${target} COMMAND ${target})
        set_tests_properties(${target} PROPERTIES LABELS "unit;${labels}" TIMEOUT ${arg_TIMEOUT})
        if(arg_MODULE)
            add_dependencies(${target} jim_manifest_h)
            target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/manifest)
            if(JIM_TARGET STREQUAL "host")
                set_tests_properties(${target} PROPERTIES
                                     ENVIRONMENT "JIMOS_HOST_MODULES=${PROJECT_BINARY_DIR}/platform/sim/jmod")
            endif()
        endif()
    endforeach()
endfunction()

foreach(spec IN LISTS JIM_TESTS)
    string(REPLACE ":" ";" parts "${spec}")
    list(GET parts 0 name)
    list(GET parts 1 deps)
    string(REPLACE "," ";" deps "${deps}")
    set(shards 1)
    foreach(shard_spec IN LISTS JIM_TEST_SHARDS_BFIN)
        if(shard_spec MATCHES "^${name}:([0-9]+)$")
            set(shards ${CMAKE_MATCH_1})
        endif()
    endforeach()
    jim_make_test(${name} ${name}.c "${deps}" ${shards} "")
endforeach()

# Each module folder's own tests (modules/<dir>/tests, jim_module_test in its CMakeLists.txt; docs/modules.md).
get_property(module_tests GLOBAL PROPERTY JIM_MODULE_TESTS)
foreach(spec IN LISTS module_tests)
    string(REPLACE "|" ";" parts "${spec}")
    list(GET parts 0 name)
    list(GET parts 1 source)
    list(GET parts 2 deps)
    list(GET parts 3 shards)
    list(GET parts 4 dir)
    string(REPLACE "," ";" deps "${deps}")
    jim_make_test(${name} ${source} "${deps}" ${shards} "module:${dir}" MODULE)
endforeach()


# The moved-state check (ADR 0013; support/moved.c) of every module here: each its own test moved_<dir>, labelled
# as the module's, on both targets. The same file `jimos module build` (a checkout's or the SDK's) compiles with
# a module anywhere, before its module file is written.
foreach(manifest IN LISTS jim_module_manifests)
    get_filename_component(dir ${manifest} DIRECTORY)
    get_filename_component(dir ${dir} NAME)
    jim_make_test(moved_${dir} support/moved.c "jim_engine_${dir};jim_ui" 1 "module:${dir}")
    target_compile_definitions(moved_${dir} PRIVATE JIM_MOVED_MODULE=jim_engine_${dir})
endforeach()

# ADR 0018: in the Blackfin simulator, a module file (the core's test effect, tests/modules/gain.c, made as the bundled
# set's are: tools/mkjmod.py) loaded beside the same code linked in.
if(NOT JIM_TARGET STREQUAL "host")
    set(gain_jmod ${CMAKE_CURRENT_BINARY_DIR}/modfile/test.gain.jmod)
    add_custom_command(OUTPUT ${gain_jmod}
        COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py build ${CMAKE_CURRENT_SOURCE_DIR}/modules
                --lib $<TARGET_FILE:jim_test_gain> --manifest ${JIM_TEST_MANIFEST_gain}
                --build ${CMAKE_BINARY_DIR} --image $<TARGET_FILE:jimos-os-empty> --out ${gain_jmod}
        DEPENDS jimos-os-empty jim_test_gain ${JIM_TEST_MANIFEST_gain} ${PROJECT_SOURCE_DIR}/tools/mkjmod.py
                ${PROJECT_SOURCE_DIR}/core/os/exports.def ${PROJECT_SOURCE_DIR}/tools/check_stack.py
                ${PROJECT_SOURCE_DIR}/tools/stack_calls.json
        VERBATIM)
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/modfile/modfile_gain.h
        COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py cfile ${gain_jmod}
                ${CMAKE_CURRENT_BINARY_DIR}/modfile/modfile_gain.h gain_jmod
        DEPENDS ${gain_jmod} VERBATIM)
    add_custom_target(modfile_gain_h DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/modfile/modfile_gain.h)
    add_dependencies(test_modfile modfile_gain_h)
    target_include_directories(test_modfile PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/modfile)
    target_link_libraries(test_modfile PRIVATE jim_exports jim_test_gain)
endif()

# ADR 0020's log service (core/os/src/log.c), compiled alone with what it asks of the core stubbed.
target_include_directories(test_log_service PRIVATE ${PROJECT_SOURCE_DIR}/core/os/include ${PROJECT_SOURCE_DIR}/core/hal/include
                           ${PROJECT_SOURCE_DIR}/core/engine/include)

# The audio interrupt's output loop (platform/op1/src/audio_out.h, E388): plain C from platform/op1, on both targets.
target_include_directories(test_audio_out PRIVATE ${PROJECT_SOURCE_DIR}/platform/op1/include)

# Tests of the core with no hardware behind it: support/hal_none.c, every jim/hal.h function doing nothing (weak: a
# test defines the ones it needs to do something).
foreach(test IN ITEMS test_graph test_isolate test_os_tiles test_modstore)
    target_sources(${test} PRIVATE support/hal_none.c)
endforeach()

# Plain C from platform/op1, tested on both targets: the device log's ring (E37); the OP-1's key map and encoder
# decoding (E38).
jim_make_test(test_log_ring test_log_ring.c "" 1 "" SOURCES ${PROJECT_SOURCE_DIR}/platform/op1/src/log_ring.c)
jim_make_test(test_keys_decode test_keys_decode.c "jim_hal" 1 "" SOURCES ${PROJECT_SOURCE_DIR}/platform/op1/src/keys_decode.c)
jim_make_test(test_gauge test_gauge.c "jim_hal;jim_gfx" 1 "" SOURCES ${PROJECT_SOURCE_DIR}/platform/op1/src/gauge.c INCLUDES ${PROJECT_SOURCE_DIR}/platform/op1/include)

# The unit's storage over a NAND in memory (support/nand_ram.c; megabytes: host only), the filesystem's sources
# from platform/op1:
set(jim_yaffs ${PROJECT_SOURCE_DIR}/platform/op1/src/yaffs_fs.c ${PROJECT_SOURCE_DIR}/platform/op1/src/yaffs_format.c support/nand_ram.c)
# JimOS's filesystem on the NAND (ADR 0011)
jim_make_test(test_yaffs test_yaffs.c "jim_engine_api" 1 "" HOST_ONLY SOURCES ${jim_yaffs} INCLUDES ${PROJECT_SOURCE_DIR}/platform/op1/src)
# the core's store, the sample library and the files over USB (ADR 0011)
jim_make_test(test_store test_store.c "jim_os;jim_gfx" 1 "" HOST_ONLY INCLUDES ${PROJECT_SOURCE_DIR}/platform/op1/src
              SOURCES ${PROJECT_SOURCE_DIR}/platform/op1/src/store_nand.c ${PROJECT_SOURCE_DIR}/platform/op1/src/store_usb.c ${jim_yaffs})
# the song (E302; core/os/src/song.c): the multitrack's chunks and table, power cuts included
jim_make_test(test_song test_song.c "jim_os;jim_gfx" 1 "" HOST_ONLY INCLUDES ${PROJECT_SOURCE_DIR}/platform/op1/src
              SOURCES ${PROJECT_SOURCE_DIR}/platform/op1/src/store_nand.c ${jim_yaffs})
# disk mode's disk (issue #53): the FAT16 volume over the filesystem, a computer's changes, the commit
jim_make_test(test_disk test_disk.c "jim_engine_api" 1 "" HOST_ONLY TIMEOUT 600 INCLUDES ${PROJECT_SOURCE_DIR}/platform/op1/src
              SOURCES ${PROJECT_SOURCE_DIR}/platform/op1/src/disk.c ${PROJECT_SOURCE_DIR}/platform/op1/src/disk_scsi.c ${jim_yaffs})

# FM against the ideal spectrum, in doubles
jim_make_test(test_fm test_fm.c jim_dsp 1 "" HOST_ONLY)
jim_make_test(test_twice test_twice.c jim_dsp 1 "" HOST_ONLY)
jim_make_test(test_blocks test_blocks.c "jim_test_pluck;jim_test_chorus;jim_test_fold" 1 "" HOST_ONLY)
jim_make_test(test_wave test_wave.c jim_dsp 1 "" HOST_ONLY)
jim_make_test(test_ladder test_ladder.c jim_dsp 1 "" HOST_ONLY)
jim_make_test(test_resonator test_resonator.c "jim_test_bar" 1 "" HOST_ONLY)
jim_make_test(test_svf_ideal test_svf_ideal.c jim_dsp 1 "" HOST_ONLY)

# Simulator sessions (tests/ui/*.jss): the whole OS in jimos-sim, checked against goldens. Host only.
if(JIM_TARGET STREQUAL "host")
    file(GLOB JIM_UI_SESSIONS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/ui/*.jss)
    foreach(session IN LISTS JIM_UI_SESSIONS)
        get_filename_component(name ${session} NAME_WE)
        add_test(NAME ui_${name} COMMAND jimos-sim --script ${session})
        set_tests_properties(ui_${name} PROPERTIES LABELS ui TIMEOUT 60)
    endforeach()
    # A module folder's own sessions (modules/<dir>/tests/ui/*.jss, goldens beside them in golden/), one test a
    # folder, labelled as the module's: `jimos module test DIR` and jimos check run them, `jimos test` (the
    # core's sessions above) doesn't. Each runs as an author's would (tools/jimos_module_sdk.py, `test`): the module's
    # file in the simulator's modules folder when it starts.
    foreach(manifest IN LISTS jim_module_manifests)
        get_filename_component(module_dir ${manifest} DIRECTORY)
        get_filename_component(dir ${module_dir} NAME)
        file(GLOB module_sessions CONFIGURE_DEPENDS ${module_dir}/tests/ui/*.jss)
        if(module_sessions)
            file(READ ${manifest} module_json)
            string(JSON module_id GET "${module_json}" id)
            add_test(NAME ui_module_${dir}
                     COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/jimos_module_sdk.py sessions ${module_dir}
                             --sim $<TARGET_FILE:jimos-sim> --jmod ${PROJECT_BINARY_DIR}/platform/sim/jmod/${module_id}.jmod)
            set_tests_properties(ui_module_${dir} PROPERTIES LABELS "ui;module:${dir}" TIMEOUT 120)
        endif()
    endforeach()
    # The setup kept across restarts (core/os/src/live.c): two sessions on one store
    add_test(NAME ui_live COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/live/run.sh $<TARGET_FILE:jimos-sim>)
    set_tests_properties(ui_live PROPERTIES LABELS ui TIMEOUT 120)
    # The saved setup decides which module fills a fixed place: five sessions on one store, module files removed and
    # put back between them
    add_test(NAME ui_live_places COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/live/places/run.sh $<TARGET_FILE:jimos-sim>)
    set_tests_properties(ui_live_places PROPERTIES LABELS ui TIMEOUT 120)
    # A place the owner emptied (a list's "none") stays empty across restarts; a module chosen after it stays: three
    # sessions on one store
    add_test(NAME ui_live_empty COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/live/empty/run.sh $<TARGET_FILE:jimos-sim>)
    set_tests_properties(ui_live_empty PROPERTIES LABELS ui TIMEOUT 120)
    # Where an installed module came from (issue #104): system/sources written between two sessions, read by help
    add_test(NAME ui_live_sources COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/live/sources/run.sh $<TARGET_FILE:jimos-sim>)
    set_tests_properties(ui_live_sources PROPERTIES LABELS ui TIMEOUT 120)
    # One order for modules: the same modules installed in three orders (two payloads, the folder) give the same
    # lists and the same filled places
    add_test(NAME ui_order COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/order/run.sh $<TARGET_FILE:jimos-sim>)
    set_tests_properties(ui_order PROPERTIES LABELS ui TIMEOUT 120)
    # The stage (issue #107): the simulator's stream, and jimos-stage's picture of it against a golden
    add_test(NAME stage COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/stage/test_stage.py $<TARGET_FILE:jimos-sim>
             $<TARGET_FILE:jimos-stage>)
    set_tests_properties(stage PROPERTIES LABELS ui TIMEOUT 120)
    if(NOT WIN32) # the simulator in real time, a watch attached through its socket (a Unix socket)
        add_test(NAME stage_live COMMAND python3 -I ${CMAKE_CURRENT_SOURCE_DIR}/stage/test_live.py
                 $<TARGET_FILE:jimos-sim>)
        set_tests_properties(stage_live PROPERTIES LABELS ui TIMEOUT 90)
    endif()
endif()

# ADR 0020's module SDK (E241, E321): `jimos module new` for every type an author writes, each in a folder outside the
# tree, built with an SDK exported for the host, its own tests run, pushed into a folder the simulator watches, put at
# its type's place and used there (host only). One test a type, so they run side by side. Labelled `scaffold`:
# jimos check runs them when what they read changed (tools/check_changed.py), and all of them with --all.
if(JIM_TARGET STREQUAL "host")
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        foreach(kind synth drum effect input master note modulator clock utility synth-expression
                     drum-expression)
            add_test(NAME test_module_scaffold_${kind}
                     COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/test_module_scaffold.py
                             ${PROJECT_BINARY_DIR} ${kind})
            set_tests_properties(test_module_scaffold_${kind} PROPERTIES LABELS "unit;ui;scaffold" TIMEOUT 120)
        endforeach()
    endif()
endif()
