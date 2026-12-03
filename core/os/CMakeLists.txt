# The JimOS core: the shell (jim/os.h). Platforms implement jim/hal.h for it.
add_library(jim_os STATIC src/os.c src/safe_finder.c src/audio.c src/arena.c src/store.c src/sound.c
            src/sound_host_stub.c src/browser.c)
# The Presets lane's stand-in for the core's run-time source change (sound_host_stub.c): memory in the simulator only.
if(JIM_TARGET STREQUAL "host")
    target_compile_definitions(jim_os PRIVATE JIM_SOUND_STUB_MEMORY=1)
endif()
target_include_directories(jim_os PUBLIC include)
target_link_libraries(jim_os PUBLIC jim_ui jim_hal jim_gfx jim_engine_api)

# On the unit the shell runs from SDRAM through the instruction cache (E95; op1.ld), and is compiled for size (its -Os
# divisions by constants call __umulsi3_highpart, which jim_dsp provides for Blackfin); audio.c, which runs in the
# audio interrupt, keeps the project's optimisation.
if(JIM_TARGET STREQUAL "bfin-sim")
    set_source_files_properties(src/os.c src/safe_finder.c PROPERTIES COMPILE_OPTIONS -Os)
endif()
