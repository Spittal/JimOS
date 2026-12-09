# The JimOS core: the shell (jim/os.h). Platforms implement jim/hal.h for it.
add_library(jim_os STATIC src/os.c src/audio.c src/arena.c src/memory.c src/pass.c src/store.c
            src/voice_page.c src/drum_env_page.c src/sound.c src/browser.c src/clock.c src/state.c src/live.c src/storage_page.c
            src/splash.c src/signal.c src/modfile.c src/modules.c src/isolate.c src/log.c src/gates.c src/privilege.c)
target_include_directories(jim_os PUBLIC include)
# E110: audio.c's read-only data is in SDRAM on the unit (op1.ld), so its audio path must read none: no jump tables
# (apply()'s switch made one).
set_source_files_properties(src/audio.c PROPERTIES COMPILE_OPTIONS -fno-jump-tables)
target_link_libraries(jim_os PUBLIC jim_ui jim_hal jim_gfx jim_engine_api)

# On the unit the shell runs from SDRAM through the instruction cache (E95; op1.ld), and is compiled for size (its -Os
# divisions by constants call __umulsi3_highpart, which jim_dsp provides for Blackfin); audio.c, which runs in the
# audio interrupt, keeps the project's optimisation.
if(JIM_TARGET STREQUAL "bfin-sim")
    set_source_files_properties(src/os.c src/voice_page.c src/drum_env_page.c src/storage_page.c src/splash.c
                                PROPERTIES COMPILE_OPTIONS -Os)
endif()

# ADR 0018: the core's export table for module files (core/os/exports.def, tools/gen_exports.py), Blackfin only: its
# names include the compiler's helpers. Linking it pulls in everything a module file may call.
if(JIM_TARGET STREQUAL "bfin-sim")
    add_library(jim_exports STATIC src/exports.c)
    target_link_libraries(jim_exports PUBLIC jim_ui jim_gfx jim_dsp)
    set_source_files_properties(src/exports.c PROPERTIES OBJECT_DEPENDS
                                "${CMAKE_CURRENT_SOURCE_DIR}/exports.def;${CMAKE_CURRENT_SOURCE_DIR}/isolated.def")
endif()
