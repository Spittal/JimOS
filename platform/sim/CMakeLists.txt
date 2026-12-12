# jimos-sim: JimOS on this computer, headless (docs/plans/developer-experience.md).
# ADR 0018: no module is linked in, as none is into the unit's image. Every module is a file: the module built as a host
# library, wrapped as a module file (tools/mkjmod.py host: the .jmod header, machine 1), and the bundled set gathered
# into seed.bin (tools/mkseed.py), which the simulator seeds into its store's modules folder at start, as the unit does
# with the set its image carries. The probe module (probe.c) is the simulator's own test fixture, not a module.
add_executable(jimos-sim main.c png.c probe.c store_host.c)
target_link_libraries(jimos-sim PRIVATE jim_os)

# Each module as a library the simulator opens (modules/NAME.so beside jimos-sim: `module load NAME`, `jimos module push
# --target sim`), and as a module file (jmod/ID.jmod). Its own sources only: the core's calls (the UI kit, the DSP) are
# the simulator's, as a module file's imports are the core's on the unit.
set(jim_sim_jmods)
file(GLOB jim_sim_module_dirs LIST_DIRECTORIES true ${PROJECT_SOURCE_DIR}/modules/*)
foreach(dir ${jim_sim_module_dirs})
  get_filename_component(m ${dir} NAME)
  if(NOT TARGET jim_engine_${m})
    continue()
  endif()
  get_target_property(m_sources jim_engine_${m} SOURCES)
  get_target_property(m_dir jim_engine_${m} SOURCE_DIR)
  list(TRANSFORM m_sources PREPEND ${m_dir}/)
  set(entry ${CMAKE_CURRENT_BINARY_DIR}/module_entry/${m}.c)
  file(CONFIGURE OUTPUT ${entry} CONTENT "/* Generated (platform/sim/CMakeLists.txt): the library's module. */
#include \"jim/module.h\"
extern const jim_module jim_engine_${m};
const jim_module *jim_module_entry(void);
const jim_module *jim_module_entry(void)
{
    return &jim_engine_${m};
}
")
  add_library(jim_sim_${m} MODULE ${m_sources} ${entry})
  target_include_directories(jim_sim_${m} PRIVATE ${m_dir}/include
    $<TARGET_PROPERTY:jim_engine_api,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:jim_dsp,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:jim_ui,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:jim_gfx,INTERFACE_INCLUDE_DIRECTORIES>)
  set_target_properties(jim_sim_${m} PROPERTIES PREFIX "" SUFFIX ".so" OUTPUT_NAME ${m}
                        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/modules)
  if(APPLE)
    target_link_options(jim_sim_${m} PRIVATE -undefined dynamic_lookup)
  else()
    target_link_options(jim_sim_${m} PRIVATE -Wl,-Bsymbolic)
  endif()
  file(READ ${dir}/module.json m_json)
  string(JSON m_id GET "${m_json}" id)
  set(out ${CMAKE_CURRENT_BINARY_DIR}/jmod/${m_id}.jmod)
  add_custom_command(OUTPUT ${out}
    COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py host $<TARGET_FILE:jim_sim_${m}> --manifest ${dir}/module.json
            --out ${out}
    DEPENDS jim_sim_${m} ${dir}/module.json ${PROJECT_SOURCE_DIR}/tools/mkjmod.py VERBATIM)
  set(jim_sim_jmod_${m} ${out})
  set(jim_sim_id_${m} ${m_id})
  list(APPEND jim_sim_jmods ${out})
endforeach()

# The bundled set, as an image carries it (ADR 0018): seed.bin beside jimos-sim, in JIM_BUNDLED_MODULES' order.
set(jim_sim_seed_files)
foreach(m IN LISTS JIM_BUNDLED_MODULES)
  list(APPEND jim_sim_seed_files ${jim_sim_jmod_${m}})
endforeach()
set(seed ${CMAKE_CURRENT_BINARY_DIR}/seed.bin)
add_custom_command(OUTPUT ${seed}
  COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkseed.py build ${seed} ${jim_sim_seed_files}
  DEPENDS ${jim_sim_seed_files} ${PROJECT_SOURCE_DIR}/tools/mkseed.py VERBATIM)

# The seed rules' session (tests/ui/seed_rules.jss): two versions of a small set. "old": drive, delay, chef and eq at
# 1.0.0. "new": drive 1.0.1, delay 1.0.1, chef 1.0.1, eq as before, and halo, an id "old" never had. And chef 2.0.0, a
# file of the owner's to put in chef's place.
set(jim_sim_test_jmods)
function(jim_sim_test_jmod m version)
  set(out ${CMAKE_CURRENT_BINARY_DIR}/jmod/test/${m}-${version}.jmod)
  set(manifest ${PROJECT_SOURCE_DIR}/modules/${m}/module.json)
  if(ARGC GREATER 2) # another manifest for the same code (a file declaring other capabilities)
    set(manifest ${ARGV2})
  endif()
  add_custom_command(OUTPUT ${out}
    COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py host $<TARGET_FILE:jim_sim_${m}>
            --manifest ${manifest} --version ${version} --out ${out}
    DEPENDS jim_sim_${m} ${manifest} ${PROJECT_SOURCE_DIR}/tools/mkjmod.py VERBATIM)
  set(jim_sim_test_${m}_${version} ${out} PARENT_SCOPE)
endfunction()
# And, for the services' sessions (ADR 0020), other versions of files to push over the bundled set's: metronome
# 1.0.1 (tests/ui/services_isolated.jss: the transport) and drive 3.0.0, whose manifest there declares "screen-set".
# For tests/ui/privileges.jss (E276, E288): the status utility and the drive, each under a manifest that declares
# privileges without needing to.
foreach(v drive:1.0.0 drive:1.0.1 delay:1.0.0 delay:1.0.1 chef:1.0.0 chef:1.0.1 chef:2.0.0 eq:1.0.0 halo:1.0.0
        metronome:1.0.1)
  string(REPLACE ":" ";" mv ${v})
  list(GET mv 0 m)
  list(GET mv 1 version)
  jim_sim_test_jmod(${m} ${version})
  list(APPEND jim_sim_test_jmods ${jim_sim_test_${m}_${version}})
endforeach()
jim_sim_test_jmod(drive 3.0.0 ${PROJECT_SOURCE_DIR}/tests/ui/data/drive_screen_set.json)
list(APPEND jim_sim_test_jmods ${jim_sim_test_drive_3.0.0})
jim_sim_test_jmod(status 9.0.0 ${PROJECT_SOURCE_DIR}/tests/ui/data/status_privileged.json)
list(APPEND jim_sim_test_jmods ${jim_sim_test_status_9.0.0})
jim_sim_test_jmod(drive 4.0.0 ${PROJECT_SOURCE_DIR}/tests/ui/data/drive_privileged.json)
list(APPEND jim_sim_test_jmods ${jim_sim_test_drive_4.0.0})
# For tests/ui/expression.jss (E283): bricks under a manifest that doesn't declare "expression".
jim_sim_test_jmod(bricks 9.0.0 ${PROJECT_SOURCE_DIR}/tests/ui/data/bricks_own_style.json)
list(APPEND jim_sim_test_jmods ${jim_sim_test_bricks_9.0.0})
# For tests/live/places (the saved setup decides which module fills a fixed place): a second module of each kind the
# repository has one of, so a place has two to choose between. Each is the module's own code under another id and
# name ("tape two", test.twin.tape), in jmod/test/twin/; never bundled.
function(jim_sim_twin m)
  get_target_property(m_sources jim_engine_${m} SOURCES)
  get_target_property(m_dir jim_engine_${m} SOURCE_DIR)
  list(TRANSFORM m_sources PREPEND ${m_dir}/)
  file(READ ${m_dir}/module.json json)
  string(JSON name GET "${json}" name)
  string(JSON json SET "${json}" id "\"test.twin.${m}\"")
  string(JSON json SET "${json}" name "\"${name} two\"")
  set(manifest ${CMAKE_CURRENT_BINARY_DIR}/module_entry/twin_${m}.json)
  file(CONFIGURE OUTPUT ${manifest} CONTENT "${json}" @ONLY)
  set(entry ${CMAKE_CURRENT_BINARY_DIR}/module_entry/twin_${m}.c)
  file(CONFIGURE OUTPUT ${entry} CONTENT "/* Generated (platform/sim/CMakeLists.txt): the module under another id. */
#include \"jim/module.h\"
extern const jim_module jim_engine_${m};
static jim_module twin;
const jim_module *jim_module_entry(void);
const jim_module *jim_module_entry(void)
{
    twin = jim_engine_${m};
    twin.id = \"test.twin.${m}\";
    twin.name = \"${name} two\";
    return &twin;
}
" @ONLY)
  add_library(jim_sim_twin_${m} MODULE ${m_sources} ${entry})
  target_include_directories(jim_sim_twin_${m} PRIVATE ${m_dir}/include
    $<TARGET_PROPERTY:jim_engine_api,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:jim_dsp,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:jim_ui,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:jim_gfx,INTERFACE_INCLUDE_DIRECTORIES>)
  set_target_properties(jim_sim_twin_${m} PROPERTIES PREFIX "" SUFFIX ".so" OUTPUT_NAME twin_${m}
                        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/modules)
  if(APPLE)
    target_link_options(jim_sim_twin_${m} PRIVATE -undefined dynamic_lookup)
  else()
    target_link_options(jim_sim_twin_${m} PRIVATE -Wl,-Bsymbolic)
  endif()
  set(out ${CMAKE_CURRENT_BINARY_DIR}/jmod/test/twin/test.twin.${m}.jmod)
  add_custom_command(OUTPUT ${out}
    COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py host $<TARGET_FILE:jim_sim_twin_${m}> --manifest ${manifest}
            --out ${out}
    DEPENDS jim_sim_twin_${m} ${manifest} ${PROJECT_SOURCE_DIR}/tools/mkjmod.py VERBATIM)
  set(jim_sim_twin_jmod_${m} ${out} PARENT_SCOPE)
endfunction()
foreach(m tape mixer recorder metronome playstyle drumstyle)
  jim_sim_twin(${m})
  list(APPEND jim_sim_test_jmods ${jim_sim_twin_jmod_${m}})
endforeach()
# Their set, "places": for each fixed place two modules of its kind, the repository's own first.
set(seed_places ${CMAKE_CURRENT_BINARY_DIR}/seed-places.bin)
set(places_files)
foreach(m tape mixer recorder metronome playstyle drumstyle)
  list(APPEND places_files ${jim_sim_jmod_${m}} ${jim_sim_twin_jmod_${m}})
endforeach()
foreach(m gears toad drumsynth drumsampler input_mic input_line)
  list(APPEND places_files ${jim_sim_jmod_${m}})
endforeach()
add_custom_command(OUTPUT ${seed_places}
  COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkseed.py build ${seed_places} ${places_files}
  DEPENDS ${places_files} ${PROJECT_SOURCE_DIR}/tools/mkseed.py VERBATIM)
set(seed_old ${CMAKE_CURRENT_BINARY_DIR}/seed-old.bin)
set(seed_new ${CMAKE_CURRENT_BINARY_DIR}/seed-new.bin)
set(old_files ${jim_sim_test_drive_1.0.0} ${jim_sim_test_delay_1.0.0} ${jim_sim_test_chef_1.0.0} ${jim_sim_test_eq_1.0.0})
set(new_files ${jim_sim_test_drive_1.0.1} ${jim_sim_test_delay_1.0.1} ${jim_sim_test_chef_1.0.1} ${jim_sim_test_eq_1.0.0}
    ${jim_sim_test_halo_1.0.0})
add_custom_command(OUTPUT ${seed_old}
  COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkseed.py build ${seed_old} ${old_files}
  DEPENDS ${old_files} ${PROJECT_SOURCE_DIR}/tools/mkseed.py VERBATIM)
add_custom_command(OUTPUT ${seed_new}
  COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkseed.py build ${seed_new} ${new_files}
  DEPENDS ${new_files} ${PROJECT_SOURCE_DIR}/tools/mkseed.py VERBATIM)

add_custom_target(jim_sim_seed ALL DEPENDS ${seed} ${seed_old} ${seed_new} ${seed_places} ${jim_sim_jmods} ${jim_sim_test_jmods})
add_dependencies(jimos-sim jim_sim_seed jim_test_seeds) # and the test modules' sets (tests/modules)

# The core's calls a library makes are found in jimos-sim: all of the DSP, the UI kit and drawing linked in (a module
# may call what no other does), and exported.
set_target_properties(jimos-sim PROPERTIES ENABLE_EXPORTS ON)
target_link_libraries(jimos-sim PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,jim_dsp,jim_ui,jim_gfx>")
