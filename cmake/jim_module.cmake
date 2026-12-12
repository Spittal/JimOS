# A module folder's tests (docs/modules.md, ADR 0016): called from modules/<dir>/CMakeLists.txt,
#
#   jim_module_test(test_<name> tests/test_<name>.c LIBS jim_engine_<dir> [more libraries...] [SHARDS_BFIN K]
#                   [SKIP_BFIN "why"] [DEVICE_CHECK])
#
# records the test; tests/CMakeLists.txt makes it, after the platform's helpers exist, exactly as every other test:
# on the host natively, on Blackfin in the instruction simulator (sharded K ways there: tests/CMakeLists.txt,
# "Shards"). Each gets the labels `unit` and `module:<dir>`, so `jimos module test modules/<dir>` runs exactly its
# module's tests (ctest -L '^module:<dir>$'). The test includes "support/test.h" (tests/support, shared) as before.
# DEVICE_CHECK: the module asks for its Blackfin test to be part of the core's device run too (`scripts/check.sh
# --device`, tools/check_device.py). Without it that run is the core's tests, its benchmarks and the test modules
# only (docs/plans/modules-equal.md, phase 4): a module's Blackfin test is built, and `jimos module test DIR --device`
# runs it, whenever its author wants it. For a test that is cheap there and worth having beside every core change.
# SKIP_BFIN "why": the host's test only, none in the Blackfin simulator (--device, --full), the reason said at configure
# time: for a module being reworked, undone when the rework lands.
function(jim_module_test name source)
    cmake_parse_arguments(PARSE_ARGV 2 arg "DEVICE_CHECK" "SHARDS_BFIN;SKIP_BFIN" "LIBS")
    if(NOT arg_LIBS)
        message(FATAL_ERROR "jim_module_test(${name}): LIBS is required (at least the module's library)")
    endif()
    if(arg_SKIP_BFIN AND NOT JIM_TARGET STREQUAL "host")
        message(STATUS "${name}: not in the Blackfin simulator (${arg_SKIP_BFIN})")
        return()
    endif()
    if(NOT arg_SHARDS_BFIN)
        set(arg_SHARDS_BFIN 1)
    endif()
    get_filename_component(dir ${CMAKE_CURRENT_SOURCE_DIR} NAME)
    get_filename_component(source ${source} ABSOLUTE BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
    string(REPLACE ";" "," libs "${arg_LIBS}")
    set(asked 0)
    if(arg_DEVICE_CHECK)
        set(asked 1)
    endif()
    set_property(GLOBAL APPEND PROPERTY JIM_MODULE_TESTS "${name}|${source}|${libs}|${arg_SHARDS_BFIN}|${dir}|${asked}")
endfunction()
