add_library(jim_engine_collage STATIC collage.c screen.c)
target_include_directories(jim_engine_collage PUBLIC include)
target_link_libraries(jim_engine_collage PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
# The owner, 2026-12-10: "collage and toad, we're gonna do some major reworks on those, so skip those tests." Their
# Blackfin runs (two to three minutes a shard, E328) are left out of --device and --full until the rework lands; the
# host's test (its goldens, its block sizes: under a second) still runs in every check. Remove SKIP_BFIN then (#123).
jim_module_test(test_engine_collage tests/test_engine_collage.c LIBS jim_engine_collage jim_runtime jim_scenarios
                SKIP_BFIN "the owner, 2026-12-10: collage is to be reworked")
