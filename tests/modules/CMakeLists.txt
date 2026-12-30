# The core's test modules (modules.h; issue #57, phase 4). Never bundled, never on a unit; the SDK
# carries their simulator files, for a module's sessions to run among (tools/jimos_sdk.py). A row a module: NAME|SOURCE|KIND|CAPABILITIES|ID|SHOWN|DEFINITIONS. NAME is the build's name for it, SOURCE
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
    "gain3|gain|effect||test.gain3|gain 3|"
    "gain4|gain|effect||test.gain4|gain 4|"
    "gain5|gain|effect||test.gain5|gain 5|"
    "pluck|pluck|synth|expression|test.pluck|pluck|"
    "bar|bar|synth||test.bar|bar|"
    "chorus|chorus|effect||test.chorus|chorus|"
    "fold|fold|effect||test.fold|fold|"
    "octave|octave|note||test.octave|octave|"
    "ramp|ramp|modulator||test.ramp|ramp|"
    "feed|feed|input|input,usb-out|test.feed|feed|"
    "feed2|feed|input|input,usb-out|test.feed2|feed 2|TEST_ROUTE=JIM_ROUTE_LINE"
    "feed3|feed|input|input,usb-out|test.feed3|feed 3|"
    "reel|reel|multitrack|transport,tracks,history|test.reel|reel|"
    "reel2|reel|multitrack|transport,tracks|test.reel2|reel 2|"
    "reel_hum|reel|multitrack|transport,tracks|test.reel.hum|reel hum|TEST_HUM=1"   # track 1 sounds while it runs
    "reel_pairs|reel|multitrack|transport,tracks|test.reel.pairs|reel pairs|TEST_PAIRS=1"   # eight tracks that link in pairs
    "reel_noise|reel|multitrack|transport,tracks|test.reel.noise|reel noise|TEST_NOISE=1"   # four tracks that sound
    "take|take|synth||test.take|take|"   # an instrument that takes a sample
    "hand|hand|input|input,samples|test.hand|hand|"   # an input that hands a sample over
    "disc|disc|recorder||test.disc|disc|"
    "disc2|disc|recorder||test.disc2|disc 2|"
    "count|count|utility||test.count|count|"
    "card|card|utility||test.card|card|"
    "gallery|gallery|utility||test.gallery|gallery|"   # the UI kit's widgets, a page each (tests/ui/gallery.jss)
    "desk|desk|mixer|tracks|test.desk|desk|"
    "desk2|desk|mixer|tracks|test.desk2|desk 2|"
    "tick|tick|clock|transport|test.tick|tick|"
    "tick2|tick|clock|transport|test.tick2|tick 2|"
    "trim|trim|master||test.trim|trim|"
    # the lists' order (tests/order): a number in a name counts as a number ("tone 2" before "tone 10"), a letter's
    # case doesn't ("Gain 1b" between "gain" and "gain 2"), and two of one name go by their ids
    "tone10|tone|synth|expression|test.tone10|tone 10|"
    "gain_cased|gain|effect||test.gain.cased|Gain 1b|"
    "gain_named|gain|effect||test.gain.named|gain|")

# The sets of them a simulator session starts with (`boot seed NAME`: seed-NAME.bin beside jimos-sim). The order a
# set is written in decides nothing (ADR 0018: every list of modules is by name, and the first of a list fills its
# place on a fresh load): "tests", one of each kind a place needs and a second of the kinds with lists; "tests-two",
# for each fixed place two to choose between (tests/live/places); "tests-many", nine instruments for one channel (a
# column longer than the screen); "order-a" and "order-b", one set of modules written in two orders (tests/order: the
# same lists and the same filled places from both). The modules in no set (reel hum, reel pairs, reel noise, take,
# hand, the further ones of a kind) are loaded by the session that needs one: `module load
# build:jmod/test/<id>.jmod` (a C test: the module host's jim_host_install).
set(JIM_TEST_SEED_tests tone tone2 hit hit2 style drumstyle gain gain2 octave ramp feed feed2 reel disc count card
    desk tick)
set(JIM_TEST_SEED_tests-two reel reel2 desk desk2 disc disc2 tick tick2 style style2 drumstyle drumstyle2 tone tone2
    hit hit2 feed feed2)
set(JIM_TEST_SEED_tests-many tone tone2 tone3 tone4 tone5 tone6 tone7 tone8 tone9 hit style drumstyle reel desk tick disc
    feed)
