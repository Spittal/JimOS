# jimos-sim: JimOS on this computer, headless (docs/plans/developer-experience.md).
add_executable(jimos-sim main.c png.c probe.c store_host.c)
target_link_libraries(jimos-sim PRIVATE jim_os jim_engine_sub jim_engine_tape jim_engine_drumsynth jim_engine_sampler
                      jim_engine_drumsampler jim_engine_library jim_engine_drive jim_engine_eq jim_engine_sine)
