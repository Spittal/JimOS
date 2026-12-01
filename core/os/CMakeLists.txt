# The JimOS core: the shell (jim/os.h). Platforms implement jim/hal.h for it.
add_library(jim_os STATIC src/os.c src/safe_finder.c src/audio.c)
target_include_directories(jim_os PUBLIC include)
target_link_libraries(jim_os PUBLIC jim_ui jim_hal jim_gfx jim_engine_api)
