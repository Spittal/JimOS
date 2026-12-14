# The metronome (M5, docs/further-reading/plans/m5-time.md): the clock slot's module (JIM_MODULE_CLOCK): the tempo, tap tempo,
# the meter and the click. It draws its own page.
add_library(jim_engine_metronome STATIC metronome.c)
target_include_directories(jim_engine_metronome PUBLIC include)
target_link_libraries(jim_engine_metronome PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`. The
# module runs in the core (the module host, tests/support/module_host.h): six cases, a shard each in the simulator.
# Its session (tests/ui/groove.jss, its goldens beside it) runs with them, among the test modules: `jimos module test
# metronome`.
jim_module_test(test_metronome tests/test_metronome.c LIBS jim_engine_metronome jim_module_host SHARDS_BFIN 6)
