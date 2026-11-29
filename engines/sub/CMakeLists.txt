add_library(jim_engine_sub STATIC sub.c)
target_include_directories(jim_engine_sub PUBLIC include)
target_link_libraries(jim_engine_sub PUBLIC jim_engine_api jim_dsp)

# A mono build of the same source, so the benchmark can measure what the
# stereo spread costs.
add_library(jim_engine_sub_mono STATIC sub.c)
target_include_directories(jim_engine_sub_mono PUBLIC include)
target_compile_definitions(jim_engine_sub_mono PRIVATE JIM_SUB_MONO=1 JIM_SUB_DESCRIPTOR=jim_engine_sub_mono)
target_link_libraries(jim_engine_sub_mono PUBLIC jim_engine_api jim_dsp)

# 4-point polyBLEP oscillators (E13): measured against the default before
# deciding which the engine uses.
add_library(jim_engine_sub_blep4 STATIC sub.c)
target_include_directories(jim_engine_sub_blep4 PUBLIC include)
target_compile_definitions(jim_engine_sub_blep4 PRIVATE JIM_SUB_BLEP4=1 JIM_SUB_DESCRIPTOR=jim_engine_sub_blep4)
target_link_libraries(jim_engine_sub_blep4 PUBLIC jim_engine_api jim_dsp)
