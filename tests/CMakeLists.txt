# Every test builds for the current target: natively on the host, or for
# Blackfin, where CTest runs it in bfin-elf-run. Same source both ways.
set(JIM_TESTS
    test_fixed:jim_dsp
    test_osc_sine:jim_dsp
    test_osc_blep:jim_dsp
    test_svf:jim_dsp
    test_voice:jim_dsp
    test_fft:jim_dsp
    test_sample:jim_dsp
    test_ring:jim_dsp
    test_groove:jim_dsp
    test_scope:jim_dsp
    test_engine_sine:jim_engine_sine,jim_runtime,jim_scenarios
    test_engine_gears:jim_engine_gears,jim_gfx,jim_runtime,jim_scenarios
    test_engine_belt:jim_engine_belt
    test_engine_toad:jim_engine_toad,jim_runtime,jim_scenarios
    test_engine_collage:jim_engine_collage,jim_runtime,jim_scenarios
    test_engine_fabric:jim_engine_fabric
    test_engine_sink:jim_engine_sink,jim_runtime,jim_scenarios
    test_engine_hottub:jim_engine_hottub,jim_runtime,jim_scenarios
    test_bricks:jim_engine_bricks,jim_runtime,jim_scenarios
    test_ui:jim_ui
    test_gfx_blend:jim_gfx
    test_gfx_path:jim_gfx
    test_os_tiles:jim_os
    test_graph:jim_os
    test_voice_page:jim_os
    test_storage_page:jim_os
    test_sound_format:jim_os,jim_engine_gears,jim_engine_sine,jim_engine_drumsynth
    test_clock:jim_os
    test_state:jim_os
    test_signal:jim_os
    test_endless:jim_engine_endless,jim_os
    test_arp:jim_engine_arp,jim_os
    test_metronome:jim_engine_metronome,jim_os
    test_time_screens:jim_engine_metronome,jim_engine_endless,jim_engine_arp,jim_ui,jim_os
    test_tape:jim_engine_tape,jim_ui,jim_os
    test_mixer:jim_engine_mixer,jim_engine_tape,jim_ui,jim_os
    test_recorder:jim_engine_recorder,jim_ui
    test_drive:jim_engine_drive,jim_engine_gears,jim_runtime,jim_scenarios
    test_eq:jim_engine_eq,jim_engine_gears,jim_runtime,jim_scenarios,jim_ui
    test_drumsynth:jim_engine_drumsynth,jim_runtime,jim_ui
    test_sampler:jim_engine_sampler,jim_ui
    test_drumsampler:jim_engine_drumsampler,jim_ui
    test_drum_env:jim_engine_drumsampler,jim_engine_drumsynth,jim_ui
    test_library:jim_engine_library,jim_ui
    test_inputs:jim_engine_input_mic,jim_engine_input_line,jim_engine_input_usb,jim_engine_input_radio,jim_os
    test_delay:jim_engine_delay,jim_engine_gears,jim_runtime,jim_scenarios
    test_reverb:jim_engine_reverb,jim_engine_gears,jim_runtime,jim_scenarios
    test_fwfft:jim_engine_fwfft,jim_engine_gears,jim_runtime,jim_scenarios
    test_moon:jim_engine_moon,jim_engine_gears,jim_runtime,jim_scenarios
    test_lfo:jim_engine_lfo
    test_opto:jim_engine_opto,jim_engine_gears,jim_runtime,jim_scenarios
    test_filter:jim_engine_filter,jim_engine_gears,jim_runtime,jim_scenarios
    test_chef:jim_engine_chef,jim_engine_gears,jim_runtime,jim_scenarios
    test_halo:jim_engine_halo,jim_engine_gears,jim_runtime,jim_scenarios
    test_relocate:jim_engine_gears,jim_engine_sine,jim_engine_sampler,jim_engine_drumsynth,jim_engine_drumsampler,jim_engine_library,jim_engine_endless,jim_engine_arp,jim_engine_metronome,jim_engine_mixer,jim_engine_recorder,jim_engine_delay,jim_engine_reverb,jim_engine_lfo,jim_engine_tape,jim_engine_drive,jim_engine_eq,jim_engine_chef,jim_engine_halo,jim_ui,jim_os
)

