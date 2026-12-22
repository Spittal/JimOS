# Cross-compile for the OP-1's ADSP-BF524 with the toolchain from
# jimos bootstrap. Test programs run in GDB's Blackfin
# simulator through CTest's cross-compiling emulator hook.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR bfin)

set(JIM_BFIN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.cache/toolchain/bfin" CACHE PATH "bfin-elf toolchain prefix")
set(CMAKE_C_COMPILER "${JIM_BFIN_ROOT}/bin/bfin-elf-gcc")
set(CMAKE_ASM_COMPILER "${JIM_BFIN_ROOT}/bin/bfin-elf-gcc")
set(CMAKE_OBJDUMP "${JIM_BFIN_ROOT}/bin/bfin-elf-objdump")
set(CMAKE_CROSSCOMPILING_EMULATOR "${JIM_BFIN_ROOT}/bin/bfin-elf-run")

# -falign-functions=8: every function starts on a 64-bit fetch boundary, so its loops sit
# at the same alignment in every image (simulator, Opus plugin, device), whatever the link order.
# -fno-split-paths: -O3's path splitting duplicates a loop's exit test, and the hardware-loop pass then gives the loop up
# (gears: 10 of 18 loops back to a counter and a taken branch).
set(CMAKE_C_FLAGS_INIT "-mcpu=bf524-any -ffreestanding -fno-tree-loop-distribute-patterns -falign-functions=8 -fno-split-paths")
set(CMAKE_ASM_FLAGS_INIT "-mcpu=bf524-any")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-nostdlib")

# No libc and no host executables can run: test the compiler by building a library.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
