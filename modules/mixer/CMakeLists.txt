# The mixer (docs/further-reading/plans/m5-mix.md, ADR 0009): the multitrack's tracks at their levels and pans, and the live sound,
# into stereo. Kind JIM_MODULE_MIXER; it draws its own screen (the UI kit).
add_library(jim_engine_mixer STATIC mixer.c gains.c)
target_include_directories(jim_engine_mixer PUBLIC include)
target_link_libraries(jim_engine_mixer PUBLIC jim_engine_api jim_dsp jim_ui)

# gains.c is generated (gen_gains.py): check it matches its generator.
if(JIM_TARGET STREQUAL "host")
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME mixer_gains_current COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/gen_gains.py --check)
        set_tests_properties(mixer_gains_current PROPERTIES LABELS unit)
    endif()
endif()

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`. One
# case wants a multitrack beside it: the module host installs a test module's file (test.reel.noise; the host's alone).
jim_module_test(test_mixer tests/test_mixer.c LIBS jim_engine_mixer jim_ui jim_module_host)
