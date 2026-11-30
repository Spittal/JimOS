# The UI kit (docs/plans/ui-kit.md): widgets, layout, theme, and the record of what was drawn.
add_library(jim_ui STATIC src/ui.c)
target_include_directories(jim_ui PUBLIC include)
target_link_libraries(jim_ui PUBLIC jim_gfx jim_hal)
