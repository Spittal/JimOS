# Every test builds for the current target: natively on the host, or for
# Blackfin, where CTest runs it in bfin-elf-run. Same source both ways.
set(JIM_TESTS
    test_fixed:jim_dsp
    test_osc_sine:jim_dsp
    test_osc_blep:jim_dsp
    test_svf:jim_dsp
    test_engine_sine:jim_engine_sine,jim_runtime,jim_scenarios
    test_engine_sub:jim_engine_sub,jim_engine_sub_blep4,jim_runtime,jim_scenarios
    test_ui:jim_ui
)

foreach(spec IN LISTS JIM_TESTS)
    string(REPLACE ":" ";" parts "${spec}")
    list(GET parts 0 name)
    list(GET parts 1 deps)
    string(REPLACE "," ";" deps "${deps}")

    if(JIM_TARGET STREQUAL "host")
        add_executable(${name} ${name}.c support/test.c support/test_io_host.c)
        target_compile_definitions(${name} PRIVATE JIM_TEST_HOST)
        target_link_libraries(${name} PRIVATE m)
    else()
        jim_add_sim_executable(${name} ${name}.c support/test.c support/test_io_sim.c)
    endif()
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${name} PRIVATE ${deps})
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES LABELS unit TIMEOUT 300)
endforeach()

# Simulator sessions (tests/ui/*.jss): the whole OS in jimos-sim, checked against goldens. Host only.
if(JIM_TARGET STREQUAL "host")
    file(GLOB JIM_UI_SESSIONS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/ui/*.jss)
    foreach(session IN LISTS JIM_UI_SESSIONS)
        get_filename_component(name ${session} NAME_WE)
        add_test(NAME ui_${name} COMMAND jimos-sim --script ${session})
        set_tests_properties(ui_${name} PROPERTIES LABELS ui TIMEOUT 60)
    endforeach()
endif()
