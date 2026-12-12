# The USB in (E212): an input module hearing a computer's sound over USB audio, passed through; its page a scope and
# its gain.
add_library(jim_engine_input_usb STATIC input_usb.c)
target_include_directories(jim_engine_input_usb PUBLIC include)
target_link_libraries(jim_engine_input_usb PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_input_usb tests/test_input_usb.c LIBS jim_engine_input_usb jim_ui)
