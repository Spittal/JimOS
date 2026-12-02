# The JimOS core: the shell (jim/os.h). Platforms implement jim/hal.h for it.
add_library(jim_os STATIC src/os.c src/safe_finder.c src/audio.c)
target_include_directories(jim_os PUBLIC include)
target_link_libraries(jim_os PUBLIC jim_ui jim_hal jim_gfx jim_engine_api)

# On the unit, L1 instruction memory is full (M4.2): the shell is compiled at -O2 there (-Os calls libgcc's
# __umulsi3_highpart for divisions by constants, which this toolchain's libgcc lacks); audio.c, which runs in the
# audio interrupt, keeps the project's optimisation.
if(JIM_TARGET STREQUAL "bfin-sim")
    set_source_files_properties(src/os.c src/safe_finder.c PROPERTIES COMPILE_OPTIONS -O2)
endif()
