# The UI kit (docs/further-reading/plans/ui-kit.md): widgets, layout, theme, and the record of what was drawn.
add_library(jim_ui STATIC src/ui.c src/logo.c)
target_include_directories(jim_ui PUBLIC include)
target_link_libraries(jim_ui PUBLIC jim_gfx jim_hal)

# Off the audio path: on the unit it runs from SDRAM through the instruction cache (E95; op1.ld), so it is compiled for
# size there (M4.2 did so when L1 was full; now it keeps the cache's share small).
if(JIM_TARGET STREQUAL "bfin-sim")
    target_compile_options(jim_ui PRIVATE -Os)
endif()
