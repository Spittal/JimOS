# The hardware layer's interface (jim/hal.h, implemented by each platform) and the control names.
add_library(jim_hal STATIC src/input.c)
target_include_directories(jim_hal PUBLIC include)
target_link_libraries(jim_hal PUBLIC jim_gfx)

# Off the audio path: on the unit it runs from SDRAM through the instruction cache (E95; op1.ld), so it is compiled for
# size there (M4.2 did so when L1 was full; now it keeps the cache's share small).
if(JIM_TARGET STREQUAL "bfin-sim")
    target_compile_options(jim_hal PRIVATE -Os)
endif()
