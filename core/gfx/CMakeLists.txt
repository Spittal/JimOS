add_library(jim_gfx STATIC src/gfx.c src/shapes.c src/list.c src/path.c)
target_include_directories(jim_gfx PUBLIC include)
