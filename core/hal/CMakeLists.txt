# The hardware layer's interface (jim/hal.h, implemented by each platform) and the control names.
add_library(jim_hal STATIC src/input.c)
target_include_directories(jim_hal PUBLIC include)
target_link_libraries(jim_hal PUBLIC jim_gfx)

# On the unit, L1 instruction memory is full (M4.2: 47.3 of 48 KB): the UI kit and the control names aren't on the
# audio path, so they are compiled for size there.
if(JIM_TARGET STREQUAL "bfin-sim")
    target_compile_options(jim_hal PRIVATE -Os)
endif()
