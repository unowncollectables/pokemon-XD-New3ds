# The PC's tests as ARM11 code, for ARM Linux: run_tests.py runs them in qemu-arm.
# Not devkitARM and not a 3DS, but the same kind of processor and the same compiler family.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_C_COMPILER arm-linux-gnueabihf-gcc)
set(CMAKE_CXX_COMPILER arm-linux-gnueabihf-g++)
set(CMAKE_ASM_COMPILER arm-linux-gnueabihf-gcc)
foreach(language C CXX ASM)
  set(CMAKE_${language}_FLAGS_INIT "-marm -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfpv2 \
-Wno-psabi -Wno-error=maybe-uninitialized")
endforeach()
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")
set(CMAKE_CROSSCOMPILING_EMULATOR qemu-arm)
