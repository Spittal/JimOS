# keep (E270): a level with a trim the unit remembers, the storage service's example (ADR 0020; docs/modules.md,
# "storage"). Not in the default set: a module file the owner installs (`jimos module install modules/keep`).
add_library(jim_engine_keep STATIC keep.c)
target_include_directories(jim_engine_keep PUBLIC include)
target_link_libraries(jim_engine_keep PUBLIC jim_engine_api jim_dsp jim_gfx)

jim_module_test(test_keep tests/test_keep.c LIBS jim_engine_keep jim_gfx)
