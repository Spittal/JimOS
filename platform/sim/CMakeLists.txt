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
