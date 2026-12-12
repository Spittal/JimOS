# The core's test modules (modules.h; docs/plans/modules-equal.md, phase 4). Never bundled, never in the SDK, never on
# a unit. A row a module: NAME|SOURCE|KIND|CAPABILITIES|ID|SHOWN|DEFINITIONS. NAME is the build's name for it, SOURCE
# its file here (one source may make several modules: a second of a kind for a list to choose between), ID and SHOWN
# what its descriptor and its manifest say (TEST_ID, TEST_NAME), CAPABILITIES separated by commas, DEFINITIONS more
# of the compiler's (a comma between them).
set(JIM_TEST_MODULES
    "tone|tone|synth|expression|test.tone|tone|"
    "tone2|tone|synth|expression|test.tone2|tone 2|"
    "tone_own|tone|synth||test.tone.own|tone own|"   # the same instrument without the capability "expression"
    "tone3|tone|synth|expression|test.tone3|tone 3|"
    "tone4|tone|synth|expression|test.tone4|tone 4|"
    "tone5|tone|synth|expression|test.tone5|tone 5|"
    "tone6|tone|synth|expression|test.tone6|tone 6|"
    "tone7|tone|synth|expression|test.tone7|tone 7|"
    "tone8|tone|synth|expression|test.tone8|tone 8|"
    "tone9|tone|synth|expression|test.tone9|tone 9|"
    "hit|hit|drum|expression|test.hit|hit|"
    "hit2|hit|drum|expression|test.hit2|hit 2|"
    "style|style|synth-expression|expression|test.style|style|"
    "style2|style|synth-expression|expression|test.style2|style 2|"
    "drumstyle|style|drum-expression|expression|test.drumstyle|drum style|TEST_DRUM=1"
    "drumstyle2|style|drum-expression|expression|test.drumstyle2|drum style 2|TEST_DRUM=1"
    "gain|gain|effect||test.gain|gain|"
    "gain2|gain|effect||test.gain2|gain 2|"
    "octave|octave|note||test.octave|octave|"
    "ramp|ramp|modulator||test.ramp|ramp|"
    "feed|feed|input|input|test.feed|feed|"
    "feed2|feed|input|input|test.feed2|feed 2|TEST_ROUTE=JIM_ROUTE_LINE"
    "reel|reel|tape|transport,tracks|test.reel|reel|"
    "reel2|reel|tape|transport,tracks|test.reel2|reel 2|"
    "disc|disc|recorder||test.disc|disc|"
    "disc2|disc|recorder||test.disc2|disc 2|"
    "count|count|utility||test.count|count|"
    "card|card|utility||test.card|card|"
    "desk|desk|mixer|tracks|test.desk|desk|"
    "desk2|desk|mixer|tracks|test.desk2|desk 2|"
    "tick|tick|clock|transport|test.tick|tick|"
    "tick2|tick|clock|transport|test.tick2|tick 2|"
    "trim|trim|master||test.trim|trim|")

# The sets of them a simulator session starts with (`boot seed NAME`: seed-NAME.bin beside jimos-sim), each in the
# order its lists show: "tests", one of each kind a place needs and a second of the kinds with lists; "tests-two",
# for each fixed place two to choose between (tests/live/places); "tests-many", nine instruments for one channel (a
# column longer than the screen).
set(JIM_TEST_SEED_tests tone tone2 hit hit2 style drumstyle gain gain2 octave ramp feed feed2 reel disc count card
    desk tick)
set(JIM_TEST_SEED_tests-two reel reel2 desk desk2 disc disc2 tick tick2 style style2 drumstyle drumstyle2 tone tone2
    hit hit2 feed feed2)
set(JIM_TEST_SEED_tests-many tone tone2 tone3 tone4 tone5 tone6 tone7 tone8 tone9 hit style drumstyle reel desk tick disc
    feed)