set(JIM_TEST_SEED_order-a tone tone2 tone10 hit hit2 style style2 drumstyle drumstyle2 gain gain_cased gain_named gain2
    octave ramp feed feed2 feed3 reel reel2 disc disc2 count card desk desk2 tick tick2 trim)
set(JIM_TEST_SEED_order-b trim tick2 desk2 card disc2 reel2 feed3 feed2 ramp gain2 gain_named drumstyle2 style2 hit2
    tone10 tone2 tick desk count disc reel feed octave gain_cased gain drumstyle style hit tone)

# A manifest, as a module.json says it: `more` is further members (a line each, ending in a comma).
function(jim_test_manifest out id kind shown capabilities more)
    set(listed "")
    if(capabilities)
        string(REPLACE "," "\", \"" listed "\"${capabilities}\"")
    endif()
    file(CONFIGURE OUTPUT ${out} CONTENT "{
  \"schema\": 1,
  \"id\": \"${id}\",
  \"version\": \"1.0.0\",
  \"kind\": \"${kind}\",
  \"abi\": 1,
  \"name\": \"${shown}\",
  \"description\": \"A test module of the core's (tests/modules).\",
  \"license\": \"MIT\",
  \"authors\": [\"JimOS contributors\"],
  ${more}\"capabilities\": [${listed}]
}
" @ONLY)
endfunction()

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
    set(manifest ${CMAKE_CURRENT_BINARY_DIR}/manifest/${name}.json)
    jim_test_manifest(${manifest} "${id}" "${kind}" "${shown}" "${capabilities}" "")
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
    set(jim_test_id_${name} ${id})
    set(jim_test_kind_${name} ${kind})
    set(jim_test_shown_${name} ${shown})
    set(JIM_TEST_SIM_JMOD_${name} ${out} CACHE INTERNAL "the simulator's module file of the test module ${name}")
    list(APPEND jim_test_jmods ${out})
endforeach()

