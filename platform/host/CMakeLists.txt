add_executable(jimos-render render_main.c wav.c)
target_link_libraries(jimos-render PRIVATE jim_engine_sink jim_engine_hottub)
target_link_libraries(jimos-render PRIVATE jim_engine_gears jim_engine_toad jim_engine_collage jim_runtime
                      jim_scenarios)
target_link_libraries(jimos-render PRIVATE jim_engine_bricks)

add_executable(jimos-osc-probe osc_probe.c wav.c)
target_link_libraries(jimos-osc-probe PRIVATE jim_dsp)

# ADR 0011: JimOS's filesystem over a NAND image file (read, and written as the unit would).
add_executable(jimos-yaffs yaffs_main.c ../op1/src/yaffs_fs.c ../op1/src/yaffs_format.c)
target_include_directories(jimos-yaffs PRIVATE ../op1/src)
target_link_libraries(jimos-yaffs PRIVATE jim_engine_api)

add_subdirectory(stage) # the stage (issue #107): the unit drawn around a source's screen, for jimos watch
