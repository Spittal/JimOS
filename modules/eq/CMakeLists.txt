# The EQ (M4.3's second effect; E96, E97): six analog-matched bands, a dry/wet mix and a spectrum analyser.
# Kind JIM_MODULE_EFFECT; it draws its own screen (the UI kit) and analyses in idle() (ABI 3).
add_library(jim_engine_eq STATIC eq.c coefs.c)
target_include_directories(jim_engine_eq PUBLIC include)
target_link_libraries(jim_engine_eq PUBLIC jim_engine_api jim_dsp jim_ui)

# coefs.c is generated (gen_coefs.py): check it matches its generator, as check.sh does for core/dsp's tables.
if(JIM_TARGET STREQUAL "host")
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME eq_coefs_current COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/gen_coefs.py --check)
        set_tests_properties(eq_coefs_current PROPERTIES LABELS unit)
    endif()
endif()

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_eq tests/test_eq.c LIBS jim_engine_eq jim_engine_gears jim_runtime jim_scenarios jim_ui SHARDS_BFIN 3)