if(JIM_TARGET STREQUAL "host")
    # Other files of the same modules, for the sessions about module files: jmod/test/<id>-<version>.jmod, the same
    # code at another version, and where a row says so under a manifest declaring other capabilities or privileges.
    # A row: NAME|VERSION|CAPABILITIES|MORE.
    #   seed_rules.jss: gain, gain 2 and gain 3 at 1.0.1, and a gain 3 of the owner's at 2.0.0
    #   module_file.jss: gain at 1.1.0, pushed over the folder's
    #   services_isolated.jss: tick at 1.0.1 (the transport), gain at 3.0.0 declaring "screen-set"
    #   privileges.jss: card at 9.0.0 and gain at 4.0.0, each declaring privileges it doesn't need
    foreach(row "gain|1.0.1||" "gain2|1.0.1||" "gain3|1.0.1||" "gain3|2.0.0||" "gain|1.1.0||" "tick|1.0.1|transport|"
            "gain|3.0.0|screen,screen-set|" "card|9.0.0|power,time,input,output,transport,screen,system|privileged"
            "gain|4.0.0||privileged")
        string(REPLACE "|" ";" f "${row}|")
        list(GET f 0 name)
        list(GET f 1 version)
        list(GET f 2 capabilities)
        list(GET f 3 more)
        if(more STREQUAL "privileged")
            set(more "\"privileged\": true,\n  ")
        endif()
        set(manifest ${CMAKE_CURRENT_BINARY_DIR}/manifest/${name}-${version}.json)
        jim_test_manifest(${manifest} "${jim_test_id_${name}}" "${jim_test_kind_${name}}" "${jim_test_shown_${name}}"
                          "${capabilities}" "${more}")
        set(out ${PROJECT_BINARY_DIR}/platform/sim/jmod/test/${jim_test_id_${name}}-${version}.jmod)
        add_custom_command(OUTPUT ${out}
            COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py host $<TARGET_FILE:jim_test_sim_${name}>
                    --manifest ${manifest} --version ${version} --out ${out}
            DEPENDS jim_test_sim_${name} ${manifest} ${PROJECT_SOURCE_DIR}/tools/mkjmod.py VERBATIM)
        set(jim_test_jmod_${name}_${version} ${out})
        list(APPEND jim_test_jmods ${out})
    endforeach()
    # The seed rules' two sets: "tests-old" has four effects at 1.0.0; "tests-new" has three of them at 1.0.1, the
    # fourth as before, and a fifth that "tests-old" never had.
    set(JIM_TEST_SEED_tests-old gain gain2 gain3 gain4)
    set(JIM_TEST_SEED_tests-new gain_1.0.1 gain2_1.0.1 gain3_1.0.1 gain4 gain5)
    set(seeds)
    foreach(seed tests tests-two tests-many tests-old tests-new order-a order-b)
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
    # Room for 128 isolated modules (JIM_ISOLATED_MAX; tests/ui/modules_many.jss): the set "many" is the set "tests"
    # and 110 more made here, each one source of the test modules built again under another id and name (60 effects
    # "fx 1" to "fx 60", 30 synths, 20 utilities), 128 in all; "over" is one more, for the 129th. The simulator's
    # files only, in jmod/many: no other test links them, and the SDK doesn't carry them.
    set(many_files)
    foreach(name IN LISTS JIM_TEST_SEED_tests)
        list(APPEND many_files ${jim_test_jmod_${name}})
    endforeach()
    set(many_rows "over|gain|effect||1")
    foreach(group "fx|gain|effect||60" "syn|tone|synth|expression|30" "util|count|utility||20")
        string(REPLACE "|" ";" g "${group}")
        list(GET g 4 count)
        foreach(i RANGE 1 ${count})
            list(APPEND many_rows "${group}|${i}")
        endforeach()
    endforeach()
    foreach(row IN LISTS many_rows)
        string(REPLACE "|" ";" f "${row}|")
        list(GET f 0 group)
        list(GET f 1 source)
        list(GET f 2 kind)
        list(GET f 3 capabilities)
        list(GET f 5 i)
        if(group STREQUAL "over")
            set(name many_over)
            set(id test.many.over)
            set(shown "over")
        else()
            set(name many_${group}${i})
            set(id test.many.${group}${i})
            set(shown "${group} ${i}")
        endif()
        set(manifest ${CMAKE_CURRENT_BINARY_DIR}/manifest/${name}.json)
        jim_test_manifest(${manifest} "${id}" "${kind}" "${shown}" "${capabilities}" "")
        set(entry ${CMAKE_CURRENT_BINARY_DIR}/entry/${source}.c) # the source's entry, written above
        add_library(jim_test_sim_${name} MODULE ${source}.c ${entry})
        target_compile_definitions(jim_test_sim_${name} PRIVATE "TEST_ID=\"${id}\"" "TEST_NAME=\"${shown}\"")
        target_include_directories(jim_test_sim_${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
            $<TARGET_PROPERTY:jim_engine_api,INTERFACE_INCLUDE_DIRECTORIES>
            $<TARGET_PROPERTY:jim_dsp,INTERFACE_INCLUDE_DIRECTORIES>
            $<TARGET_PROPERTY:jim_ui,INTERFACE_INCLUDE_DIRECTORIES>
            $<TARGET_PROPERTY:jim_gfx,INTERFACE_INCLUDE_DIRECTORIES>)
        set_target_properties(jim_test_sim_${name} PROPERTIES PREFIX "" SUFFIX ".so" OUTPUT_NAME ${name}
            LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/many)
        if(APPLE)
            target_link_options(jim_test_sim_${name} PRIVATE -undefined dynamic_lookup)
        else()
            target_link_options(jim_test_sim_${name} PRIVATE -Wl,-Bsymbolic)
        endif()
        set(out ${PROJECT_BINARY_DIR}/platform/sim/jmod/many/${id}.jmod)
        add_custom_command(OUTPUT ${out}
            COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py host $<TARGET_FILE:jim_test_sim_${name}>
                    --manifest ${manifest} --out ${out}
            DEPENDS jim_test_sim_${name} ${manifest} ${PROJECT_SOURCE_DIR}/tools/mkjmod.py VERBATIM)
        list(APPEND jim_test_jmods ${out})
        if(NOT group STREQUAL "over")
            list(APPEND many_files ${out})
        endif()
    endforeach()
    set(out ${PROJECT_BINARY_DIR}/platform/sim/seed-many.bin)
    add_custom_command(OUTPUT ${out}
        COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkseed.py build ${out} ${many_files}
        DEPENDS ${many_files} ${PROJECT_SOURCE_DIR}/tools/mkseed.py VERBATIM)
    list(APPEND seeds ${out})
    add_custom_target(jim_test_seeds ALL DEPENDS ${seeds} ${jim_test_jmods})
endif()
