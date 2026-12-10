# trim (E300): a level on the master after its effects, the example and the test fixture of the type
# master-secondary (ADR 0020, section 3; docs/modules.md): mixer mode's T2. Not in the default set: nothing ships in
# that place (the owner, 2026-12-09); `jimos module install modules/trim` puts it on a unit.
add_library(jim_engine_trim STATIC trim.c)
target_include_directories(jim_engine_trim PUBLIC include)
target_link_libraries(jim_engine_trim PUBLIC jim_engine_api jim_dsp)

jim_module_test(test_trim tests/test_trim.c LIBS jim_engine_trim)
