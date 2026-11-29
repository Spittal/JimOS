# JimOS images for the OP-1's processor. EMULATOR ONLY until the emulator gate
# exists (SAFETY.md S5): no tool in this repository writes an image to a device.
# panel.c and twi.c are the guarded drivers of SAFETY.md S8 and S4.
add_library(jim_platform_op1 OBJECT src/crt0.S src/op1_display.c panel.c twi.c)
target_include_directories(jim_platform_op1 PUBLIC include)

# jimos-emu-hello (E14): boots in op1emu, draws, and renders the sub engine.
add_executable(jimos-emu-hello src/hello.c $<TARGET_OBJECTS:jim_platform_op1>)
target_include_directories(jimos-emu-hello PRIVATE include)
target_link_libraries(jimos-emu-hello PRIVATE jim_engine_sub jim_runtime jim_scenarios gcc)
target_link_options(jimos-emu-hello PRIVATE -T ${CMAKE_CURRENT_SOURCE_DIR}/op1.ld -Wl,--no-warn-rwx-segments)
set_target_properties(jimos-emu-hello PROPERTIES SUFFIX ".elf" LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/op1.ld)
add_custom_command(TARGET jimos-emu-hello POST_BUILD
    COMMAND python3 -I ${PROJECT_SOURCE_DIR}/tools/mkldr.py build
            $<TARGET_FILE:jimos-emu-hello> ${CMAKE_CURRENT_BINARY_DIR}/jimos-emu-hello.ldr
    VERBATIM)
