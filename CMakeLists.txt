cmake_minimum_required(VERSION 3.24)
project(jimos VERSION 0.0.1 LANGUAGES C ASM)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(JIM_WERROR "Treat warnings as errors" OFF)

if(CMAKE_SYSTEM_PROCESSOR STREQUAL "bfin")
    set(JIM_TARGET bfin-sim)
else()
    set(JIM_TARGET host)
endif()
message(STATUS "JimOS target: ${JIM_TARGET}")

add_compile_options(-Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
if(JIM_WERROR)
    add_compile_options(-Werror)
endif()
if(JIM_TARGET STREQUAL "bfin-sim")
    # E200: each unit's call graph (a .ci beside its object) for tools/check_stack.py, the stack's worst case. It
    # changes no code: jimos-os.ldr built with and without it was byte-identical (2026-12-08, GCC 14.2); check again
    # when the compiler changes.
    add_compile_options($<$<COMPILE_LANGUAGE:C>:-fcallgraph-info=su>)
endif()

enable_testing()

# Layers, lowest first. Each may depend only on layers above it in this list;
# tools/check_layers.py enforces the same rule on #include lines.
add_subdirectory(core/dsp)        # fixed-point DSP, no dependencies
add_subdirectory(core/engine)     # the module ABI (header only, ADR 0007)
add_subdirectory(core/runtime)    # drives engines through event timelines
add_subdirectory(scenarios)       # shared test and benchmark inputs
# The built-in modules, one folder each as a module developer's (docs/modules.md): sources, include/, module.json and
# tests/ (jim_module_test, cmake/jim_module.cmake; the tests are made in tests/CMakeLists.txt, after the platform).
include(cmake/jim_module.cmake)
add_subdirectory(modules/sine)    # instruments
add_subdirectory(modules/gears)   # the subtractive synth with backlash (E154)
add_subdirectory(modules/belt)    # the granular synth (prototype)
add_subdirectory(modules/toad)    # the formant synth (prototype)
add_subdirectory(modules/collage) # the oscillator cluster (prototype)
add_subdirectory(modules/fabric)  # the wavetable synth (prototype)
add_subdirectory(modules/sink)    # the hard-sync synth
add_subdirectory(modules/hottub)  # the analogue-model synth with lo-fi
add_subdirectory(modules/bricks)  # the FM synth: four operators as bricks
add_subdirectory(modules/tape)  # the tape (M4.7, tape.md)
add_subdirectory(modules/drive)   # effects: the drive (M4.3)
add_subdirectory(modules/keep)    # a level with a trim kept in its own folder: the storage service's example (E270)
add_subdirectory(modules/eq)
add_subdirectory(modules/delay)   # M5: the delay and the reverb (docs/plans/m5-effects.md)
add_subdirectory(modules/reverb)
add_subdirectory(modules/opto)     # the optical leveller and the multimode filter (E19x-optofilter)
add_subdirectory(modules/filter)
add_subdirectory(modules/fwfft)   # the spectral effect (FWFFT)
add_subdirectory(modules/moon)    # the tape echo (Moon)
add_subdirectory(modules/chef)    # the four-band saturator
add_subdirectory(modules/halo)    # the lush reverb with a shimmer
add_subdirectory(modules/volume)  # E345: the utility effect: gain, balance, width, polarity
add_subdirectory(modules/lfo)     # M5: the LFO, a modulator
add_subdirectory(modules/follower) # E356: the follower, a modulator moved by a level (the levels service)
add_subdirectory(modules/drumsynth)
add_subdirectory(modules/sampler)   # M5: the sampler and the drum sampler (m5-sampler.md)
add_subdirectory(modules/drumsampler)
add_subdirectory(modules/playstyle) # E283: the expression pages (T2): the synth's voice, the drum's envelope
add_subdirectory(modules/drumstyle)
add_subdirectory(modules/library)   # the sample library's input module (ADR 0009)
add_subdirectory(modules/input_mic)   # E212: the inputs as modules: the mic, the line in, a computer's sound, the radio
add_subdirectory(modules/input_line)
add_subdirectory(modules/input_usb)
add_subdirectory(modules/input_radio)
add_subdirectory(modules/endless)   # note effects: the sequencers (M5, m5-time.md)
add_subdirectory(modules/arp)
add_subdirectory(modules/twin)     # E344: two pattern sequencers, picked from the keyboard's halves
add_subdirectory(modules/chord)   # each note with notes added
add_subdirectory(modules/key)     # each note moved into a key
add_subdirectory(modules/metronome) # the clock slot's module (M5)
add_subdirectory(modules/mixer)   # the mixer slot (M5, m5-mix.md)
add_subdirectory(modules/recorder) # the recorder slot: one recording of the master (m5-mix.md)
add_subdirectory(modules/safearea) # utilities (ABI 7 amendment): the safe-area finder, the stack
add_subdirectory(modules/stack)
add_subdirectory(modules/clock)   # E278: the unit's date and time, shown and set (the time-set service)
add_subdirectory(modules/status)  # ADR 0020: the example of the services, a utility; not in the default set
add_subdirectory(modules/trim)    # E300: the example of the master type; not in the default set
add_subdirectory(modules/swell)   # E296: the example of a second synth expression (its own curve); not in the default set
add_subdirectory(modules/wheel)   # E313: the example of the midi service (a master module, a page only); not in the default set
add_subdirectory(modules/beat)    # E336: the scaffold's clock, the second clock tests/ui/clocks.jss chooses; not in the default set
# ADR 0018: the default set: the modules an image (and the simulator) carries as files and seeds into the storage's
# modules folder, in the order the lists show them (each kind's list keeps this order: the synths, the drum's, the
# effects, the note effects, the inputs, the rest). No module is linked into an image.
set(JIM_DEFAULT_MODULES
    gears sine sampler belt toad collage fabric sink hottub bricks drumsynth drumsampler playstyle drumstyle
    drive eq delay reverb opto filter fwfft moon chef halo volume endless arp twin chord key
    input_mic input_line input_usb input_radio library lfo follower tape recorder safearea stack clock mixer metronome)
add_subdirectory(core/gfx)        # drawing: canvas, rectangles, text
add_subdirectory(core/hal)        # the hardware layer's interface and the control names
add_subdirectory(core/ui)         # the UI kit: widgets, theme, the record of what was drawn
add_subdirectory(core/os)         # the JimOS core

if(JIM_TARGET STREQUAL "host")
    add_subdirectory(platform/host)
    add_subdirectory(platform/sim)     # jimos-sim: the whole OS, headless
    add_subdirectory(tools/module_info) # jimos-module-info: the descriptors as JSON (ADR 0016's manifest check)
    add_subdirectory(tools/modcheck)    # jimos-modcheck: the loader's check of a module file (E250)
else()
    add_subdirectory(platform/bfin-sim)
    add_subdirectory(platform/op1)     # emulator-only images (E14)
    add_subdirectory(bench)
endif()

add_subdirectory(tests)