# Shards in the Blackfin simulator: test:K builds K programs, test_s0 .. test_s(K-1), each running every K-th RUN
# (tests/support/test.h), so `ctest -j` spreads a long test over K cores. Host builds are not sharded (they are fast).
# K comes from each function's simulator time (one function per shard, 14 at a time, 2026-12-04), chosen so a long
# function shares its shard with short ones only. One function can't be split, and these set the floor: test_eq's
# golden_and_block_size_invariance (about 105 s), test_engine_gears' golden and play modes (about a minute each, as Sub's were), the golden or
# block-size test of engine_sine, delay, reverb and drive (about 74 s each), endless's tempo_and_random (42 s).
set(JIM_TEST_SHARDS_BFIN
    test_eq:3
    test_engine_gears:3
    test_bricks:4
    test_delay:7
    test_reverb:7
    test_fwfft:9
    test_moon:6
    test_engine_sine:2
    test_drive:2
    test_chef:3
    test_halo:9
    test_clock:4
    test_tape:3
    test_endless:2
    test_drumsynth:2
    test_engine_sink:2
    test_engine_hottub:2
    test_engine_toad:2
    test_engine_collage:3
)

foreach(spec IN LISTS JIM_TESTS)
    string(REPLACE ":" ";" parts "${spec}")
    list(GET parts 0 name)
    list(GET parts 1 deps)
    string(REPLACE "," ";" deps "${deps}")

    set(shards 1)
    if(NOT JIM_TARGET STREQUAL "host")
        foreach(shard_spec IN LISTS JIM_TEST_SHARDS_BFIN)
            if(shard_spec MATCHES "^${name}:([0-9]+)$")
                set(shards ${CMAKE_MATCH_1})
            endif()
        endforeach()
    endif()

    foreach(shard RANGE 1 ${shards})
        math(EXPR shard "${shard} - 1")
        if(shards EQUAL 1)
            set(target ${name})
        else()
            set(target ${name}_s${shard})
        endif()
        if(JIM_TARGET STREQUAL "host")
            add_executable(${target} ${name}.c support/test.c support/test_io_host.c)
            target_compile_definitions(${target} PRIVATE JIM_TEST_HOST)
            target_link_libraries(${target} PRIVATE m)
        else()
            jim_add_sim_executable(${target} ${name}.c support/test.c support/test_io_sim.c)
        endif()
        if(NOT shards EQUAL 1)
            target_compile_definitions(${target} PRIVATE JIM_TEST_SHARDS=${shards} JIM_TEST_SHARD=${shard})
        endif()
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(${target} PRIVATE ${deps})
        add_test(NAME ${target} COMMAND ${target})
        set_tests_properties(${target} PROPERTIES LABELS unit TIMEOUT 300)
    endforeach()
endforeach()

target_link_libraries(test_relocate PRIVATE jim_engine_opto jim_engine_filter) # E192
target_link_libraries(test_relocate PRIVATE jim_engine_bricks) # the FM synth
target_link_libraries(test_relocate PRIVATE jim_engine_fwfft jim_engine_moon) # the spectral effect, the tape echo
target_link_libraries(test_relocate PRIVATE jim_engine_input_mic jim_engine_input_line jim_engine_input_usb
                      jim_engine_input_radio) # E212: the inputs as modules

# Tests with their own minimal HAL: no storage (ADR 0009).
target_sources(test_graph PRIVATE support/hal_store_none.c)
target_sources(test_os_tiles PRIVATE support/hal_store_none.c)
target_link_libraries(test_relocate PRIVATE jim_engine_sink jim_engine_hottub) # the hard-sync and analogue-model synths

# The device log's ring (E37): plain C from platform/op1, tested on both targets.
if(JIM_TARGET STREQUAL "host")
    add_executable(test_log_ring test_log_ring.c ../platform/op1/src/log_ring.c support/test.c support/test_io_host.c)
    target_compile_definitions(test_log_ring PRIVATE JIM_TEST_HOST)
else()
    jim_add_sim_executable(test_log_ring test_log_ring.c ../platform/op1/src/log_ring.c support/test.c
                           support/test_io_sim.c)
endif()
target_include_directories(test_log_ring PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME test_log_ring COMMAND test_log_ring)
set_tests_properties(test_log_ring PROPERTIES LABELS unit TIMEOUT 300)

