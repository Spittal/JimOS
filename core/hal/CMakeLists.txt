# The hardware layer's interface (jim/hal.h, implemented by each platform) and the control names.
add_library(jim_hal STATIC src/input.c)
target_include_directories(jim_hal PUBLIC include)
target_link_libraries(jim_hal PUBLIC jim_gfx)
