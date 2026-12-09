# jimos-sim: JimOS on this computer, headless (docs/plans/developer-experience.md).
add_executable(jimos-sim main.c png.c probe.c store_host.c)
target_link_libraries(jimos-sim PRIVATE jim_os jim_engine_gears jim_engine_safearea jim_engine_stack jim_engine_belt jim_engine_toad jim_engine_collage jim_engine_fabric jim_engine_tape jim_engine_drumsynth jim_engine_sampler
                      jim_engine_drumsampler jim_engine_library jim_engine_drive jim_engine_eq jim_engine_sine
                      jim_engine_delay jim_engine_reverb jim_engine_endless jim_engine_arp jim_engine_metronome
                      jim_engine_mixer jim_engine_recorder jim_engine_lfo)
target_link_libraries(jimos-sim PRIVATE jim_engine_opto jim_engine_filter) # E192
target_link_libraries(jimos-sim PRIVATE jim_engine_sink jim_engine_hottub) # the hard-sync and analogue-model synths
target_link_libraries(jimos-sim PRIVATE jim_engine_bricks) # the FM synth
target_link_libraries(jimos-sim PRIVATE jim_engine_fwfft jim_engine_moon) # the spectral effect and the tape echo
target_link_libraries(jimos-sim PRIVATE jim_engine_chef jim_engine_halo) # the band drive and the long reverb
target_link_libraries(jimos-sim PRIVATE jim_engine_input_mic jim_engine_input_line jim_engine_input_usb
                      jim_engine_input_radio) # E212: the inputs as modules

# Module files on the host (ADR 0018): each module as a library the simulator loads while it runs (`module load NAME`,
# `jimos module push --target sim`), in modules/NAME.so beside jimos-sim. Its own sources only: the core's calls (the
# UI kit, the DSP) are the simulator's, as a module file's imports are the core's on the unit. jim_sim_NAME builds one;
# chef's is built with everything (the module file the unit ships, tests/ui/module_file.jss).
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
  if(m STREQUAL "chef")
    add_library(jim_sim_${m} MODULE ${m_sources} ${entry})
  else()
    add_library(jim_sim_${m} MODULE EXCLUDE_FROM_ALL ${m_sources} ${entry})
  endif()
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
    target_link_options(jim_sim_${m} PRIVATE -Wl,-Bsymbolic) # its own descriptor, not the simulator's built-in one
  endif()
endforeach()
# The core's calls a library makes are found in jimos-sim: all of the DSP, the UI kit and drawing linked in (a module
# may call what no built-in one does), and exported.
set_target_properties(jimos-sim PROPERTIES ENABLE_EXPORTS ON)
target_link_libraries(jimos-sim PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,jim_dsp,jim_ui,jim_gfx>")
add_dependencies(jimos-sim jim_sim_chef)
