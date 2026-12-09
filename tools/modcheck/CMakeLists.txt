# jimos-modcheck (host only; E250): the loader's check of a module file (core/os/src/modfile.c), run on this computer,
# for tools/test_modcheck.py: the unit's answer to a deliberately bad file, without the unit.
add_executable(jimos-modcheck modcheck.c)
target_link_libraries(jimos-modcheck PRIVATE jim_os)