# Storage (ADR 0011): the core's store, the sample library and the files over USB, over the unit's storage on a NAND
# in memory. Host only (a 6.5 MB NAND).
if(JIM_TARGET STREQUAL "host")
    add_executable(test_store test_store.c ../platform/op1/src/store_nand.c ../platform/op1/src/store_usb.c
                   ../platform/op1/src/yaffs_fs.c ../platform/op1/src/yaffs_format.c support/nand_ram.c support/test.c
                   support/test_io_host.c)
    target_compile_definitions(test_store PRIVATE JIM_TEST_HOST)
    target_include_directories(test_store PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/platform/op1/src)
    target_link_libraries(test_store PRIVATE jim_os jim_gfx)
    add_test(NAME test_store COMMAND test_store)
    set_tests_properties(test_store PROPERTIES LABELS unit TIMEOUT 300)
endif()


# Disk mode's disk (docs/plans/disk-mode.md): the FAT16 volume over the filesystem, a computer's changes, the commit.
if(JIM_TARGET STREQUAL "host")
    add_executable(test_disk test_disk.c ../platform/op1/src/disk.c ../platform/op1/src/disk_scsi.c ../platform/op1/src/yaffs_fs.c
                   ../platform/op1/src/yaffs_format.c support/nand_ram.c support/test.c support/test_io_host.c)
    target_compile_definitions(test_disk PRIVATE JIM_TEST_HOST)
    target_include_directories(test_disk PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/platform/op1/src)
    target_link_libraries(test_disk PRIVATE jim_engine_api)
    add_test(NAME test_disk COMMAND test_disk)
    set_tests_properties(test_disk PROPERTIES LABELS unit TIMEOUT 600)
    # the same against macOS's FAT driver: tools/disk_mac_test.sh (not a ctest: it needs hdiutil)
    add_executable(disk_mac disk_mac.c ../platform/op1/src/disk.c ../platform/op1/src/yaffs_fs.c
                   ../platform/op1/src/yaffs_format.c support/nand_ram.c)
    target_include_directories(disk_mac PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/platform/op1/src)
    target_link_libraries(disk_mac PRIVATE jim_engine_api)
endif()

# The OP-1's key map and encoder decoding (E38): plain C from platform/op1, tested on both targets.
if(JIM_TARGET STREQUAL "host")
    add_executable(test_keys_decode test_keys_decode.c ../platform/op1/src/keys_decode.c support/test.c
                   support/test_io_host.c)
    target_compile_definitions(test_keys_decode PRIVATE JIM_TEST_HOST)
else()
    jim_add_sim_executable(test_keys_decode test_keys_decode.c ../platform/op1/src/keys_decode.c support/test.c
                           support/test_io_sim.c)
endif()
target_include_directories(test_keys_decode PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(test_keys_decode PRIVATE jim_hal)
add_test(NAME test_keys_decode COMMAND test_keys_decode)
set_tests_properties(test_keys_decode PROPERTIES LABELS unit TIMEOUT 300)

# Simulator sessions (tests/ui/*.jss): the whole OS in jimos-sim, checked against goldens. Host only.
if(JIM_TARGET STREQUAL "host")
    file(GLOB JIM_UI_SESSIONS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/ui/*.jss)
    foreach(session IN LISTS JIM_UI_SESSIONS)
        get_filename_component(name ${session} NAME_WE)
        add_test(NAME ui_${name} COMMAND jimos-sim --script ${session})
        set_tests_properties(ui_${name} PROPERTIES LABELS ui TIMEOUT 60)
    endforeach()
    # The setup kept across restarts (core/os/src/live.c): two sessions on one store
    add_test(NAME ui_live COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/live/run.sh $<TARGET_FILE:jimos-sim>)
    set_tests_properties(ui_live PROPERTIES LABELS ui TIMEOUT 120)
endif()

# JimOS's filesystem on the NAND (ADR 0011): host only (a 9.7 MB NAND in memory, support/nand_ram.c).
if(JIM_TARGET STREQUAL "host")
    add_executable(test_yaffs test_yaffs.c ../platform/op1/src/yaffs_fs.c ../platform/op1/src/yaffs_format.c
                   support/nand_ram.c support/test.c support/test_io_host.c)
    target_compile_definitions(test_yaffs PRIVATE JIM_TEST_HOST)
    target_include_directories(test_yaffs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/platform/op1/src)
    target_link_libraries(test_yaffs PRIVATE jim_engine_api)
    add_test(NAME test_yaffs COMMAND test_yaffs)
    set_tests_properties(test_yaffs PROPERTIES LABELS unit TIMEOUT 300)
endif()

