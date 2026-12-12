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

# One more file of a module here, for the stack utility's own session (tests/ui/stack_runs.jss): the drive under a
# manifest that declares privileges without needing to. The files the core's sessions push, and their sets, are the
# test modules' (tests/modules/CMakeLists.txt).
set(jim_sim_test_drive ${CMAKE_CURRENT_BINARY_DIR}/jmod/test/drive-4.0.0.jmod)
add_custom_command(OUTPUT ${jim_sim_test_drive}
  COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkjmod.py host $<TARGET_FILE:jim_sim_drive>
          --manifest ${PROJECT_SOURCE_DIR}/tests/ui/data/drive_privileged.json --version 4.0.0 --out ${jim_sim_test_drive}
  DEPENDS jim_sim_drive ${PROJECT_SOURCE_DIR}/tests/ui/data/drive_privileged.json ${PROJECT_SOURCE_DIR}/tools/mkjmod.py
  VERBATIM)

add_custom_target(jim_sim_seed ALL DEPENDS ${seed} ${jim_sim_jmods} ${jim_sim_test_drive})
add_dependencies(jimos-sim jim_sim_seed jim_test_seeds) # and the test modules' sets (tests/modules)

# The core's calls a library makes are found in jimos-sim: all of the DSP, the UI kit and drawing linked in (a module
# may call what no other does), and exported.
set_target_properties(jimos-sim PROPERTIES ENABLE_EXPORTS ON)
target_link_libraries(jimos-sim PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,jim_dsp,jim_ui,jim_gfx>")
