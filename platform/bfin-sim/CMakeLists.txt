# Bare-metal runtime for programs run in bfin-elf-run (tests and benchmarks).
add_library(jim_platform_sim OBJECT crt0.S sim.c)
target_include_directories(jim_platform_sim PUBLIC include)

# jim_add_sim_executable(<name> <sources>...): a program for the simulator.
function(jim_add_sim_executable name)
    add_executable(${name} ${ARGN} $<TARGET_OBJECTS:jim_platform_sim>)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include)
    target_link_options(${name} PRIVATE -T ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/sim.ld -Wl,--no-warn-rwx-segments)
    target_link_libraries(${name} PRIVATE gcc)
    set_target_properties(${name} PROPERTIES SUFFIX ".elf"
        LINK_DEPENDS ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/sim.ld)
endfunction()
