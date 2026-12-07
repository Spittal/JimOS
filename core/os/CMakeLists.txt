# The JimOS core: the shell (jim/os.h). Platforms implement jim/hal.h for it.
add_library(jim_os STATIC src/os.c src/safe_finder.c src/audio.c src/arena.c src/memory.c src/pass.c src/store.c
            src/voice_page.c src/drum_env_page.c src/sound.c src/browser.c src/clock.c src/state.c src/live.c src/storage_page.c
            src/splash.c)
target_include_directories(jim_os PUBLIC include)
# E110: audio.c's read-only data is in SDRAM on the unit (op1.ld), so its audio path must read none: no jump tables
# (apply()'s switch made one).
set_source_files_properties(src/audio.c PROPERTIES COMPILE_OPTIONS -fno-jump-tables)
target_link_libraries(jim_os PUBLIC jim_ui jim_hal jim_gfx jim_engine_api)

# On the unit the shell runs from SDRAM through the instruction cache (E95; op1.ld), and is compiled for size (its -Os
# divisions by constants call __umulsi3_highpart, which jim_dsp provides for Blackfin); audio.c, which runs in the
# audio interrupt, keeps the project's optimisation.
if(JIM_TARGET STREQUAL "bfin-sim")
    set_source_files_properties(src/os.c src/safe_finder.c src/voice_page.c src/drum_env_page.c src/storage_page.c src/splash.c
                                PROPERTIES COMPILE_OPTIONS -Os)
endif()