set(jim_test_jmods)
foreach(row IN LISTS JIM_TEST_MODULES)
    string(REPLACE "|" ";" f "${row}|")
    list(GET f 0 name)
    list(GET f 1 source)
    list(GET f 2 kind)
    list(GET f 3 capabilities)
    list(GET f 4 id)
    list(GET f 5 shown)
    list(GET f 6 definitions)
    string(REPLACE "," ";" definitions "${definitions}")
    set(definitions "TEST_ID=\"${id}\"" "TEST_NAME=\"${shown}\"" ${definitions})
    set(listed "")
    if(capabilities)
        string(REPLACE "," "\", \"" listed "\"${capabilities}\"")
    endif()
    # its manifest, as a module.json says it
    set(manifest ${CMAKE_CURRENT_BINARY_DIR}/manifest/${name}.json)
    file(CONFIGURE OUTPUT ${manifest} CONTENT "{
  \"schema\": 1,
  \"id\": \"${id}\",
  \"version\": \"1.0.0\",
  \"kind\": \"${kind}\",
  \"abi\": 1,
  \"name\": \"${shown}\",
  \"description\": \"A test module of the core's (tests/modules).\",
  \"license\": \"MIT\",
  \"authors\": [\"JimOS contributors\"],
  \"capabilities\": [${listed}]
}
" @ONLY)
    set(JIM_TEST_MANIFEST_${name} ${manifest} CACHE INTERNAL "the manifest of the test module ${name}")
    # linked into a test or a benchmark of the core (both targets)
    add_library(jim_test_${name} STATIC ${source}.c)
    target_compile_definitions(jim_test_${name} PRIVATE ${definitions})
    target_include_directories(jim_test_${name} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(jim_test_${name} PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)
    if(NOT JIM_TARGET STREQUAL "host")
        continue()
    endif()
    # the simulator's: a library it opens, wrapped as a module file (as platform/sim does for modules/)
    set(entry ${CMAKE_CURRENT_BINARY_DIR}/entry/${name}.c)
    file(CONFIGURE OUTPUT ${entry} CONTENT "/* Generated (tests/modules/CMakeLists.txt): the library's module. */
#include \"modules.h\"
const jim_module *jim_module_entry(void);
const jim_module *jim_module_entry(void)
{
    return &jim_test_${source};
}
" @ONLY)
    add_library(jim_test_sim_${name} MODULE ${source}.c ${entry})
    target_compile_definitions(jim_test_sim_${name} PRIVATE ${definitions})
    target_include_directories(jim_test_sim_${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
        $<TARGET_PROPERTY:jim_engine_api,INTERFACE_INCLUDE_DIRECTORIES>
        $<TARGET_PROPERTY:jim_dsp,INTERFACE_INCLUDE_DIRECTORIES>
        $<TARGET_PROPERTY:jim_ui,INTERFACE_INCLUDE_DIRECTORIES>
        $<TARGET_PROPERTY:jim_gfx,INTERFACE_INCLUDE_DIRECTORIES>)
    set_target_properties(jim_test_sim_${name} PROPERTIES PREFIX "" SUFFIX ".so" OUTPUT_NAME ${name})
    if(APPLE)
        target_link_options(jim_test_sim_${name} PRIVATE -undefined dynamic_lookup)
    else()
        target_link_options(jim_test_sim_${name} PRIVATE -Wl,-Bsymbolic)
    endif()
    # beside jimos-sim: jmod/test/<id>.jmod (a session's `store put`, a run.sh's copy)
    set(out ${PROJECT_BINARY_DIR}/platform/sim/jmod/test/${id}.jmod)
    add_custom_command(OUTPUT ${out}
        COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py host $<TARGET_FILE:jim_test_sim_${name}>
                --manifest ${manifest} --out ${out}
        DEPENDS jim_test_sim_${name} ${manifest} ${PROJECT_SOURCE_DIR}/tools/mkjmod.py VERBATIM)
    set(jim_test_jmod_${name} ${out})
    set(JIM_TEST_SIM_JMOD_${name} ${out} CACHE INTERNAL "the simulator's module file of the test module ${name}")
    list(APPEND jim_test_jmods ${out})
endforeach()

if(JIM_TARGET STREQUAL "host")
    set(seeds)
    foreach(seed tests tests-two tests-many)
        set(files)
        foreach(name IN LISTS JIM_TEST_SEED_${seed})
            list(APPEND files ${jim_test_jmod_${name}})
        endforeach()
        set(out ${PROJECT_BINARY_DIR}/platform/sim/seed-${seed}.bin)
        add_custom_command(OUTPUT ${out}
            COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkseed.py build ${out} ${files}
            DEPENDS ${files} ${PROJECT_SOURCE_DIR}/tools/mkseed.py VERBATIM)
        list(APPEND seeds ${out})
    endforeach()
    add_custom_target(jim_test_seeds ALL DEPENDS ${seeds} ${jim_test_jmods})
endif()
