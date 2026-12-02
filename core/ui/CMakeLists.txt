# The UI kit (docs/plans/ui-kit.md): widgets, layout, theme, and the record of what was drawn.
add_library(jim_ui STATIC src/ui.c)
target_include_directories(jim_ui PUBLIC include)
target_link_libraries(jim_ui PUBLIC jim_gfx jim_hal)

# On the unit, L1 instruction memory is full (M4.2: 47.3 of 48 KB): the UI kit and the control names aren't on the
# audio path, so they are compiled for size there.
if(JIM_TARGET STREQUAL "bfin-sim")
    target_compile_options(jim_ui PRIVATE -Os)
endif()
