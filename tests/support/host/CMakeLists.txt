# The module host (tests/support/module_host.h): the real core around a module, for a module's test that needs more
# than its own functions. Test support, and the SDK's (tools/jimos_sdk.py exports the library and the header): a
# module's test links jim_module_host, never the core by name.
#
# jim_module_place: where a kind goes in the core and a module put there (place.h), the one copy: the host's and
# `jimos module bench`'s (bench/module_bench.c).
add_library(jim_module_place STATIC place.c)
target_include_directories(jim_module_place PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..) # "host/place.h"
target_link_libraries(jim_module_place PUBLIC jim_os)

# The HAL with nothing behind it (tests/support/hal_none.c: every function weak), as a library of its own: after the
# core in a link, where the core's calls to the HAL are still open (a linker that reads libraries in order).
add_library(jim_hal_none STATIC ../hal_none.c)
target_link_libraries(jim_hal_none PUBLIC jim_hal jim_engine_api)

add_library(jim_module_host STATIC module_host.c)
target_include_directories(jim_module_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..) # "support/module_host.h"
target_link_libraries(jim_module_host PRIVATE jim_module_place jim_os jim_hal_none jim_dsp)
if(JIM_TARGET STREQUAL "host")
    target_compile_definitions(jim_module_host PRIVATE JIM_TEST_HOST)
    # jim_host_install opens another module's host library, whose calls into the core (the DSP, the UI kit, drawing)
    # are found in the test's program, as a module file's imports are the core's on the unit: all of them linked in
    # and exported (platform/sim/CMakeLists.txt does the same for jimos-sim).
    target_link_libraries(jim_module_host INTERFACE "$<LINK_LIBRARY:WHOLE_ARCHIVE,jim_dsp,jim_ui,jim_gfx>" ${CMAKE_DL_LIBS})
    if(NOT APPLE)
        target_link_options(jim_module_host INTERFACE -rdynamic)
    endif()
endif()
