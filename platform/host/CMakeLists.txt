add_executable(jimos-render render_main.c wav.c)
target_link_libraries(jimos-render PRIVATE jim_engine_sine jim_engine_sub jim_engine_sub_blep4 jim_runtime
                      jim_scenarios)

add_executable(jimos-osc-probe osc_probe.c wav.c)
target_link_libraries(jimos-osc-probe PRIVATE jim_dsp)

# M7 (docs/plans/m7-full-hardware.md): the unit's YAFFS2 reader over an op1emu NAND image, read only.
add_executable(jimos-yaffs yaffs_main.c ../op1/src/yaffs_read.c ../op1/src/yaffs_write.c)
target_include_directories(jimos-yaffs PRIVATE ../op1/src)
target_link_libraries(jimos-yaffs PRIVATE jim_engine_api)
